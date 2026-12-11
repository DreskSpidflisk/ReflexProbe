#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include "LegacyTagContinuity.h"
#include "FgPrivateTextures.h"
#include "../FgInputHooks.h"
#include <sl_dlss_g.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <cfloat>

// Generalizes two validated experiments: the Cyberpunk .57 legacy sequential
// path (one tag per call, tags only) and the Deadzone .74 legacy batched path
// (explicit token, constants and tags on the setter thread). Which of the two
// submission styles applies is decided by what the native frames show.
namespace LegacyTagContinuity {
namespace {
using namespace ReflexProbeProtocol;
using Microsoft::WRL::ComPtr;

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_faulted{false};
std::atomic<bool> g_everSubmitted{false};
StatusSink g_statusSink = nullptr;
SuccessSink g_successSink = nullptr;

// Transitions only. The path is reported separately and only upgrades
// from tags-only to token style.
std::atomic<uint32_t> g_state{ContinuityWaiting};
std::atomic<uint32_t> g_path{0};
void Report(uint32_t status, uint32_t vp = kFgInputUnknown, uint32_t frame = kFgInputUnknown,
            uint32_t hr = 0, uint32_t width = 0, uint32_t height = 0)
{
    if (!g_statusSink)
        return;
    if (status == ContinuityLegacyTags || status == ContinuityLegacyTokens) {
        uint32_t old = g_path.load(std::memory_order_acquire);
        do {
            if (old == status || old == ContinuityLegacyTokens)
                return;
        } while (!g_path.compare_exchange_weak(old, status, std::memory_order_acq_rel));
    } else if (status != ContinuityPrepared) {
        uint32_t old = g_state.load(std::memory_order_acquire);
        do {
            if (old == status || old == ContinuityFaulted || old == ContinuityUnloaded)
                return;
        } while (!g_state.compare_exchange_weak(old, status, std::memory_order_acq_rel));
    }
    g_statusSink(status, vp, frame, hr, width, height);
}

void Fault(uint32_t vp, uint32_t frame, uint32_t hr)
{
    g_faulted.store(true, std::memory_order_release);
    Report(ContinuityFaulted, vp, frame, hr);
}

bool Active()
{
    return g_state.load(std::memory_order_acquire) == ContinuityActive;
}

// Candidate: viewport of the latest accepted native On setter. Owner: the
// candidate on which the native depth/MV pair was first validated; fixed.
std::atomic<uint32_t> g_candidate{kFgInputUnknown};
std::atomic<uint32_t> g_owner{kFgInputUnknown};
enum class Mode : uint32_t { None, NativeOn, ForcedOff };
std::atomic<Mode> g_mode{Mode::None};
// Native depth/MV tag calls on the candidate viewport, from any thread.
std::atomic<uint32_t> g_nativeTagSerial{0};
std::atomic<uint32_t> g_setterTagSerial{0};
// Set once a native On frame shows token, constants and tags together on
// the setter thread. Never cleared.
std::atomic<bool> g_tokenStyle{false};

// Private inputs, guarded by g_lock. One allocation attempt each; immutable,
// fence-complete textures retained until process exit. `seen` means
// validated against a live native tag during the current native interval.
struct Input {
    FgPrivateTextures::TextureSlot slot;
    UINT privateFlags = D3D12_RESOURCE_FLAG_NONE;
    bool seen = false;
};
SRWLOCK g_lock = SRWLOCK_INIT;
Input g_depth, g_motion;
std::atomic<bool> g_ready{false};

struct LockScope {
    SRWLOCK* lock;
    ~LockScope() { ReleaseSRWLockExclusive(lock); }
};

// Per-thread scalar frame identity and an owned copy of the last accepted
// native constants. Never retains a game pointer. Cleared at each setter.
struct ThreadFrame {
    uint32_t frame = 0;
    bool fresh = false;            // explicit request, returned index == requested
    bool constants = false;        // accepted native constants for constantsFrame
    bool anyConstants = false;     // any successful constants call
    uint32_t constantsFrame = 0, constantsViewport = kFgInputUnknown;
    uint32_t tagBits = 0;          // 1 depth, 2 motion vectors
    bool afterSetter = false;
    bool armed = false;            // token style: last native frame was complete
    bool haveValues = false;
    uint32_t lastSubmitted = 0;
    uint32_t otherThreadId = 0, otherMatches = 0;
    sl::Constants values{};
};
thread_local ThreadFrame t_frame;

// Deadzone .68-.74: a second engine thread can be the only one requesting
// a token for a frame. Track exactly two explicit-index sources (upper 32
// bits thread, lower 32 last index). A third source disables the fallback.
std::atomic<uint64_t> g_tokenSources[2]{};
std::atomic<bool> g_tokenSourcesAmbiguous{false};

void ObserveTokenSource(uint32_t frame)
{
    const uint64_t tid = GetCurrentThreadId();
    const uint64_t packed = (tid << 32) | frame;
    for (auto& slot : g_tokenSources) {
        uint64_t previous = slot.load(std::memory_order_acquire);
        if (!previous && slot.compare_exchange_strong(previous, packed,
            std::memory_order_acq_rel, std::memory_order_acquire))
            return;
        if ((previous >> 32) == tid) {
            slot.store(packed, std::memory_order_release);
            return;
        }
    }
    g_tokenSourcesAmbiguous.store(true, std::memory_order_release);
}

bool OtherThreadToken(uint32_t& tid, uint32_t& frame)
{
    if (g_tokenSourcesAmbiguous.load(std::memory_order_acquire))
        return false;
    const uint32_t self = GetCurrentThreadId();
    bool sawSelf = false, sawOther = false;
    for (auto& slot : g_tokenSources) {
        const uint64_t packed = slot.load(std::memory_order_acquire);
        const uint32_t source = static_cast<uint32_t>(packed >> 32);
        if (source == self) {
            sawSelf = true;
        } else if (source) {
            if (sawOther)
                return false;
            tid = source;
            frame = static_cast<uint32_t>(packed);
            sawOther = true;
        }
    }
    return sawSelf && sawOther && !g_tokenSourcesAmbiguous.load(std::memory_order_acquire);
}

// Trust the other thread only after eight consecutive native frames where
// its index matched the setter thread's frame within one.
void LearnOtherThread(ThreadFrame& f, uint32_t nativeFrame)
{
    uint32_t tid = 0, frame = 0;
    if (!f.armed || !OtherThreadToken(tid, frame) ||
        frame < nativeFrame || frame - nativeFrame > 1) {
        f.otherThreadId = f.otherMatches = 0;
        return;
    }
    if (tid != f.otherThreadId) {
        f.otherThreadId = tid;
        f.otherMatches = 0;
    }
    if (f.otherMatches < 8)
        ++f.otherMatches;
}

bool OtherThreadNextFrame(const ThreadFrame& f, uint32_t& index)
{
    uint32_t tid = 0, frame = 0;
    if (f.otherMatches < 8 || !OtherThreadToken(tid, frame) || tid != f.otherThreadId ||
        frame <= f.lastSubmitted || frame - f.lastSubmitted != 1)
        return false;
    index = frame;
    return true;
}

// Source format -> private texture description. Depth keeps its format;
// DSV-capable formats get a flat 0.5 clear, single-channel float/unorm
// formats a constant upload. Motion vectors are zero-filled.
bool PrivateDesc(D3D12_RESOURCE_DESC& desc, bool depth)
{
    if (!depth) {
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        return desc.Format == DXGI_FORMAT_R16G16_FLOAT ||
            desc.Format == DXGI_FORMAT_R32G32_FLOAT ||
            desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    }
    switch (desc.Format) {
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_D16_UNORM:
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        return true;
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_R16_UNORM:
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        return true;
    default:
        return false;
    }
}

// Deadzone submits zero-header Resource descriptors; accept them alongside
// verified v1 descriptors, with the same v1 field layout.
HRESULT ReadSource(const sl::ResourceTag& tag, bool depth,
                   D3D12_RESOURCE_DESC& desc, ComPtr<ID3D12Device>& device)
{
    const auto* r = tag.resource;
    const sl::StructType zeroGuid{};
    const bool v1 = r->structType == sl::Resource::s_structType &&
        r->structVersion == sl::kStructVersion1;
    const bool zeroHeader = r->structVersion == 0 && r->structType == zeroGuid;
    if ((!v1 && !zeroHeader) || r->next || r->type != sl::ResourceType::eTex2d ||
        !r->native || r->memory || r->view)
        return E_INVALIDARG;
    ComPtr<ID3D12Resource> native;
    HRESULT hr = reinterpret_cast<IUnknown*>(r->native)->QueryInterface(
        IID_PPV_ARGS(native.GetAddressOf()));
    if (FAILED(hr)) return hr;
    if (!native) return E_NOINTERFACE;
    desc = native->GetDesc();
    D3D12_RESOURCE_DESC check = desc;
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        !desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192 ||
        desc.Width * desc.Height > 32ull * 1024 * 1024 ||
        desc.DepthOrArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0 ||
        !PrivateDesc(check, depth) ||
        !tag.extent.width || !tag.extent.height ||
        static_cast<uint64_t>(tag.extent.left) + tag.extent.width > desc.Width ||
        static_cast<uint64_t>(tag.extent.top) + tag.extent.height > desc.Height)
        return E_INVALIDARG;
    hr = native->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) return hr;
    return device && device->GetNodeCount() == 1 ? S_OK : E_INVALIDARG;
}

