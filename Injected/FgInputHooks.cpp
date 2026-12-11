#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include "FgInputHooks.h"
#include <sl_reflex.h>
#include <sl_dlss_g.h>
#include <atomic>
#include <wchar.h>
#include "ExperimentalZeroMotion.h"
#include "ExperimentalDeadzone.h"
#include "FrameTagContinuity.h"

namespace FgInputHooks {
namespace {
ReflexProbeProtocol::SharedState* g_shared = nullptr;
void (*g_reportError)(const wchar_t*) = nullptr;

bool IsFgInputTraceEnabled()
{
    return g_shared && g_shared->probeDlssFgEnabled != 0 && g_shared->traceFgInputs != 0;
}
void SetSharedError(const wchar_t* message)
{
    if (g_reportError)
        g_reportError(message);
}
const wchar_t* PathFileName(const wchar_t* path)
{
    if (!path)
        return L"";

    const wchar_t* slash = wcsrchr(path, L'\\');
    const wchar_t* slash2 = wcsrchr(path, L'/');
    if (!slash || (slash2 && slash2 > slash))
        slash = slash2;
    return slash ? slash + 1 : path;
}
} // namespace

void PublishContinuityStatus(uint32_t status, uint32_t viewport, uint32_t frame,
    uint32_t hr, uint32_t width, uint32_t height);
void PublishContinuitySuccess()
{
    if (!g_shared) return;
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    InterlockedExchange64(&g_shared->continuityLastSuccessQpc, qpc.QuadPart);
}

void Initialize(ReflexProbeProtocol::SharedState* shared, void (*reportError)(const wchar_t*))
{
    g_shared = shared;
    g_reportError = reportError;
    FrameTagContinuity::SetStatusSink(&PublishContinuityStatus);
    FrameTagContinuity::SetSuccessSink(&PublishContinuitySuccess);
    FrameTagContinuity::Initialize(shared && shared->probeDlssFgEnabled &&
        shared->syntheticFgInputs);
}

// Core SL2 exports. Explicit legacy signature avoids deprecated alias warnings.
using FgInputTagFn = sl::Result(const sl::ViewportHandle&, const sl::ResourceTag*,
    uint32_t, sl::CommandBuffer*);
using FgInputTagForFrameFn = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&,
    const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);
// Recursion here is an invalid forwarding chain, not a successful FG call.
// Never call the same predecessor again on this thread. Report the fault
// explicitly instead of exhausting the stack or fabricating success.
thread_local uint32_t g_fgInputActiveMask = 0;
volatile LONG g_fgInputRecursionReported = 0;
struct FgInputCallScope {
    const uint32_t bit;
    const bool entered;
    explicit FgInputCallScope(uint32_t api)
        : bit(1u << api), entered((g_fgInputActiveMask & bit) == 0)
    {
        if (entered)
            g_fgInputActiveMask |= bit;
        else if (InterlockedCompareExchange(&g_fgInputRecursionReported, 1, 0) == 0)
            SetSharedError(L"Experimental FG input forwarding recursed; nested call rejected.");
    }
    ~FgInputCallScope()
    {
        if (entered)
            g_fgInputActiveMask &= ~bit;
    }
};
std::atomic<PFun_slSetConstants*> g_realInputConstants{nullptr};
std::atomic<FgInputTagFn*> g_realInputTag{nullptr};
std::atomic<FgInputTagForFrameFn*> g_realInputTagForFrame{nullptr};
std::atomic<PFun_slGetNewFrameToken*> g_realInputFrameToken{nullptr};
std::atomic<PFun_slSetFeatureLoaded*> g_realInputFeatureLoaded{nullptr};
// Positive control: substitute only while viewport 0 has a successful native
// On request and forwarded On. Never substitute during the forced-Off path.
std::atomic<bool> g_zeroMotionNativeOn{false};
std::atomic<bool> g_hudlessReady{false};
std::atomic<bool> g_continuityFaulted{false};
std::atomic<uint32_t> g_continuityCalls{0};
std::atomic<bool> g_continuityEverSubmitted{false};
SRWLOCK g_continuityLock = SRWLOCK_INIT;
bool g_continuityNativePhase = false; // Protected by g_continuityLock.

void UpdateZeroMotionGate(const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    if (data.viewport == 0 && ExperimentalZeroMotion::Enabled())
        g_zeroMotionNativeOn.store(result == sl::Result::eOk &&
            data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
            data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn),
            std::memory_order_release);
}

ReflexProbeProtocol::FgInputData NewFgInput(uint32_t api)
{
    ReflexProbeProtocol::FgInputData d{};
    d.api = api;
    d.viewport = d.frame = d.reset = d.cameraMotion = d.depthInverted =
        ReflexProbeProtocol::kFgInputUnknown;
    return d;
}

