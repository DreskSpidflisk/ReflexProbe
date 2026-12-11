#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include "FrameTagContinuity.h"
#include "FgPrivateTextures.h"
#include <sl_dlss_g.h>
#include <wrl/client.h>
#include <atomic>

namespace FrameTagContinuity {
namespace {
using namespace ReflexProbeProtocol;
using Microsoft::WRL::ComPtr;
constexpr uint32_t kNonNull = 0x100u;
// All successful native calls must match the observed pattern before
// intervention. The short native-on pattern is intentionally not enough.
constexpr uint32_t kOnTags[] = {0x100, 0x101, 0x100, 0x101, 0x103, 0x104, 0x102, 0x145};
constexpr uint32_t kOffTags[] = {0, 1, 2, 69, 0x100, 0x101, 0x100, 0x101,
                                0x103, 0x104, 0, 1, 2, 69};
constexpr uint32_t kClearOnlyTags[] = {0, 1, 2, 69, 0, 1, 2, 69};
enum class Mode { None, NativeOn, ForcedOff };
struct Observation {
    Mode mode = Mode::None;
    uint32_t index = 0, frame = kFgInputUnknown, lastFrame = kFgInputUnknown;
    uint32_t constantsFrame = kFgInputUnknown, constantsViewport = kFgInputUnknown;
    bool constantsValid = false, armed = false, pending = false;
    bool depthValid = false, motionValid = false;
    bool clearOnly = false, repeatedFrame = false, lastClearOnly = false;
};
thread_local Observation g_observation;
// The first accepted native On setter selects one viewport and owner
// thread. Any conflicting setter/tag on that viewport fails closed.
std::atomic<uint64_t> g_owner{0};
std::atomic<bool> g_faulted{false};
std::atomic<bool> g_enabled{false};
// Select exactly one input topology for the process. The setter owner
// is independent of the batched input owner; no texture access on setters.
enum class Path : uint32_t { Unknown, Sequential, Batched };
std::atomic<Path> g_path{Path::Unknown};
std::atomic<uint64_t> g_batchOwner{0};
std::atomic<Mode> g_setterMode{Mode::None};
StatusSink g_statusSink = nullptr;
SuccessSink g_successSink = nullptr;
// State, not frame count. Separate topology and preparation announcements
// from the changing intervention state; all calls are from existing owners.
std::atomic<uint32_t> g_operationalState{ContinuityWaiting};
void Report(uint32_t status, uint32_t vp = kFgInputUnknown,
            uint32_t frame = kFgInputUnknown, uint32_t hr = 0,
            uint32_t width = 0, uint32_t height = 0)
{
    if (!g_statusSink) return;
    if (status != ContinuitySequential && status != ContinuityBatched &&
        status != ContinuityPrepared) {
        uint32_t old = g_operationalState.load(std::memory_order_acquire);
        do {
            if (old == status || old == ContinuityFaulted || old == ContinuityUnloaded)
                return;
        } while (!g_operationalState.compare_exchange_weak(old, status,
            std::memory_order_acq_rel));
    }
    g_statusSink(status, vp, frame, hr, width, height);
}
struct BatchObservation {
    uint32_t scalingFrame = kFgInputUnknown, lastFrame = kFgInputUnknown;
    bool scalingValid = false, armed = false, pending = false;
};
thread_local BatchObservation g_batch;
// Only the selected owner accesses these slots. One attempt per texture,
// fence-complete immutable allocations retained until process exit.
FgPrivateTextures::TextureSlot g_depth, g_motion;

uint64_t OwnerKey(uint32_t viewport)
{
    return (static_cast<uint64_t>(GetCurrentThreadId()) << 32) | viewport;
}

bool IsOwner(uint32_t viewport)
{
    const uint64_t owner = g_owner.load(std::memory_order_acquire);
    if (!owner || g_faulted.load(std::memory_order_acquire))
        return false;
    if (owner == OwnerKey(viewport))
        return true;
    if (static_cast<uint32_t>(owner) == viewport)
        g_faulted.store(true, std::memory_order_release);
    return false;
}

bool SelectPath(Path path)
{
    Path expected = Path::Unknown;
    if (g_path.compare_exchange_strong(expected, path, std::memory_order_acq_rel))
        Report(path == Path::Batched ? ContinuityBatched : ContinuitySequential);
    return g_path.load(std::memory_order_acquire) == path;
}

bool BatchOwner(uint32_t viewport)
{
    return !g_faulted.load(std::memory_order_acquire) &&
        g_batchOwner.load(std::memory_order_acquire) == OwnerKey(viewport);
}

void Invalidate(Observation& f)
{
    if (g_operationalState.load(std::memory_order_acquire) == ContinuityActive)
        Report(ContinuitySuspended);
    f.mode = Mode::None;
    f.armed = f.pending = f.lastClearOnly = false;
}

HRESULT ReadSource(const sl::ResourceTag& tag, DXGI_FORMAT format,
                   D3D12_RESOURCE_DESC& desc, ComPtr<ID3D12Device>& device)
{
    const auto* resource = tag.resource;
    if (!resource || resource->structType != sl::Resource::s_structType ||
        resource->structVersion != sl::kStructVersion1 || resource->next ||
        resource->type != sl::ResourceType::eTex2d || !resource->native ||
        resource->memory || resource->view)
        return E_INVALIDARG;
    ComPtr<ID3D12Resource> native;
    HRESULT hr = reinterpret_cast<IUnknown*>(resource->native)->QueryInterface(
        IID_PPV_ARGS(native.GetAddressOf()));
    if (FAILED(hr)) return hr;
    if (!native) return E_NOINTERFACE;
    desc = native->GetDesc();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        !desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192 ||
        desc.Width * desc.Height > 32ull * 1024 * 1024 ||
        desc.Format != format || desc.DepthOrArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0 ||
        tag.extent.top || tag.extent.left ||
        tag.extent.width != desc.Width || tag.extent.height != desc.Height)
        return E_INVALIDARG;
    hr = native->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) return hr;
    return device && device->GetNodeCount() == 1 ? S_OK : E_INVALIDARG;
}