struct Note {
    bool prepared = false;
    uint32_t width = 0, height = 0;
};

// Caller holds g_lock. Prepares on first sight, otherwise requires the same
// device, format and size. A mismatch keeps the allocation and refuses.
HRESULT ValidateImpl(const sl::ResourceTag& tag, bool depth, Note& note)
{
    auto& in = depth ? g_depth : g_motion;
    const auto& other = depth ? g_motion : g_depth;
    D3D12_RESOURCE_DESC desc{};
    ComPtr<ID3D12Device> device;
    HRESULT hr = ReadSource(tag, depth, desc, device);
    if (FAILED(hr))
        return hr;
    note.width = static_cast<uint32_t>(desc.Width);
    note.height = desc.Height;
    if (other.slot.texture && (other.slot.device != device.Get() ||
        other.slot.sourceDesc.Width != desc.Width ||
        other.slot.sourceDesc.Height != desc.Height))
        return E_INVALIDARG;
    if (in.slot.attempted) {
        if (!in.slot.texture)
            return in.slot.initResult;
        if (in.slot.device != device.Get() || in.slot.sourceDesc.Format != desc.Format ||
            in.slot.sourceDesc.Width != desc.Width || in.slot.sourceDesc.Height != desc.Height)
            return E_INVALIDARG;
    } else {
        in.slot.attempted = true;
        in.slot.sourceDesc = desc;
        D3D12_RESOURCE_DESC priv = desc;
        PrivateDesc(priv, depth);
        hr = in.slot.initResult =
            FgPrivateTextures::Initialize(device.Get(), priv, in.slot, depth, true);
        if (FAILED(hr))
            return hr;
        in.privateFlags = depth &&
            FgPrivateTextures::DepthViewFormat(priv, true) != DXGI_FORMAT_UNKNOWN
            ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_NONE;
        note.prepared = true;
    }
    in.slot.acceptedExtent = tag.extent;
    in.seen = true;
    return S_OK;
}