void PublishFgInput(const ReflexProbeProtocol::FgInputData& data, sl::Result result,
                    bool operational = false)
{
    if (!IsFgInputTraceEnabled() && !operational)
        return;
    const LONG callSequence = InterlockedIncrement(&g_shared->fgInputCallSerial);
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    auto& event = g_shared->events[index];
    InterlockedExchange(&event.sequence, 0);
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = ReflexProbeProtocol::FgInputEvent;
    event.callSequence = callSequence;
    event.backend = ReflexProbeProtocol::ReflexBackendUnknown;
    event.requestedMode = event.effectiveMode = 0;
    event.requestedUs = event.effectiveUs = 0;
    event.result = static_cast<LONG>(result);
    event.fgInput = data;
    event.fgTraceThreadId = GetCurrentThreadId();
    InterlockedExchange(&event.sequence, serial);
}

void PublishContinuityStatus(uint32_t status, uint32_t viewport, uint32_t frame,
    uint32_t hr, uint32_t width, uint32_t height)
{
    using namespace ReflexProbeProtocol;
    if (g_shared && status != ContinuitySequential && status != ContinuityBatched) {
        if (status == ContinuityPrepared) {
            // Preparation is progress, not evidence that intervention is active.
            InterlockedCompareExchange(&g_shared->continuityStatus, status, ContinuityWaiting);
        } else {
            InterlockedExchange(&g_shared->continuityStatus, status);
        }
    }
    auto d = NewFgInput(FgInputTagForFrame);
    d.viewport = viewport;
    d.frame = frame;
    d.zeroMotionStatus = ZeroMotionContinuityOperational;
    d.version = status;
    d.zeroMotionHr = hr;
    d.zeroMotionWidth = width;
    d.zeroMotionHeight = height;
    PublishFgInput(d, sl::Result::eOk, true);
}

uint32_t FgTagBit(sl::BufferType type)
{
    // Streamline stable buffer IDs; UIAlpha (69) arrived in newer SDKs.
    switch (type) {
    case 0: return 0x01;  // depth
    case 1: return 0x02;  // motion vectors
    case 2: return 0x04;  // HUDless
    case 23: return 0x08; // UI color and alpha
    case 49: return 0x10; // linear depth
    case 48: return 0x20; // high-res depth
    case 53: return 0x40; // backbuffer
    case 69: return 0x80; // UI alpha
    default: return 0;
    }
}

// Deadzone .61 provided plausible candidate native pointers and states.
 // Probe only the first eligible object per known tag type, not every frame.
 // No native object is retained or written, and no GPU work is submitted.
struct DeadzoneNativeSample {
    SRWLOCK lock = SRWLOCK_INIT;
    ReflexProbeProtocol::FgNativeDesc desc{};
};
DeadzoneNativeSample g_deadzoneNativeSamples[5]{};

void ReleaseD3D12SampleResource(ID3D12Resource* resource)
{
    __try {
        if (resource)
            resource->Release();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Diagnostic-only, bounded to the first sample of each type.
    }
}

void QueryD3D12NativeDesc(ReflexProbeProtocol::FgNativeDesc& out, void* native)
{
    using namespace ReflexProbeProtocol;
    ID3D12Resource* resource = nullptr;
    __try {
        const HRESULT hr = reinterpret_cast<IUnknown*>(native)->QueryInterface(
            IID_PPV_ARGS(&resource));
        out.hr = static_cast<uint32_t>(hr);
        if (FAILED(hr) || !resource) {
            out.status = FgNativeDescQueryFailed;
        } else {
            const auto desc = resource->GetDesc();
            out.dimension = static_cast<uint32_t>(desc.Dimension);
            out.format = static_cast<uint32_t>(desc.Format);
            out.width = desc.Width <= UINT32_MAX ? static_cast<uint32_t>(desc.Width) : 0;
            out.height = desc.Height;
            out.arraySize = desc.DepthOrArraySize;
            out.mipLevels = desc.MipLevels;
            out.samples = desc.SampleDesc.Count;
            out.sampleQuality = desc.SampleDesc.Quality;
            out.flags = static_cast<uint32_t>(desc.Flags);
            out.status = FgNativeDescVerified;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        out.status = FgNativeDescException;
    }
    ReleaseD3D12SampleResource(resource);
}

void SampleDeadzoneNativeDesc(ReflexProbeProtocol::FgTagDetail& out,
                              const sl::Resource* resource)
{
    using namespace ReflexProbeProtocol;
    if (out.nativePresent != 1)
        return;
    unsigned index;
    switch (out.type) {
    case 0: index = 0; break;
    case 1: index = 1; break;
    case 2: index = 2; break;
    case 53: index = 3; break;
    case 23: index = 4; break;
    default: return;
    }
    auto& slot = g_deadzoneNativeSamples[index];
    if (!TryAcquireSRWLockExclusive(&slot.lock))
        return;
    if (slot.desc.status == FgNativeDescNone) {
        // This is the known D3D12 game, and the descriptor header and
        // scalar reads have already passed the preceding checks.
        // Reject Vulkan-style descriptors and nontexture resource types.
        __try {
            if (resource->type == sl::ResourceType::eTex2d &&
                !resource->memory && !resource->view && resource->native)
                QueryD3D12NativeDesc(slot.desc, resource->native);
            else
                slot.desc.status = FgNativeDescRejected;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            slot.desc = {};
            slot.desc.status = FgNativeDescException;
        }
    }
    out.firstNativeDesc = slot.desc;
    ReleaseSRWLockExclusive(&slot.lock);
}

// Explicit D3D12-only diagnostic, independent of executable identity. The
// operator must know the target rendering API. Never probe arbitrary
// Vulkan handles merely because scalar Resource fields look plausible.
// Keep a bounded first-sample cache separate from Deadzone readiness.
struct NativeDescSample {
    bool used = false;
    uint32_t viewport = 0, type = 0, width = 0, height = 0, state = 0;
    ReflexProbeProtocol::FgNativeDesc desc{};
};
SRWLOCK g_nativeDescLock = SRWLOCK_INIT;
NativeDescSample g_nativeDescSamples[32]{};

bool ExplicitD3D12SamplingEnabled()
{
    if (FrameTagContinuity::Enabled()) return true;
    static const bool enabled = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_D3D12_DESCRIPTORS",
                                      value, 2) == 1 && value[0] == L'1';
    }();
    return enabled;
}