HRESULT PrepareOrValidateImpl(const sl::ResourceTag& tag, bool depth,
                             bool nativeOn, FgInputData& data)
{
    auto& slot = depth ? g_depth : g_motion;
    D3D12_RESOURCE_DESC desc{};
    ComPtr<ID3D12Device> device;
    const auto format = depth ? DXGI_FORMAT_R32G8X24_TYPELESS : DXGI_FORMAT_R16G16_FLOAT;
    HRESULT hr = ReadSource(tag, format, desc, device);
    if (FAILED(hr))
        return hr;
    const auto& other = depth ? g_motion : g_depth;
    // Retained dimensions are diagnostic only; do not alter the compatibility gate.
    const auto& retained = slot.texture ? slot : other;
    if (retained.texture && (retained.sourceDesc.Width != desc.Width ||
        retained.sourceDesc.Height != desc.Height)) {
        data.zeroMotionWidth = static_cast<uint32_t>(retained.sourceDesc.Width);
        data.zeroMotionHeight = retained.sourceDesc.Height;
    }
    if (other.texture && (other.device != device.Get() ||
        other.sourceDesc.Width != desc.Width || other.sourceDesc.Height != desc.Height))
        return E_INVALIDARG;
    if (slot.attempted) {
        if (!slot.texture)
            return slot.initResult;
        return slot.device == device.Get() && slot.sourceDesc.Format == desc.Format &&
            slot.sourceDesc.Width == desc.Width && slot.sourceDesc.Height == desc.Height &&
            slot.acceptedExtent == tag.extent ? S_OK : E_INVALIDARG;
    }
    if (!nativeOn)
        return E_INVALIDARG;
    slot.attempted = true;
    slot.sourceDesc = desc;
    // A packed source need not itself be a DSV. Our new committed
    // texture is independent: enable DSV creation for its flat clear.
    if (depth)
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    hr = slot.initResult = FgPrivateTextures::Initialize(device.Get(), desc, slot, depth, depth);
    if (SUCCEEDED(hr)) {
        slot.acceptedExtent = tag.extent;
        data.zeroMotionStatus = ZeroMotionFrameTagPrepared;
        data.zeroMotionFormat = static_cast<uint32_t>(format);
        data.zeroMotionWidth = tag.extent.width;
        data.zeroMotionHeight = tag.extent.height;
    }
    return hr;
}