// No C++ objects with destructors here: the COM probe of a game pointer is
// guarded separately. A native fault disables this path.
HRESULT Validate(const sl::ResourceTag& tag, bool depth, Note& note)
{
    __try {
        return ValidateImpl(tag, depth, note);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted.store(true, std::memory_order_release);
        return E_FAIL;
    }
}

void ResetInterval()
{
    AcquireSRWLockExclusive(&g_lock);
    const LockScope lock{&g_lock};
    g_depth.seen = g_motion.seen = false;
    g_ready.store(false, std::memory_order_release);
}

struct Snapshot {
    ID3D12Resource* texture = nullptr;
    D3D12_RESOURCE_DESC desc{};
    UINT flags = 0;
    sl::Extent extent{};
};

bool TakeSnapshot(Snapshot& depth, Snapshot& motion)
{
    if (!TryAcquireSRWLockExclusive(&g_lock))
        return false;
    const LockScope lock{&g_lock};
    if (!g_ready.load(std::memory_order_acquire) || !g_depth.slot.texture ||
        !g_motion.slot.texture || g_depth.slot.device != g_motion.slot.device)
        return false;
    depth = {g_depth.slot.texture, g_depth.slot.sourceDesc, g_depth.privateFlags,
             g_depth.slot.acceptedExtent};
    motion = {g_motion.slot.texture, g_motion.slot.sourceDesc, g_motion.privateFlags,
              g_motion.slot.acceptedExtent};
    return true;
}