void SampleExplicitD3D12Desc(uint32_t viewport,
                             ReflexProbeProtocol::FgTagDetail& out,
                             const sl::Resource* resource)
{
    using namespace ReflexProbeProtocol;
    if (out.nativePresent != 1 ||
        out.resourceVersion != sl::kStructVersion1 ||
        (!FgTagBit(out.type) && out.type != 3 && out.type != 4))
        return;
    if (!TryAcquireSRWLockExclusive(&g_nativeDescLock))
        return;
    NativeDescSample* freeSlot = nullptr;
    NativeDescSample* slot = nullptr;
    for (auto& entry : g_nativeDescSamples) {
        if (!entry.used) {
            if (!freeSlot)
                freeSlot = &entry;
        } else if (entry.viewport == viewport && entry.type == out.type &&
                   entry.width == out.extentWidth && entry.height == out.extentHeight &&
                   entry.state == out.state) {
            slot = &entry;
            break;
        }
    }
    if (!slot && freeSlot) {
        slot = freeSlot;
        slot->used = true;
        slot->viewport = viewport;
        slot->type = out.type;
        slot->width = out.extentWidth;
        slot->height = out.extentHeight;
        slot->state = out.state;
        __try {
            if (resource->structType == sl::Resource::s_structType &&
                resource->structVersion == sl::kStructVersion1 &&
                resource->type == sl::ResourceType::eTex2d &&
                !resource->memory && !resource->view && resource->native)
                QueryD3D12NativeDesc(slot->desc, resource->native);
            else
                slot->desc.status = FgNativeDescRejected;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            slot->desc = {};
            slot->desc.status = FgNativeDescException;
        }
    }
    if (slot)
        out.firstNativeDesc = slot->desc;
    ReleaseSRWLockExclusive(&g_nativeDescLock);
}

// The public v1 Resource layout is a candidate for the zero-header
// descriptors seen in Deadzone. Keep scalar reads separate from the
// bounded native-interface probe; neither authorizes substitution.
void ReadDeadzoneResourceDetails(ReflexProbeProtocol::FgTagDetail& out,
                                 const sl::Resource* resource)
{
    __try {
        out.resourceVersion = static_cast<uint32_t>(resource->structVersion);
        out.resourceGuidFirst = resource->structType.data1;
        const bool verified = resource->structVersion == sl::kStructVersion1 &&
            resource->structType == sl::Resource::s_structType;
        const sl::StructType zeroGuid{};
        const bool zeroHeader = resource->structVersion == 0 &&
            resource->structType == zeroGuid && !resource->next;
        if (!verified && !zeroHeader)
            return;
        // Publish the candidate payload as a unit only after every read
        // succeeds. No pointer value is retained or transferred.
        auto sample = out;
        sample.nativePresent = resource->native ? 1u : 0u;
        sample.format = resource->nativeFormat;
        sample.width = resource->width;
        sample.height = resource->height;
        sample.state = resource->state;
        out = sample;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Preserve the unknown payload if the descriptor cannot be read.
    }
}