// The explicit D3D12 gate is still necessary. Guard the COM probe
// separately from C++ RAII locals. A native fault disables this path.
HRESULT PrepareOrValidate(const sl::ResourceTag& tag, bool depth,
                         bool nativeOn, FgInputData& data)
{
    __try {
        return PrepareOrValidateImpl(tag, depth, nativeOn, data);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted.store(true, std::memory_order_release);
        return E_FAIL;
    }
}

sl::Resource PrivateResource(const FgPrivateTextures::TextureSlot& slot, bool depth)
{
    sl::Resource r(sl::ResourceType::eTex2d, slot.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    r.width = static_cast<uint32_t>(slot.sourceDesc.Width);
    r.height = slot.sourceDesc.Height;
    r.nativeFormat = static_cast<uint32_t>(slot.sourceDesc.Format);
    r.mipLevels = r.arrayLayers = 1;
    r.flags = depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_NONE;
    return r;
}
// Recognize the captured FG batch by all five tag IDs, including the
// backbuffer (53), rather than relying on the four diagnostic details.
bool BatchShape(const sl::ResourceTag* tags, uint32_t count, bool clear)
{
    constexpr uint32_t ids[] = {1, 0, 2, 23, 53};
    if (!tags || count != _countof(ids)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& t = tags[i];
        if (t.structType != sl::ResourceTag::s_structType ||
            t.structVersion != sl::kStructVersion1 || t.next ||
            t.type != ids[i] ||
            t.lifecycle != sl::ResourceLifecycle::eValidUntilPresent)
            return false;
        if (clear || i == 4) {
            if (t.resource) return false;
        } else if (!t.resource || t.resource->structType != sl::Resource::s_structType ||
                   t.resource->structVersion != sl::kStructVersion1 ||
                   t.resource->next || !t.resource->native) return false;
    }
    return true;
}

bool BatchConstants(uint32_t vp, uint32_t frame)
{
    const auto& f = g_observation;
    return frame != kFgInputUnknown && f.constantsValid &&
        f.constantsFrame == frame && f.constantsViewport == vp;
}

bool ObserveBatch(const sl::ResourceTag* tags, uint32_t count,
                  FgInputData& data, sl::Result result)
{
    const auto owner = g_owner.load(std::memory_order_acquire);
    if (!owner || static_cast<uint32_t>(owner) != data.viewport ||
        g_faulted.load(std::memory_order_acquire)) return false;
    auto& b = g_batch;
    const auto mode = g_setterMode.load(std::memory_order_acquire);
    // No exact setter/frame association is exposed. A fully populated
    // batch is the native input evidence; latest setter is a policy gate.
    const bool live = result == sl::Result::eOk && data.tagMask == 0x4F &&
        data.nonNullMask == 0x0F && data.nullMask == 0x40 &&
        BatchShape(tags, count, false);
    if (live && mode == Mode::NativeOn && BatchConstants(data.viewport, data.frame)) {
        if (!SelectPath(Path::Batched)) return false;
        uint64_t expected = 0;
        g_batchOwner.compare_exchange_strong(expected, OwnerKey(data.viewport),
            std::memory_order_acq_rel);
    }
    if (g_path.load(std::memory_order_acquire) != Path::Batched) return false;
    if (!BatchOwner(data.viewport)) {
        g_faulted.store(true, std::memory_order_release);
        return false;
    }
    b.pending = false;
    if (result != sl::Result::eOk || mode == Mode::None) {
        b.armed = b.scalingValid = false;
        return false;
    }
    if (count == 6) {
        b.scalingValid = false;
        b.scalingFrame = data.frame;
        if (!b.armed || !BatchConstants(data.viewport, data.frame) || !tags ||
            data.tagMask != 0x03 || data.nonNullMask != 0x03 ||
            tags[2].type != 0 || tags[3].type != 1) return false;
        for (uint32_t i = 2; i < 4; ++i) {
            if (tags[i].structType != sl::ResourceTag::s_structType ||
                tags[i].structVersion != sl::kStructVersion1 || tags[i].next ||
                tags[i].lifecycle != sl::ResourceLifecycle::eValidUntilPresent)
                return false;
            const HRESULT hr = PrepareOrValidate(tags[i], i == 2, false, data);
            if (FAILED(hr)) {
                data.zeroMotionStatus = ZeroMotionFrameTagRejected;
                data.zeroMotionHr = static_cast<uint32_t>(hr);
                b.armed = false;
                return false;
            }
        }
        b.scalingValid = true;
        return false;
    }
    if (data.frame == kFgInputUnknown ||
        (b.lastFrame != kFgInputUnknown && data.frame <= b.lastFrame)) {
        b.armed = b.scalingValid = false;
        return false;
    }
    b.lastFrame = data.frame;
    const bool scaling = b.scalingValid && b.scalingFrame == data.frame;
    b.scalingValid = false;
    if (!BatchConstants(data.viewport, data.frame)) {
        b.armed = false;
        return false;
    }
    if (live) {
        if (mode != Mode::NativeOn) return false;
        // A startup depth/MV-only batch cannot allocate the private pair.
        // Native On with the full FG batch is required.
        for (uint32_t i = 0; i < 2; ++i) {
            const HRESULT hr = PrepareOrValidate(tags[i], i == 1, true, data);
            if (FAILED(hr)) {
                data.zeroMotionStatus = ZeroMotionFrameTagRejected;
                data.zeroMotionHr = static_cast<uint32_t>(hr);
                b.armed = false;
                return false;
            }
        }
        b.armed = g_depth.texture && g_motion.texture;
        if (b.armed)
            Report(ContinuityNative, data.viewport, data.frame);
        return false;
    }
    const bool clear = data.tagMask == 0x4F && data.nullMask == 0x4F &&
        data.nonNullMask == 0 && BatchShape(tags, count, true);
    // Require live same-frame scaling resources as a dimension/device
    // witness. No borrowed native resource survives this callback.
    b.pending = clear && scaling && b.armed && mode == Mode::ForcedOff;
    if (!clear || !scaling) {
        b.armed = false;
        if (g_operationalState.load(std::memory_order_acquire) == ContinuityActive)
            Report(ContinuitySuspended, data.viewport, data.frame);
    }
    return b.pending;
}
} // namespace