sl::Resource PrivateResource(const Snapshot& s)
{
    sl::Resource r(sl::ResourceType::eTex2d, s.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    r.width = static_cast<uint32_t>(s.desc.Width);
    r.height = s.desc.Height;
    r.nativeFormat = static_cast<uint32_t>(s.desc.Format);
    r.mipLevels = r.arrayLayers = 1;
    r.flags = s.flags;
    return r;
}

void SetIdentity(sl::float4x4& m)
{
    m[0] = sl::float4(1.f, 0.f, 0.f, 0.f);
    m[1] = sl::float4(0.f, 1.f, 0.f, 0.f);
    m[2] = sl::float4(0.f, 0.f, 1.f, 0.f);
    m[3] = sl::float4(0.f, 0.f, 0.f, 1.f);
}

// The last native constants with a static camera. After a gap, discard
// temporal history once rather than claim consecutive native frames.
sl::Constants SyntheticConstants(const ThreadFrame& f, uint32_t frame)
{
    auto values = f.values;
    SetIdentity(values.clipToPrevClip);
    SetIdentity(values.prevClipToClip);
    values.jitterOffset = sl::float2(0.f, 0.f);
    values.motionVectors3D = sl::Boolean::eFalse;
    values.motionVectorsJittered = sl::Boolean::eFalse;
    if (values.motionVectorsInvalidValue == 0.f)
        values.motionVectorsInvalidValue = FLT_MIN;
    values.reset = frame - f.lastSubmitted == 1 ? sl::Boolean::eFalse : sl::Boolean::eTrue;
    return values;
}

// One forced-Off setter whose frame had no native depth/MV tags.
void Submit(ThreadFrame& f, uint32_t vp, uint32_t frame, bool fresh, bool anyConstants)
{
    // Token style needs a token and constants for this frame unless the
    // game set constants itself. Without a usable token, skip the frame.
    const bool tokenStyle = g_tokenStyle.load(std::memory_order_acquire);
    const bool constantsNeeded = tokenStyle && !anyConstants;
    uint32_t index = frame;
    if (constantsNeeded) {
        if (!f.armed || !f.haveValues)
            return;
        if (!fresh && !OtherThreadNextFrame(f, index))
            return;
        if (index <= f.lastSubmitted)
            return;
    }
    Snapshot depth, motion;
    if (!TakeSnapshot(depth, motion))
        return;
    const sl::ViewportHandle viewport(vp);
    if (constantsNeeded) {
        sl::FrameToken* token = nullptr;
        const auto tokenResult = FgInputHooks::CallOriginalFrameToken(token, &index);
        if (tokenResult != sl::Result::eOk || !token || static_cast<uint32_t>(*token) != index) {
            Fault(vp, index, static_cast<uint32_t>(tokenResult));
            return;
        }
        const auto values = SyntheticConstants(f, index);
        const auto constantsResult = FgInputHooks::CallOriginalConstants(values, *token, viewport);
        if (constantsResult != sl::Result::eOk) {
            Fault(vp, index, static_cast<uint32_t>(constantsResult));
            return;
        }
    }
    auto z = PrivateResource(depth);
    auto mv = PrivateResource(motion);
    // eValidUntilPresent permits a null command list: the private textures
    // are immutable and already fence-complete. HUDless is cleared.
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&z, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent,
            &depth.extent),
        sl::ResourceTag(&mv, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent,
            &motion.extent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent)
    };
    g_everSubmitted.store(true, std::memory_order_release);
    const auto tagResult = FgInputHooks::CallOriginalTag(viewport, tags,
        static_cast<uint32_t>(_countof(tags)), nullptr);
    if (tagResult != sl::Result::eOk) {
        Fault(vp, index, static_cast<uint32_t>(tagResult));
        return;
    }
    if (constantsNeeded)
        f.lastSubmitted = index;
    if (g_successSink)
        g_successSink();
    Report(ContinuityActive, vp, index);
}
} // namespace