// Generic scalar observation. Never guess array stride from an unknown
// tag version. Native COM sampling remains restricted to the demonstrated
// D3D12 reference; scalar observation does not imply a rendering API.
void InspectTagDetails(ReflexProbeProtocol::FgInputData& d,
                               const sl::ResourceTag* tags, uint32_t count)
{
    using namespace ReflexProbeProtocol;
    if ((!IsFgInputTraceEnabled() && !FrameTagContinuity::Enabled()) || !tags)
        return;
    static const bool sampleNativeD3D12 = g_shared &&
        _wcsicmp(PathFileName(g_shared->targetPath), L"DeadzoneSteam-Win64-Shipping.exe") == 0;
    const uint32_t limit = count < kFgTagDetailLimit ? count : kFgTagDetailLimit;
    for (uint32_t i = 0; i < limit; ++i) {
        auto& out = d.details[i];
        out.tagVersion = out.tagGuidFirst = out.type = out.lifecycle = kFgInputUnknown;
        out.resourceVersion = out.resourceGuidFirst = out.nativePresent = kFgInputUnknown;
        out.format = out.width = out.height = out.state = kFgInputUnknown;
        out.extentWidth = out.extentHeight = kFgInputUnknown;
        ++d.detailCount;
        const auto& tag = tags[i];
        out.tagVersion = static_cast<uint32_t>(tag.structVersion);
        out.tagGuidFirst = tag.structType.data1;
        if (tag.structType != sl::ResourceTag::s_structType ||
            tag.structVersion != sl::kStructVersion1)
            break;
        out.type = static_cast<uint32_t>(tag.type);
        out.lifecycle = static_cast<uint32_t>(tag.lifecycle);
        out.extentWidth = tag.extent.width;
        out.extentHeight = tag.extent.height;
        if (!tag.resource) {
            out.nativePresent = 0;
            continue;
        }
        ReadDeadzoneResourceDetails(out, tag.resource);
        if (!IsFgInputTraceEnabled()) continue;
        if (sampleNativeD3D12)
            SampleDeadzoneNativeDesc(out, tag.resource);
        else if (ExplicitD3D12SamplingEnabled())
            SampleExplicitD3D12Desc(d.viewport, out, tag.resource);
    }
}

void InspectFgTags(ReflexProbeProtocol::FgInputData& d, const sl::ResourceTag* tags,
                   uint32_t count)
{
    d.count = count;
    d.uninspected = count;
    InspectTagDetails(d, tags, count);
    if (!tags)
        return;
    constexpr uint32_t maxTags = 256;
    const uint32_t limit = count < maxTags ? count : maxTags;
    for (uint32_t i = 0; i < limit; ++i) {
        const auto& tag = tags[i];
        // Stop at unknown array version; never walk an unknown stride.
        if (tag.structVersion != sl::kStructVersion1 ||
            tag.structType != sl::ResourceTag::s_structType)
            break;
        const uint32_t bit = FgTagBit(tag.type);
        if (!bit || (tag.resource &&
            (tag.resource->structVersion != sl::kStructVersion1 ||
             tag.resource->structType != sl::Resource::s_structType)))
            continue;
        --d.uninspected;
        d.tagMask |= bit;
        if (tag.resource && tag.resource->native)
            d.nonNullMask |= bit;
        else
            d.nullMask |= bit;
        switch (tag.lifecycle) {
        case sl::ResourceLifecycle::eOnlyValidNow: d.nowMask |= bit; break;
        case sl::ResourceLifecycle::eValidUntilEvaluate: d.evaluateMask |= bit; break;
        case sl::ResourceLifecycle::eValidUntilPresent: d.presentMask |= bit; break;
        default: break;
        }
    }
}