void SetSuccessSink(SuccessSink sink)
{
    g_successSink = sink;
}

void SetStatusSink(StatusSink sink)
{
    g_statusSink = sink;
}

void Initialize(bool enabled)
{
    g_enabled.store(enabled, std::memory_order_release);
}

bool Enabled()
{
    return g_enabled.load(std::memory_order_acquire);
}

void ObserveOptions(const FgEventData& data, sl::Result result)
{
    if (!Enabled() || g_faulted.load(std::memory_order_acquire))
        return;
    const bool accepted = result == sl::Result::eOk && data.optionsPresent &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    const bool nativeOn = data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) ||
                          data.mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto);
    if (accepted && nativeOn) {
        uint64_t expected = 0;
        g_owner.compare_exchange_strong(expected, OwnerKey(data.viewport),
            std::memory_order_acq_rel);
    }
    if (!IsOwner(data.viewport))
        return;
    g_setterMode.store(!accepted ? Mode::None : nativeOn ? Mode::NativeOn :
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOff) ? Mode::ForcedOff :
        Mode::None, std::memory_order_release);
    if (g_operationalState.load(std::memory_order_acquire) == ContinuityActive &&
        (!accepted || nativeOn))
        Report(accepted ? ContinuityWaiting : ContinuitySuspended, data.viewport);
    if (g_path.load(std::memory_order_acquire) == Path::Batched) {
        if (result != sl::Result::eOk) g_faulted.store(true, std::memory_order_release);
        return;
    }
    auto& f = g_observation;
    f.index = 0;
    f.frame = kFgInputUnknown;
    f.pending = f.depthValid = f.motionValid = false;
    f.clearOnly = f.repeatedFrame = false;
    if (!accepted) {
        Invalidate(f);
        if (result != sl::Result::eOk)
            g_faulted.store(true, std::memory_order_release);
        return;
    }
    if (nativeOn) {
        f.mode = Mode::NativeOn;
        f.armed = f.lastClearOnly = false;
    } else if (data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOff) && f.armed) {
        f.mode = Mode::ForcedOff;
        f.constantsValid = false; // Require current-frame native constants.
    } else {
        Invalidate(f);
    }
}