void Initialize(bool enabled, StatusSink status, SuccessSink success)
{
    g_statusSink = status;
    g_successSink = success;
    g_enabled.store(enabled, std::memory_order_release);
}

void ObserveToken(bool explicitIndex, uint32_t requested, const sl::FrameToken* token,
                  sl::Result result)
{
    if (!g_enabled.load(std::memory_order_acquire))
        return;
    auto& f = t_frame;
    const bool ok = result == sl::Result::eOk && token;
    f.frame = ok ? static_cast<uint32_t>(*token) : 0;
    f.fresh = ok && explicitIndex && requested == f.frame;
    if (f.fresh)
        ObserveTokenSource(f.frame);
}

void ObserveConstants(const sl::Constants& values, uint32_t viewport, uint32_t frame,
                      sl::Result result)
{
    if (!g_enabled.load(std::memory_order_acquire) || result != sl::Result::eOk)
        return;
    auto& f = t_frame;
    f.anyConstants = true;
    f.constantsViewport = viewport;
    f.constants = false;
    // Copy only the layout this build knows, for the frame this thread
    // explicitly requested.
    if (!f.fresh || f.frame != frame ||
        values.structType != sl::Constants::s_structType ||
        values.structVersion != sl::kStructVersion2 || values.next)
        return;
    f.values = values;
    f.values.next = nullptr;
    f.constantsFrame = frame;
    f.haveValues = f.constants = true;
}

void ObserveTag(uint32_t viewport, const sl::ResourceTag* tags, uint32_t count,
                sl::Result result)
{
    if (!g_enabled.load(std::memory_order_acquire) ||
        g_faulted.load(std::memory_order_acquire) ||
        result != sl::Result::eOk || !tags || !count)
        return;
    const uint32_t owner = g_owner.load(std::memory_order_acquire);
    if (viewport != (owner != kFgInputUnknown ? owner : g_candidate.load(std::memory_order_acquire)))
        return;
    const sl::ResourceTag* depth = nullptr;
    const sl::ResourceTag* motion = nullptr;
    const uint32_t limit = count < 16 ? count : 16;
    for (uint32_t i = 0; i < limit; ++i) {
        const auto& t = tags[i];
        // Never walk an unknown stride.
        if (t.structType != sl::ResourceTag::s_structType ||
            t.structVersion != sl::kStructVersion1)
            break;
        if (!t.resource || t.next)
            continue;
        if (t.type == sl::kBufferTypeDepth && !depth)
            depth = &t;
        else if (t.type == sl::kBufferTypeMotionVectors && !motion)
            motion = &t;
    }
    if (!depth && !motion)
        return;
    g_nativeTagSerial.fetch_add(1, std::memory_order_acq_rel);
    t_frame.tagBits |= (depth ? 1u : 0u) | (motion ? 2u : 0u);
    if (g_mode.load(std::memory_order_acquire) != Mode::NativeOn ||
        !TryAcquireSRWLockExclusive(&g_lock))
        return;
    const LockScope lock{&g_lock};
    Note note;
    HRESULT hr = depth ? Validate(*depth, true, note) : S_OK;
    if (SUCCEEDED(hr) && motion)
        hr = Validate(*motion, false, note);
    if (FAILED(hr)) {
        g_depth.seen = g_motion.seen = false;
        g_ready.store(false, std::memory_order_release);
        if (g_faulted.load(std::memory_order_acquire))
            Report(ContinuityFaulted, viewport, kFgInputUnknown, static_cast<uint32_t>(hr));
        else
            Report(ContinuityRejected, viewport, kFgInputUnknown, static_cast<uint32_t>(hr),
                note.width, note.height);
        return;
    }
    if (note.prepared)
        Report(ContinuityPrepared, viewport, kFgInputUnknown, 0, note.width, note.height);
    if (!g_depth.seen || !g_motion.seen || g_ready.exchange(true, std::memory_order_acq_rel))
        return;
    uint32_t expected = kFgInputUnknown;
    g_owner.compare_exchange_strong(expected, viewport, std::memory_order_acq_rel);
    Report(g_tokenStyle.load(std::memory_order_acquire) ? ContinuityLegacyTokens
                                                        : ContinuityLegacyTags);
    Report(ContinuityNative, viewport);
}