// Bounded forced-Off intervals, rearmed by fresh native observations. The private textures
// are immutable and fence-complete. SL permits a null command list for
// eValidUntilPresent tags; do not borrow a volatile game command list.
void ContinueFgInputs(const sl::ViewportHandle& viewport,
                      const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    if (!ExperimentalZeroMotion::ContinueInputsEnabled() || !IsFgInputTraceEnabled() ||
        data.viewport != 0 || g_continuityFaulted.load(std::memory_order_acquire))
        return;
    if (!TryAcquireSRWLockExclusive(&g_continuityLock))
        return;
    const ExperimentalZeroMotion::LockScope lock{&g_continuityLock};
    if (g_continuityFaulted.load(std::memory_order_acquire))
        return;
    const bool acceptedOn = result == sl::Result::eOk &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    const bool nativeOn = acceptedOn &&
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn);
    if (nativeOn) {
        if (!g_continuityNativePhase) {
            g_continuityNativePhase = true;
            // A new native interval must prove its own compatible inputs.
            // Keep the immutable allocation, discard only learned readiness.
            g_continuityCalls.store(0, std::memory_order_relaxed);
            g_hudlessReady.store(false, std::memory_order_release);
            ExperimentalZeroMotion::RecordAccepted(false, nullptr);
            ExperimentalZeroMotion::RecordAccepted(true, nullptr);
        }
        return;
    }
    g_continuityNativePhase = false;
    const bool eligible = acceptedOn &&
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOff);
    if (!eligible) {
        // An unsupported mode or unsuccessful setter cannot authorize a
        // later forced-On interval without another native observation.
        g_hudlessReady.store(false, std::memory_order_release);
        if (result != sl::Result::eOk &&
            g_continuityEverSubmitted.load(std::memory_order_acquire))
            g_continuityFaulted.store(true, std::memory_order_release);
        return;
    }
    const auto calls = g_continuityCalls.load(std::memory_order_relaxed);
    if (calls >= 1800)
        return;
    if (!g_hudlessReady.load(std::memory_order_acquire))
        return;
    ExperimentalZeroMotion::PreparedInput motion, depth;
    if (!ExperimentalZeroMotion::Snapshot(false, motion) ||
        !ExperimentalZeroMotion::Snapshot(true, depth) ||
        motion.device != depth.device ||
        motion.width != depth.width || motion.height != depth.height)
        return;
    // Learn initial dimensions from the private allocations; retain the
    // demonstrated formats and require full-size matching native extents.
    if (motion.format != DXGI_FORMAT_R16G16B16A16_FLOAT ||
        depth.format != DXGI_FORMAT_R32_TYPELESS ||
        motion.extent.width != motion.width || motion.extent.height != motion.height ||
        depth.extent.width != depth.width || depth.extent.height != depth.height)
        return;
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTag);
    auto* real = g_realInputTag.load();
    if (!scope.entered || !real)
        return;

    sl::Resource mv(sl::ResourceType::eTex2d, motion.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    mv.width = motion.width;
    mv.height = motion.height;
    mv.nativeFormat = motion.format;
    mv.mipLevels = mv.arrayLayers = 1;
    mv.flags = 0;
    sl::Resource z(sl::ResourceType::eTex2d, depth.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    z.width = depth.width;
    z.height = depth.height;
    z.nativeFormat = depth.format;
    z.mipLevels = z.arrayLayers = 1;
    z.flags = 0;
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&mv, sl::kBufferTypeMotionVectors,
            sl::ResourceLifecycle::eValidUntilPresent, &motion.extent),
        sl::ResourceTag(&z, sl::kBufferTypeDepth,
            sl::ResourceLifecycle::eValidUntilPresent, &depth.extent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor,
            sl::ResourceLifecycle::eValidUntilPresent)
    };
    g_continuityEverSubmitted.store(true, std::memory_order_release);
    const auto tagResult = real(viewport, tags, 3, nullptr);
    g_continuityCalls.store(calls + 1, std::memory_order_relaxed);
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTag);
    d.viewport = data.viewport;
    InspectFgTags(d, tags, 3);
    d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionSynthetic;
    PublishFgInput(d, tagResult);
    if (tagResult != sl::Result::eOk)
        g_continuityFaulted.store(true, std::memory_order_release);
}

