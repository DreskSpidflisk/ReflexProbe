#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include "FgInputHooks.h"
#include "FgInputStatusWriter.h"
#include <sl_reflex.h>
#include <sl_dlss_g.h>
#include <atomic>
#include <wchar.h>
#include <d3d12.h>

namespace FgInputHooks {
namespace {
ReflexProbeProtocol::SharedState* g_shared = nullptr;
void (*g_reportError)(const wchar_t*) = nullptr;
// Constant-initialized: registration may run from another translation
// unit's static initializer. Written once, before any hook is installed.
const InputObserver* g_observer = nullptr;
uint32_t g_observerMask = 0;
bool g_statusEnabled = false;
std::atomic<uint32_t> g_diagnosticUiAlphaTag{0};

bool IsFgInputTraceEnabled()
{
    return g_shared && g_shared->probeDlssFgEnabled != 0 && g_shared->traceFgInputs != 0;
}
void SetSharedError(const wchar_t* message)
{
    if (g_reportError)
        g_reportError(message);
}
} // namespace

bool RegisterInputObserver(const InputObserver* observer)
{
    if (!observer || g_observer)
        return false;
    g_observer = observer;
    return true;
}

uint32_t ObserverApiMask()
{
    return g_observerMask;
}

bool InputStatusEnabled() { return g_statusEnabled; }

void SetDiagnosticUiAlphaTag(uint32_t id)
{
    g_diagnosticUiAlphaTag.store(id, std::memory_order_relaxed);
}

void Initialize(ReflexProbeProtocol::SharedState* shared, void (*reportError)(const wchar_t*))
{
    g_shared = shared;
    g_reportError = reportError;
    g_statusEnabled = shared && shared->probeDlssFgEnabled && shared->observeFgInputs;
    constexpr uint32_t validMask = (1u << ReflexProbeProtocol::FgInputApiCount) - 1;
    g_observerMask = g_observer && g_observer->initialize
        ? g_observer->initialize(shared) & validMask : 0;
}

void NotifySetOptions(const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    if (g_statusEnabled && data.optionsPresent && result == sl::Result::eOk)
        FgInputStatusWriter::Options(g_shared, data.viewport);
    if (g_observerMask && g_observer->setOptions)
        g_observer->setOptions(data, result);
}

void NotifyGetState(uint32_t viewport, sl::Result result)
{
    if (g_observerMask && g_observer->getState)
        g_observer->getState(viewport, result);
}

// Core SL2 exports. Explicit legacy signature avoids deprecated alias warnings.
using FgInputTagFn = sl::Result(const sl::ViewportHandle&, const sl::ResourceTag*,
    uint32_t, sl::CommandBuffer*);
using FgInputTagForFrameFn = TagForFrameFn;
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
            SetSharedError(L"FG input forwarding recursed; nested call rejected.");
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
ReflexProbeProtocol::FgInputData NewFgInput(uint32_t api)
{
    ReflexProbeProtocol::FgInputData d{};
    d.api = api;
    d.viewport = d.frame = d.reset = d.cameraMotion = d.depthInverted =
        ReflexProbeProtocol::kFgInputUnknown;
    return d;
}

void PublishFgInput(const ReflexProbeProtocol::FgInputData& data, sl::Result result)
{
    if (!IsFgInputTraceEnabled())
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


uint32_t FgTagBit(sl::BufferType type)
{
    // Preserve the historical observer mask (including raw ID 69). The
    // diagnostic projection below resolves UI alpha independently, so a
    // reporting fix cannot change Synthetic FG's existing pattern checks.
    switch (type) {
    case 0: return 0x01;  // depth
    case 1: return 0x02;  // motion vectors
    case 2: return 0x04;  // HUDless
    case 23: return 0x08; // UI color and alpha
    case 49: return 0x10; // linear depth
    case 48: return 0x20; // high-res depth
    case 53: return 0x40; // backbuffer
    case 69: return 0x80; // historical observer bit, not a universal UI-alpha ID
    default: return 0;
    }
}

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

// Explicit D3D12-only diagnostic, independent of executable identity. The
// operator must know the target rendering API. Never probe arbitrary
// Vulkan handles merely because scalar Resource fields look plausible.
// Keep a bounded first-sample cache per viewport, type, extent and state.
struct NativeDescSample {
    bool used = false;
    uint32_t viewport = 0, type = 0, width = 0, height = 0, state = 0;
    ReflexProbeProtocol::FgNativeDesc desc{};
};
SRWLOCK g_nativeDescLock = SRWLOCK_INIT;
NativeDescSample g_nativeDescSamples[32]{};

bool ExplicitD3D12SamplingEnabled()
{
    if (g_observerMask) return true;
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

// Accept the public v1 Resource layout and the zero-header descriptors
// some titles submit. Keep scalar reads separate from the bounded
// native-interface probe; neither authorizes substitution.
void ReadResourceDetails(ReflexProbeProtocol::FgTagDetail& out,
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
// tag version. Native COM sampling requires explicit D3D12 opt-in;
// scalar observation does not imply a rendering API.
void InspectTagDetails(ReflexProbeProtocol::FgInputData& d,
                               const sl::ResourceTag* tags, uint32_t count)
{
    using namespace ReflexProbeProtocol;
    // An observer receives the same scalar details as tracing. Native
    // descriptor sampling below remains trace-only.
    if ((!IsFgInputTraceEnabled() && !g_observerMask) || !tags)
        return;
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
        ReadResourceDetails(out, tag.resource);
        if (IsFgInputTraceEnabled() && ExplicitD3D12SamplingEnabled())
            SampleExplicitD3D12Desc(d.viewport, out, tag.resource);
    }
}

// Only the ambiguous IDs need a second, scalar interpretation. Keep
// original observer masks intact; a trace/status projection is made only
// when the submission actually contains a recognized alpha candidate.
struct UiAlphaProjection {
    enum : uint32_t { NonNull = 1, Null = 2, Now = 4, Evaluate = 8, Present = 16 };
    uint32_t originalCount = 0, resolvedCount = 0, flags = 0;

    void Record(const sl::ResourceTag& tag)
    {
        ++resolvedCount;
        flags |= tag.resource && tag.resource->native ? NonNull : Null;
        switch (tag.lifecycle) {
        case sl::ResourceLifecycle::eOnlyValidNow: flags |= Now; break;
        case sl::ResourceLifecycle::eValidUntilEvaluate: flags |= Evaluate; break;
        case sl::ResourceLifecycle::eValidUntilPresent: flags |= Present; break;
        default: break;
        }
    }

    constexpr void Apply(ReflexProbeProtocol::FgInputData& d) const
    {
        constexpr uint32_t bit = 0x80;
        d.tagMask = (d.tagMask & ~bit) | (resolvedCount ? bit : 0);
        d.nonNullMask = (d.nonNullMask & ~bit) | ((flags & NonNull) ? bit : 0);
        d.nullMask = (d.nullMask & ~bit) | ((flags & Null) ? bit : 0);
        d.nowMask = (d.nowMask & ~bit) | ((flags & Now) ? bit : 0);
        d.evaluateMask = (d.evaluateMask & ~bit) | ((flags & Evaluate) ? bit : 0);
        d.presentMask = (d.presentMask & ~bit) | ((flags & Present) ? bit : 0);
        d.uninspected = d.uninspected + originalCount - resolvedCount;
    }
};

constexpr bool ValidUiAlphaProjection()
{
    // Old runtime: recognize ID 68 without changing the stable depth bit.
    ReflexProbeProtocol::FgInputData legacy{};
    legacy.tagMask = legacy.nonNullMask = legacy.presentMask = 1;
    legacy.uninspected = 1;
    UiAlphaProjection{0, 1, UiAlphaProjection::NonNull | UiAlphaProjection::Present}.Apply(legacy);
    if (legacy.tagMask != 0x81 || legacy.nonNullMask != 0x81 ||
        legacy.presentMask != 0x81 || legacy.uninspected != 0) return false;
    // Unknown/colliding raw ID 69: remove its earlier observer evidence.
    ReflexProbeProtocol::FgInputData unknown{};
    unknown.tagMask = unknown.nullMask = unknown.nowMask = 0x80;
    UiAlphaProjection{1, 0, 0}.Apply(unknown);
    if (unknown.tagMask || unknown.nullMask || unknown.nowMask ||
        unknown.uninspected != 1) return false;
    // Both raw IDs present: keep only the version-selected sample.
    ReflexProbeProtocol::FgInputData mixed{};
    mixed.tagMask = mixed.nonNullMask = mixed.presentMask = 0x80;
    mixed.uninspected = 1;
    UiAlphaProjection{1, 1, UiAlphaProjection::Null | UiAlphaProjection::Now}.Apply(mixed);
    return mixed.tagMask == 0x80 && mixed.nullMask == 0x80 &&
        mixed.nowMask == 0x80 && !mixed.nonNullMask && !mixed.presentMask &&
        mixed.uninspected == 1;
}
static_assert(ValidUiAlphaProjection(), "UI-alpha projection must preserve unrelated tag evidence");

void InspectFgTags(ReflexProbeProtocol::FgInputData& d, const sl::ResourceTag* tags,
                   uint32_t count, uint32_t* uncertain, UiAlphaProjection& alpha,
                   bool details = true)
{
    d.count = count;
    d.uninspected = count;
    if (details) InspectTagDetails(d, tags, count);
    if (!tags) {
        if (uncertain && count) *uncertain = ReflexProbeFgInputStatus::kResourceMask;
        return;
    }
    constexpr uint32_t maxTags = 256;
    const uint32_t limit = count < maxTags ? count : maxTags;
    if (uncertain && count > limit) *uncertain = ReflexProbeFgInputStatus::kResourceMask;
    for (uint32_t i = 0; i < limit; ++i) {
        const auto& tag = tags[i];
        // Stop at unknown array version; never walk an unknown stride.
        if (tag.structVersion != sl::kStructVersion1 ||
            tag.structType != sl::ResourceTag::s_structType) {
            if (uncertain) *uncertain = ReflexProbeFgInputStatus::kResourceMask;
            break;
        }
        const uint32_t bit = FgTagBit(tag.type);
        const bool alphaCandidate = tag.type == 68 || tag.type == 69;
        // No version load or additional descriptor inspection for ordinary IDs.
        const bool diagnosticAlpha = alphaCandidate &&
            (g_statusEnabled || IsFgInputTraceEnabled()) &&
            tag.type == g_diagnosticUiAlphaTag.load(std::memory_order_relaxed);
        if (!bit && !diagnosticAlpha) continue;
        if (tag.resource && (tag.resource->structVersion != sl::kStructVersion1 ||
             tag.resource->structType != sl::Resource::s_structType)) {
            if (uncertain) *uncertain |= (bit & ~0x80u) | (diagnosticAlpha ? 0x80u : 0);
            continue;
        }
        if (diagnosticAlpha) alpha.Record(tag);
        if (!bit) continue;
        if (bit == 0x80) ++alpha.originalCount;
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

// Publish corrected diagnostics from the original scalar scan. No copy
// for ordinary tag batches, and never modify data passed to the observer.
void PublishTagDiagnostics(const ReflexProbeProtocol::FgInputData& d,
    const UiAlphaProjection& alpha, uint32_t uncertain,
    bool frameBased, bool synthetic, sl::Result result)
{
    if (!g_statusEnabled && (synthetic || !IsFgInputTraceEnabled())) return;
    const auto publish = [&](const ReflexProbeProtocol::FgInputData& observed) {
        if (g_statusEnabled)
            FgInputStatusWriter::Tags(g_shared, observed, uncertain, frameBased,
                synthetic, result == sl::Result::eOk);
        if (!synthetic)
            PublishFgInput(observed, result);
    };
    if (alpha.originalCount || alpha.resolvedCount) {
        auto projected = d;
        alpha.Apply(projected);
        publish(projected);
    } else {
        publish(d);
    }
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
    if (g_statusEnabled)
        FgInputStatusWriter::Constants(g_shared, d.viewport, d.frame, false, result == sl::Result::eOk);
    if ((g_observerMask & (1u << ReflexProbeProtocol::FgInputConstants)) &&
        g_observer->constants)
        g_observer->constants(values, d.viewport, d.frame, result);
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
    uint32_t uncertain = 0;
    UiAlphaProjection alpha;
    InspectFgTags(d, tags, count, g_statusEnabled ? &uncertain : nullptr, alpha);
    const auto result = real(viewport, tags, count, cmd);
    PublishTagDiagnostics(d, alpha, uncertain, false, false, result);
    if ((g_observerMask & (1u << ReflexProbeProtocol::FgInputTag)) && g_observer->tag)
        g_observer->tag(viewport, tags, count, d, result);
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
    uint32_t uncertain = 0;
    UiAlphaProjection alpha;
    InspectFgTags(d, tags, count, g_statusEnabled ? &uncertain : nullptr, alpha);
    const auto result = real(frame, viewport, tags, count, cmd);
    PublishTagDiagnostics(d, alpha, uncertain, true, false, result);
    if ((g_observerMask & (1u << ReflexProbeProtocol::FgInputTagForFrame)) &&
        g_observer->tagForFrame)
        g_observer->tagForFrame(real, frame, viewport, tags, count, d, result);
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
    const uint32_t requested = frameIndex ? *frameIndex : 0u;
    if (IsFgInputTraceEnabled()) {
        d.explicitFrameIndex = frameIndex ? 1u : 0u;
        d.requestedFrame = requested;
    }
    const auto result = real(token, frameIndex);
    if (result == sl::Result::eOk && token)
        d.frame = static_cast<uint32_t>(*token);
    if (g_statusEnabled)
        FgInputStatusWriter::Token(g_shared, false, result == sl::Result::eOk,
            result == sl::Result::eOk && token);
    PublishFgInput(d, result);
    if ((g_observerMask & (1u << ReflexProbeProtocol::FgInputFrameToken)) &&
        g_observer->frameToken)
        g_observer->frameToken(frameIndex != nullptr, requested,
            result == sl::Result::eOk ? token : nullptr, result);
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
        if (g_statusEnabled && !loaded && result == sl::Result::eOk)
            FgInputStatusWriter::Reset(g_shared);
        if (!loaded && result == sl::Result::eOk &&
            (g_observerMask & (1u << ReflexProbeProtocol::FgInputFeatureLoaded)) &&
            g_observer->featureUnloaded)
            g_observer->featureUnloaded();
        auto d = NewFgInput(ReflexProbeProtocol::FgInputFeatureLoaded);
        d.loaded = loaded ? 1u : 0u;
        PublishFgInput(d, result);
    }
    return result;
}

sl::Result CallOriginalTag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                           uint32_t count, sl::CommandBuffer* cmd)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTag);
    auto* real = g_realInputTag.load();
    if (!scope.entered || !real) return sl::Result::eErrorInvalidState;
    if (!g_statusEnabled) return real(viewport, tags, count, cmd);
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTag);
    d.viewport = static_cast<uint32_t>(viewport);
    uint32_t uncertain = 0;
    UiAlphaProjection alpha;
    InspectFgTags(d, tags, count, &uncertain, alpha, false);
    const auto result = real(viewport, tags, count, cmd);
    PublishTagDiagnostics(d, alpha, uncertain, false, true, result);
    return result;
}