void ObserveOptions(const FgEventData& data, sl::Result result)
{
    if (!g_enabled.load(std::memory_order_acquire) || g_faulted.load(std::memory_order_acquire))
        return;
    // This thread's frame ends at its setter.
    auto& f = t_frame;
    const bool fresh = f.fresh;
    const uint32_t frame = f.frame;
    const bool nativeConstants = f.constants && f.constantsFrame == frame &&
        f.constantsViewport == data.viewport;
    const bool anyConstants = f.anyConstants && f.constantsViewport == data.viewport;
    const uint32_t tagBits = f.tagBits;
    f.fresh = f.constants = f.anyConstants = false;
    f.tagBits = 0;
    f.afterSetter = true;

    const bool accepted = result == sl::Result::eOk && data.optionsPresent &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    const bool nativeOn = data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) ||
                          data.mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto);
    const uint32_t owner = g_owner.load(std::memory_order_acquire);
    if (owner != kFgInputUnknown) {
        if (data.viewport != owner)
            return;
    } else if (accepted && nativeOn) {
        if (g_candidate.exchange(data.viewport, std::memory_order_acq_rel) != data.viewport)
            g_mode.store(Mode::None, std::memory_order_release);
    } else if (data.viewport != g_candidate.load(std::memory_order_acquire)) {
        return;
    }
    const uint32_t serial = g_nativeTagSerial.load(std::memory_order_acquire);
    const bool nativeTags = (tagBits & 3u) != 0 ||
        g_setterTagSerial.exchange(serial, std::memory_order_acq_rel) != serial;

    if (!accepted) {
        g_mode.store(Mode::None, std::memory_order_release);
        f.armed = false;
        if (result != sl::Result::eOk && g_everSubmitted.load(std::memory_order_acquire))
            Fault(data.viewport, frame, static_cast<uint32_t>(result));
        else if (Active())
            Report(ContinuitySuspended, data.viewport);
        return;
    }
    if (nativeOn) {
        // A new native interval must prove its own compatible inputs.
        if (g_mode.exchange(Mode::NativeOn, std::memory_order_acq_rel) != Mode::NativeOn) {
            ResetInterval();
            if (Active())
                Report(ContinuityWaiting, data.viewport);
        }
        f.armed = g_ready.load(std::memory_order_acquire) && fresh && nativeConstants &&
            (tagBits & 3u) == 3u;
        if (f.armed) {
            f.lastSubmitted = frame;
            if (!g_tokenStyle.exchange(true, std::memory_order_acq_rel))
                Report(ContinuityLegacyTokens, data.viewport, frame);
        }
        LearnOtherThread(f, frame);
        return;
    }
    if (data.mode != static_cast<uint32_t>(sl::DLSSGMode::eOff)) {
        g_mode.store(Mode::None, std::memory_order_release);
        f.armed = false;
        if (Active())
            Report(ContinuitySuspended, data.viewport);
        return;
    }
    // The game asked for Off and the override forwarded On.
    g_mode.store(Mode::ForcedOff, std::memory_order_release);
    if (!g_ready.load(std::memory_order_acquire) || nativeTags)
        return;
    Submit(f, data.viewport, frame, fresh, anyConstants);
}

// Deadzone .74: a GetState after this thread's setter ends its frame, so
// a token requested in between is not taken for the next frame.
void ObserveState(uint32_t, sl::Result)
{
    if (!g_enabled.load(std::memory_order_acquire))
        return;
    auto& f = t_frame;
    if (!f.afterSetter)
        return;
    f.afterSetter = false;
    f.fresh = f.constants = f.anyConstants = false;
    f.tagBits = 0;
}

void OnUnload()
{
    if (!g_enabled.load(std::memory_order_acquire) ||
        g_candidate.load(std::memory_order_acquire) == kFgInputUnknown)
        return;
    g_faulted.store(true, std::memory_order_release);
    Report(ContinuityUnloaded);
}
} // namespace LegacyTagContinuity