// First Deadzone continuity control: use an observed current render-side
// index, never a setter ordinal or the other thread's last token.
void ContinueDeadzoneInputs(const sl::ViewportHandle& viewport,
                            const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    using namespace ReflexProbeProtocol;
    if (data.viewport != 1 || !IsFgInputTraceEnabled() || !ExperimentalDeadzone::ContinueEnabled())
        return;
    namespace dz = ExperimentalDeadzone;
    auto& f = dz::g_frame;
    const bool fresh = f.fresh;
    const bool nativeConstants = f.nativeConstants;
    const bool nativeTags = f.nativeTags;
    dz::EndFrameObservation();
    if (dz::g_faulted.load(std::memory_order_acquire))
        return;
    const bool accepted = result == sl::Result::eOk &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    if (!accepted) {
        f.armed = false;
        if (result != sl::Result::eOk)
            dz::g_faulted.store(true, std::memory_order_release);
        return;
    }
    if (data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) ||
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto)) {
        f.armed = fresh && nativeConstants && nativeTags && f.frame == f.constantsFrame;
        if (f.armed)
            f.lastSubmittedFrame = f.constantsFrame;
        dz::LearnOtherThread(f);
        return;
    }
    if (!f.armed || nativeConstants || nativeTags ||
        data.mode != static_cast<uint32_t>(sl::DLSSGMode::eOff))
        return;

    // A fresh same-thread observation always takes precedence. Otherwise,
    // try only the exact next index actually observed on the second thread.
    // Its association with this presentation is an experimental hypothesis,
    // not an established Streamline/UE API contract.
    uint32_t index = f.frame;
    const bool otherThread = !fresh;
    if (otherThread && !dz::OtherThreadNextFrame(f, index))
        return;
    if (index <= f.lastSubmittedFrame)
        return;

    auto* tokenFn = g_realInputFrameToken.load();
    auto* constantsFn = g_realInputConstants.load();
    auto* tagFn = g_realInputTag.load();
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* motion = nullptr;
    D3D12_RESOURCE_DESC depthDesc{}, motionDesc{};
    if (!tokenFn || !constantsFn || !tagFn || !dz::PreparedTextures(depth, motion, depthDesc, motionDesc))
        return;
    const FgInputCallScope tokenScope(FgInputFrameToken);
    const FgInputCallScope constantsScope(FgInputConstants);
    const FgInputCallScope tagScope(FgInputTag);
    if (!tokenScope.entered || !constantsScope.entered || !tagScope.entered)
        return;
    dz::g_attempts.fetch_add(1, std::memory_order_relaxed);

    sl::FrameToken* token = nullptr;
    const auto tokenResult = tokenFn(token, &index);
    auto td = NewFgInput(FgInputFrameToken);
    td.explicitFrameIndex = 1;
    td.requestedFrame = index;
    if (tokenResult == sl::Result::eOk && token)
        td.frame = static_cast<uint32_t>(*token);
    td.zeroMotionStatus = ZeroMotionSynthetic;
    td.count = otherThread ? 1u : 0u; // token event: alternative source marker
    PublishFgInput(td, tokenResult);
    if (tokenResult != sl::Result::eOk || !token || td.frame != index) {
        dz::g_faulted.store(true, std::memory_order_release);
        return;
    }

    const auto values = dz::SyntheticConstants(f, index);
    const auto constantsResult = constantsFn(values, *token, viewport);
    auto cd = NewFgInput(FgInputConstants);
    cd.viewport = data.viewport;
    cd.frame = index;
    cd.version = static_cast<uint32_t>(values.structVersion);
    cd.reset = static_cast<uint32_t>(values.reset);
    cd.cameraMotion = static_cast<uint32_t>(values.cameraMotionIncluded);
    cd.depthInverted = static_cast<uint32_t>(values.depthInverted);
    cd.zeroMotionStatus = ZeroMotionSynthetic;
    PublishFgInput(cd, constantsResult);
    if (constantsResult != sl::Result::eOk) {
        dz::g_faulted.store(true, std::memory_order_release);
        return;
    }

    sl::Resource z(sl::ResourceType::eTex2d, depth, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    z.width = static_cast<uint32_t>(depthDesc.Width);
    z.height = depthDesc.Height;
    z.nativeFormat = static_cast<uint32_t>(depthDesc.Format);
    z.mipLevels = depthDesc.MipLevels;
    z.arrayLayers = depthDesc.DepthOrArraySize;
    z.flags = static_cast<uint32_t>(depthDesc.Flags);
    sl::Resource mv(sl::ResourceType::eTex2d, motion, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    mv.width = static_cast<uint32_t>(motionDesc.Width);
    mv.height = motionDesc.Height;
    mv.nativeFormat = static_cast<uint32_t>(motionDesc.Format);
    mv.mipLevels = motionDesc.MipLevels;
    mv.arrayLayers = motionDesc.DepthOrArraySize;
    mv.flags = static_cast<uint32_t>(motionDesc.Flags);
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&z, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &f.depthExtent),
        sl::ResourceTag(&mv, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &f.motionExtent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent)
    };
    const auto tagResult = tagFn(viewport, tags, _countof(tags), nullptr);
    auto d = NewFgInput(FgInputTag);
    d.viewport = data.viewport;
    d.frame = index; // association recorded by probe; legacy slSetTag has no token parameter
    // These are our own known resources: avoid the Deadzone first-native
    // description sampler for this synthetic event.
    d.count = _countof(tags);
    d.tagMask = d.presentMask = 0x07u;
    d.nonNullMask = 0x03u;
    d.nullMask = 0x04u;
    d.zeroMotionStatus = ZeroMotionSynthetic;
    PublishFgInput(d, tagResult);
    f.lastSubmittedFrame = index;
    if (tagResult != sl::Result::eOk)
        dz::g_faulted.store(true, std::memory_order_release);
}

void OnSetOptions(const sl::ViewportHandle& viewport,
                  const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    ContinueFgInputs(viewport, data, result);
    ContinueDeadzoneInputs(viewport, data, result);
    FrameTagContinuity::ObserveOptions(data, result);
}