sl::Result CallOriginalConstants(const sl::Constants& values, const sl::FrameToken& frame,
                                 const sl::ViewportHandle& viewport)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputConstants);
    auto* real = g_realInputConstants.load();
    if (!scope.entered || !real) return sl::Result::eErrorInvalidState;
    const auto result = real(values, frame, viewport);
    if (g_statusEnabled)
        FgInputStatusWriter::Constants(g_shared, static_cast<uint32_t>(viewport),
            static_cast<uint32_t>(frame), true, result == sl::Result::eOk);
    return result;
}

sl::Result CallOriginalFrameToken(sl::FrameToken*& token, const uint32_t* frameIndex)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputFrameToken);
    auto* real = g_realInputFrameToken.load();
    if (!scope.entered || !real) return sl::Result::eErrorInvalidState;
    const auto result = real(token, frameIndex);
    if (g_statusEnabled)
        FgInputStatusWriter::Token(g_shared, true, result == sl::Result::eOk,
            result == sl::Result::eOk && token);
    return result;
}

void ObserveSyntheticFrameTags(uint32_t viewport, uint32_t frame,
    const sl::ResourceTag* tags, uint32_t count, sl::Result result)
{
    if (!g_statusEnabled) return;
    // Inspect the exact synthetic submission, never the global Active label.
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTagForFrame);
    d.viewport = viewport;
    d.frame = frame;
    uint32_t uncertain = 0;
    UiAlphaProjection alpha;
    InspectFgTags(d, tags, count, &uncertain, alpha, false);
    PublishTagDiagnostics(d, alpha, uncertain, true, true, result);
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