void ObserveConstants(const sl::Constants& values, uint32_t viewport,
                      uint32_t frame, sl::Result result)
{
    if (!Enabled())
        return;
    // Native On constants can precede its setter; retain scalar identity
    // even before the owner is established. Never retain the structure.
    auto& f = g_observation;
    f.constantsValid = result == sl::Result::eOk &&
        values.structType == sl::Constants::s_structType &&
        values.structVersion == sl::kStructVersion2 && !values.next &&
        values.depthInverted == sl::Boolean::eTrue &&
        values.cameraMotionIncluded == sl::Boolean::eTrue &&
        values.motionVectors3D == sl::Boolean::eFalse;
    f.constantsFrame = frame;
    f.constantsViewport = viewport;
}

bool ObserveTag(const sl::ResourceTag* tags, uint32_t count,
                FgInputData& data, sl::Result result)
{
    if (!Enabled()) return false;
    const auto path = g_path.load(std::memory_order_acquire);
    if (path == Path::Batched || (path == Path::Unknown && count > 1))
        return ObserveBatch(tags, count, data, result);
    if (!IsOwner(data.viewport) || !SelectPath(Path::Sequential))
        return false;
    auto& f = g_observation;
    if (f.mode == Mode::None)
        return false;
    const bool nativeOn = f.mode == Mode::NativeOn;
    // At index four the two native Off patterns diverge: a real depth
    // tag begins the scaling path, a null depth tag begins the final
    // clear-only batch. The common prefix is still strictly checked.
    if (!nativeOn && f.index == 4 && tags && count == 1 &&
        data.detailCount == 1 && tags[0].type == 0 &&
        !tags[0].resource && data.details[0].nativePresent == 0)
        f.clearOnly = true;
    const auto* pattern = nativeOn ? kOnTags : (f.clearOnly ? kClearOnlyTags : kOffTags);
    const uint32_t length = nativeOn ? static_cast<uint32_t>(_countof(kOnTags))
        : (f.clearOnly ? static_cast<uint32_t>(_countof(kClearOnlyTags))
                       : static_cast<uint32_t>(_countof(kOffTags)));
    if (result != sl::Result::eOk || !tags || count != 1 ||
        data.detailCount != 1 || f.index >= length ||
        tags[0].structType != sl::ResourceTag::s_structType ||
        tags[0].structVersion != sl::kStructVersion1 || tags[0].next ||
        tags[0].lifecycle != sl::ResourceLifecycle::eValidUntilPresent ||
        data.details[0].nativePresent > 1 || tags[0].type > 69 ||
        (data.details[0].nativePresent ? tags[0].type | kNonNull : tags[0].type) != pattern[f.index] ||
        (!data.details[0].nativePresent && tags[0].resource)) {
        Invalidate(f);
        return false;
    }
    if (!f.index) {
        if (data.frame == kFgInputUnknown ||
            (f.lastFrame != kFgInputUnknown && data.frame < f.lastFrame)) {
            Invalidate(f);
            return false;
        }
        if (data.frame == f.lastFrame) {
            // The clear-only path can repeat a setter for a frame with
            // no new constants while loading. Validate the sequence but
            // do not issue another synthetic submission for that frame.
            if (nativeOn || !f.lastClearOnly) {
                Invalidate(f);
                return false;
            }
            f.repeatedFrame = true;
        }
        f.frame = f.lastFrame = data.frame;
    } else if (f.frame != data.frame) {
        Invalidate(f);
        return false;
    }
    // Validate the second, full-resolution depth/MV pair in the real
    // frame, never trust the first-sample cache. Leave all native tags alone.
    if (f.repeatedFrame && f.index >= 4 && !f.clearOnly) {
        Invalidate(f);
        return false;
    }
    const uint32_t pair = nativeOn ? 2u : 6u;
    if (!f.clearOnly && (f.index == pair || f.index == pair + 1)) {
        const bool depth = f.index == pair;
        const HRESULT hr = PrepareOrValidate(tags[0], depth, nativeOn, data);
        if (FAILED(hr)) {
            data.zeroMotionStatus = ZeroMotionFrameTagRejected;
            data.zeroMotionHr = static_cast<uint32_t>(hr);
            Invalidate(f);
            return false;
        }
        (depth ? f.depthValid : f.motionValid) = true;
    }
    ++f.index;
    if (f.index != length)
        return false;
    f.mode = Mode::None;
    if (f.repeatedFrame) {
        // Only a complete repeated clear-only sequence may preserve
        // readiness. No duplicate token submission or invented constants.
        f.pending = false;
        return false;
    }
    // Clear-only frames intentionally lack live source textures. Reuse
    // the previously validated immutable pair; current render size is
    // not independently knowable from these null tags.
    const bool ready = (f.clearOnly || (f.depthValid && f.motionValid)) &&
        f.constantsValid && f.constantsFrame == f.frame &&
        f.constantsViewport == data.viewport && g_depth.texture && g_motion.texture;
    f.lastClearOnly = f.clearOnly && ready;
    if (nativeOn) {
        f.armed = ready;
        if (ready)
            Report(ContinuityNative, data.viewport, data.frame);
        return false;
    }
    f.pending = ready;
    if (!ready)
        f.armed = false;
    return ready;
}