void OnGetState(uint32_t viewport)
{
    if (viewport == 0 && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::EndFrameObservation();
}

LONG RetainedReflexMode(LONG requestedMode)
{
    return ExperimentalDeadzone::KeepReflexEnabled() && requestedMode == 0 &&
        ExperimentalDeadzone::g_reflexWasActive.load(std::memory_order_acquire)
        ? 1 : requestedMode;
}

void ObserveReflexResult(LONG requestedMode, sl::Result result)
{
    if (!ExperimentalDeadzone::KeepReflexEnabled())
        return;
    if (result != sl::Result::eOk)
        ExperimentalDeadzone::g_reflexWasActive.store(false, std::memory_order_release);
    else if (requestedMode == 1 || requestedMode == 2)
        ExperimentalDeadzone::g_reflexWasActive.store(true, std::memory_order_release);
}

sl::Result HookFgInputConstants(const sl::Constants& values, const sl::FrameToken& frame,
                               const sl::ViewportHandle& viewport)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputConstants);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputConstants.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputConstants);
    d.viewport = static_cast<uint32_t>(viewport);
    d.frame = static_cast<uint32_t>(frame);
    d.version = static_cast<uint32_t>(values.structVersion);
    if (values.structVersion == sl::kStructVersion1 ||
        values.structVersion == sl::kStructVersion2) {
        d.reset = static_cast<uint32_t>(values.reset);
        d.cameraMotion = static_cast<uint32_t>(values.cameraMotionIncluded);
        d.depthInverted = static_cast<uint32_t>(values.depthInverted);
    }
    const auto result = real(values, frame, viewport);
    if (d.viewport == 1 && IsFgInputTraceEnabled() && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::ObserveConstants(values, d.frame, result == sl::Result::eOk);
    if (FrameTagContinuity::Enabled())
        FrameTagContinuity::ObserveConstants(values, d.viewport, d.frame, result);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputTag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                         uint32_t count, sl::CommandBuffer* cmd)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTag);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputTag.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTag);
    d.viewport = static_cast<uint32_t>(viewport);
    InspectFgTags(d, tags, count);
    if (d.viewport == 1 && IsFgInputTraceEnabled() && ExperimentalDeadzone::Enabled()) {
        ExperimentalDeadzone::Prepare(tags, count, cmd, d);
        const auto result = real(viewport, tags, count, cmd);
        if (ExperimentalDeadzone::ContinueEnabled())
            ExperimentalDeadzone::ObserveTags(tags, count, d, result == sl::Result::eOk);
        PublishFgInput(d, result);
        return result;
    }
    // Continuity mode learns from native tags without altering them.
    // Positive controls remain available separately (without CONTINUE_INPUTS).
    if (ExperimentalZeroMotion::ContinueInputsEnabled()) {
        const bool learn = d.viewport == 0 &&
            !g_continuityFaulted.load(std::memory_order_acquire) &&
            g_zeroMotionNativeOn.load(std::memory_order_acquire);
        const bool depth = d.tagMask == 0x01u;
        const bool motion = d.tagMask == 0x02u;
        bool prepared = false;
        bool hudless = false;
        if (learn && (depth || motion)) {
            prepared = ExperimentalZeroMotion::Select(tags, count, cmd, d, depth) != nullptr;
            if (prepared)
                d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionPrepared;
        } else if (learn && d.tagMask == 0x04u) {
            hudless = tags && count == 1 &&
                tags[0].structVersion == sl::kStructVersion1 &&
                tags[0].type == sl::kBufferTypeHUDLessColor && !tags[0].next &&
                tags[0].lifecycle == sl::ResourceLifecycle::eOnlyValidNow &&
                tags[0].resource && tags[0].resource->structVersion == sl::kStructVersion1 &&
                !tags[0].resource->next && tags[0].resource->native;
            d.zeroMotionStatus = hudless ? ReflexProbeProtocol::ZeroMotionPrepared
                                        : ReflexProbeProtocol::ZeroMotionUnsupported;
        }
        // Always forward exactly the application's original pointer, count,
        // and command buffer. No replacement or clearing on any native tag.
        const auto result = real(viewport, tags, count, cmd);
        if (learn && (depth || motion))
            ExperimentalZeroMotion::RecordAccepted(depth,
                prepared && result == sl::Result::eOk ? &tags[0].extent : nullptr);
        else if (learn && d.tagMask == 0x04u)
            g_hudlessReady.store(hudless && result == sl::Result::eOk,
                std::memory_order_release);
        PublishFgInput(d, result);
        return result;
    }
    // Third positive control: explicitly remove the optional HUDless tag.
    // Preserve the application's native On gate and never invent a successful
    // call. The original metadata is logged alongside the actual SL result.
    if (d.viewport == 0 && d.tagMask == 0x04u &&
        g_zeroMotionNativeOn.load(std::memory_order_acquire) &&
        ExperimentalZeroMotion::ClearHudlessEnabled()) {
        d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionUnsupported;
        g_hudlessReady.store(false, std::memory_order_release);
        if (tags && count == 1 && tags[0].structVersion == sl::kStructVersion1 &&
            tags[0].type == sl::kBufferTypeHUDLessColor && !tags[0].next &&
            tags[0].lifecycle == sl::ResourceLifecycle::eOnlyValidNow &&
            tags[0].resource && tags[0].resource->structVersion == sl::kStructVersion1 &&
            !tags[0].resource->next && tags[0].resource->native) {
            sl::ResourceTag clear(nullptr, sl::kBufferTypeHUDLessColor,
                sl::ResourceLifecycle::eValidUntilPresent);
            const auto result = real(viewport, &clear, 1, cmd);
            g_hudlessReady.store(result == sl::Result::eOk, std::memory_order_release);
            d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionApplied;
            PublishFgInput(d, result);
            return result;
        }
    }
    const bool motion = d.tagMask == 0x02u;
    const bool depth = d.tagMask == 0x01u;
    if (d.viewport == 0 &&
        g_zeroMotionNativeOn.load(std::memory_order_acquire) &&
        ((motion && ExperimentalZeroMotion::Enabled()) ||
         (depth && ExperimentalZeroMotion::DepthEnabled()))) {
        if (auto* texture = ExperimentalZeroMotion::Select(tags, count, cmd, d, depth)) {
            sl::Resource replacement(sl::ResourceType::eTex2d, texture, nullptr, nullptr,
                static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
            replacement.width = d.zeroMotionWidth;
            replacement.height = d.zeroMotionHeight;
            replacement.nativeFormat = d.zeroMotionFormat;
            replacement.mipLevels = replacement.arrayLayers = 1;
            replacement.flags = 0;
            sl::ResourceTag tag(&replacement, tags[0].type,
                sl::ResourceLifecycle::eOnlyValidNow, &tags[0].extent);
            const auto result = real(viewport, &tag, 1, cmd);
            // Report the original metadata plus substitution status and the real
            // SL result. Do not retry the tag: the first call may have side effects.
            PublishFgInput(d, result);
            return result;
        }
    }
    const auto result = real(viewport, tags, count, cmd);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputTagForFrame(const sl::FrameToken& frame, const sl::ViewportHandle& viewport,
                                 const sl::ResourceTag* tags, uint32_t count, sl::CommandBuffer* cmd)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTagForFrame);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputTagForFrame.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTagForFrame);
    d.viewport = static_cast<uint32_t>(viewport);
    d.frame = static_cast<uint32_t>(frame);
    InspectFgTags(d, tags, count);
    const auto result = real(frame, viewport, tags, count, cmd);
    const bool complete = FrameTagContinuity::Enabled() &&
        FrameTagContinuity::ObserveTag(tags, count, d, result);
    PublishFgInput(d, result);
    FrameTagContinuity::ReportObservation(d, result);
    if (complete) {
        ReflexProbeProtocol::FgInputData synthetic{};
        sl::Result syntheticResult = sl::Result::eErrorInvalidState;
        if (FrameTagContinuity::Submit(real, frame, viewport, synthetic, syntheticResult)) {
            PublishFgInput(synthetic, syntheticResult);
            FrameTagContinuity::ReportObservation(synthetic, syntheticResult);
        }
    }
    return result;
}

sl::Result HookFgInputFrameToken(sl::FrameToken*& token, const uint32_t* frameIndex)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputFrameToken);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputFrameToken.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputFrameToken);
    if (IsFgInputTraceEnabled()) {
        d.explicitFrameIndex = frameIndex ? 1u : 0u;
        d.requestedFrame = frameIndex ? *frameIndex : 0u;
    }
    const auto result = real(token, frameIndex);
    if (result == sl::Result::eOk && token)
        d.frame = static_cast<uint32_t>(*token);
    if (IsFgInputTraceEnabled() && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::ObserveToken(d.requestedFrame, d.frame,
            d.explicitFrameIndex && token && result == sl::Result::eOk);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputFeatureLoaded(sl::Feature feature, bool loaded)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputFeatureLoaded);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputFeatureLoaded.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    const auto result = real(feature, loaded);
    if (feature == sl::kFeatureDLSS_G) {
        if (!loaded && result == sl::Result::eOk) {
            FrameTagContinuity::OnUnload();
            if (ExperimentalDeadzone::ContinueEnabled())
                ExperimentalDeadzone::g_faulted.store(true, std::memory_order_release);
            g_zeroMotionNativeOn.store(false, std::memory_order_release);
            g_hudlessReady.store(false, std::memory_order_release);
            if (g_continuityEverSubmitted.load(std::memory_order_acquire))
                g_continuityFaulted.store(true, std::memory_order_release);
        }
        auto d = NewFgInput(ReflexProbeProtocol::FgInputFeatureLoaded);
        d.loaded = loaded ? 1u : 0u;
        PublishFgInput(d, result);
    }
    return result;
}

template<typename T>
FARPROC BindFgInputOriginal(std::atomic<T*>& original, FARPROC address, T* hook)
{
    auto* target = reinterpret_cast<T*>(address);
    T* expected = nullptr;
    if (target == hook)
        return address;
    if (!original.compare_exchange_strong(expected, target) && expected != target)
        return address;
    return reinterpret_cast<FARPROC>(hook);
}

FARPROC ResolveFgInputExport(uint32_t api, FARPROC address)
{
    using namespace ReflexProbeProtocol;
    switch (api) {
    case FgInputConstants: return BindFgInputOriginal(g_realInputConstants, address, &HookFgInputConstants);
    case FgInputTag: return BindFgInputOriginal(g_realInputTag, address, &HookFgInputTag);
    case FgInputTagForFrame: return BindFgInputOriginal(g_realInputTagForFrame, address, &HookFgInputTagForFrame);
    case FgInputFrameToken: return BindFgInputOriginal(g_realInputFrameToken, address, &HookFgInputFrameToken);
    case FgInputFeatureLoaded: return BindFgInputOriginal(g_realInputFeatureLoaded, address, &HookFgInputFeatureLoaded);
    default: return address;
    }
}

} // namespace FgInputHooks