bool Submit(TagFn* real, const sl::FrameToken& frame,
            const sl::ViewportHandle& viewport, FgInputData& data, sl::Result& result)
{
    auto& f = g_observation;
    const uint32_t vp = static_cast<uint32_t>(viewport);
    const bool batched = g_path.load(std::memory_order_acquire) == Path::Batched;
    if (batched) {
        auto& b = g_batch;
        if (!b.pending) return false;
        b.pending = false;
        if (!real || !BatchOwner(vp) || static_cast<uint32_t>(frame) != b.lastFrame ||
            g_setterMode.load(std::memory_order_acquire) != Mode::ForcedOff)
            return false;
    } else {
        if (!f.pending || !real || !IsOwner(vp) || static_cast<uint32_t>(frame) != f.frame)
            return false;
        f.pending = false;
    }
    auto depth = PrivateResource(g_depth, true);
    auto motion = PrivateResource(g_motion, false);
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent,
            &g_depth.acceptedExtent),
        sl::ResourceTag(&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent,
            &g_motion.acceptedExtent)
    };
    // Called from the existing frame-tag hook while its recursion guard
    // is held. Use the exact live frame reference and original export.
    // HUDless/UIAlpha stay null as the native game requested.
    result = real(frame, viewport, tags, static_cast<uint32_t>(_countof(tags)), nullptr);
    data = {};
    data.api = FgInputTagForFrame;
    data.viewport = vp;
    data.frame = batched ? g_batch.lastFrame : f.frame;
    data.count = static_cast<uint32_t>(_countof(tags));
    data.tagMask = data.nonNullMask = data.presentMask = 0x03;
    data.zeroMotionStatus = !batched && f.clearOnly ? ZeroMotionFrameTagSyntheticClearOnly
                                        : ZeroMotionFrameTagSynthetic;
    if (result != sl::Result::eOk)
        g_faulted.store(true, std::memory_order_release);
    return true;
}

void ReportObservation(const FgInputData& data, sl::Result result)
{
    if (!Enabled()) return;
    if (g_faulted.load(std::memory_order_acquire)) {
        Report(ContinuityFaulted, data.viewport, data.frame,
            data.zeroMotionHr ? data.zeroMotionHr : static_cast<uint32_t>(result));
        return;
    }
    if (data.zeroMotionStatus == ZeroMotionFrameTagPrepared)
        Report(ContinuityPrepared, data.viewport, data.frame, 0,
            data.zeroMotionWidth, data.zeroMotionHeight);
    else if (data.zeroMotionStatus == ZeroMotionFrameTagRejected)
        Report(ContinuityRejected, data.viewport, data.frame, data.zeroMotionHr,
            data.zeroMotionWidth, data.zeroMotionHeight);
    else if (data.zeroMotionStatus == ZeroMotionFrameTagSynthetic ||
             data.zeroMotionStatus == ZeroMotionFrameTagSyntheticClearOnly) {
        if (result == sl::Result::eOk && g_successSink) g_successSink();
        Report(ContinuityActive, data.viewport, data.frame);
    }
}

void OnUnload()
{
    // Initial unload/reload before any native On is normal in some games.
    if (Enabled() && g_owner.load(std::memory_order_acquire)) {
        g_faulted.store(true, std::memory_order_release);
        Report(ContinuityUnloaded);
    }
}
} // namespace FrameTagContinuity
