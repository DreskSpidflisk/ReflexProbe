#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
// Synthetic FG: optional D3D12 frame-input continuity.
//
// Depends on the ordinary probes only through FgInputHooks::InputObserver.
// No ordinary source file references this module: it registers itself here,
// during DLL static initialization. Building with ReflexProbeSyntheticFg=false
// leaves these files out and the ordinary DLL is unchanged.
//
// Runtime: inactive unless the controller selected Synthetic FG for this
// session (which requires Reflex and DLSS FG probing). Inactive means no
// extra interception, allocation, GPU work or status publication.
#include "../FgInputHooks.h"
#include "FrameTagContinuity.h"
#include "LegacyTagContinuity.h"

namespace SyntheticFg {
namespace {
using namespace ReflexProbeProtocol;

SharedState* g_shared = nullptr;

// Transitions only: FrameTagContinuity suppresses repeated states. Topology
// selection is recorded separately and never replaces the operational state.
void PublishStatus(uint32_t status, uint32_t, uint32_t, uint32_t hr,
                   uint32_t width, uint32_t height)
{
    if (!g_shared)
        return;
    if (status == ContinuitySequential || status == ContinuityBatched ||
        status == ContinuityLegacyTags || status == ContinuityLegacyTokens) {
        InterlockedExchange(&g_shared->continuityPath, static_cast<LONG>(status));
        return;
    }
    InterlockedExchange(&g_shared->continuityHr, static_cast<LONG>(hr));
    InterlockedExchange(&g_shared->continuityWidth, static_cast<LONG>(width));
    InterlockedExchange(&g_shared->continuityHeight, static_cast<LONG>(height));
    // Preparation is progress, not evidence that intervention is active.
    if (status == ContinuityPrepared)
        InterlockedCompareExchange(&g_shared->continuityStatus,
            static_cast<LONG>(status), ContinuityWaiting);
    else
        InterlockedExchange(&g_shared->continuityStatus, static_cast<LONG>(status));
}

void PublishSuccess()
{
    if (g_shared)
        InterlockedIncrement64(&g_shared->continuitySuccessCount);
}

uint32_t Initialize(SharedState* shared)
{
    g_shared = shared;
    const bool enabled = shared && shared->probeDlssFgEnabled && shared->syntheticFgInputs;
    FrameTagContinuity::SetStatusSink(&PublishStatus);
    FrameTagContinuity::SetSuccessSink(&PublishSuccess);
    FrameTagContinuity::Initialize(enabled);
    LegacyTagContinuity::Initialize(enabled, &PublishStatus, &PublishSuccess);
    if (!enabled)
        return 0;
    InterlockedExchange(&shared->continuityStatus, ContinuityWaiting);
    // Frame-based tags (the .92 selection) plus the legacy slSetTag path:
    // a game uses one or the other, and each module ignores the other's.
    return (1u << FgInputConstants) | (1u << FgInputTagForFrame) |
        (1u << FgInputFeatureLoaded) | (1u << FgInputTag) | (1u << FgInputFrameToken);
}

void SetOptions(const FgEventData& data, sl::Result result)
{
    FrameTagContinuity::ObserveOptions(data, result);
    LegacyTagContinuity::ObserveOptions(data, result);
}

void Constants(const sl::Constants& values, uint32_t viewport, uint32_t frame,
               sl::Result result)
{
    FrameTagContinuity::ObserveConstants(values, viewport, frame, result);
    LegacyTagContinuity::ObserveConstants(values, viewport, frame, result);
}

void Tag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags, uint32_t count,
         const FgInputData&, sl::Result result)
{
    LegacyTagContinuity::ObserveTag(static_cast<uint32_t>(viewport), tags, count, result);
}

void NewFrameToken(bool explicitIndex, uint32_t requested, const sl::FrameToken* token,
                sl::Result result)
{
    LegacyTagContinuity::ObserveToken(explicitIndex, requested, token, result);
}

void GetState(uint32_t viewport, sl::Result result)
{
    LegacyTagContinuity::ObserveState(viewport, result);
}

void TagForFrame(FgInputHooks::TagForFrameFn* real, const sl::FrameToken& frame,
                 const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                 uint32_t count, const FgInputData& inspected, sl::Result result)
{
    FrameTagContinuity::Note note;
    const bool complete = FrameTagContinuity::ObserveTag(tags, count, inspected, result, note);
    FrameTagContinuity::ReportObservation(inspected.viewport, inspected.frame, note, result);
    if (!complete)
        return;
    FrameTagContinuity::Note synthetic;
    sl::Result syntheticResult = sl::Result::eErrorInvalidState;
    if (FrameTagContinuity::Submit(real, frame, viewport, synthetic, syntheticResult))
        FrameTagContinuity::ReportObservation(inspected.viewport, inspected.frame,
            synthetic, syntheticResult);
}

void FeatureUnloaded()
{
    FrameTagContinuity::OnUnload();
    LegacyTagContinuity::OnUnload();
}

const FgInputHooks::InputObserver kObserver = {
    &Initialize, &SetOptions, &Constants, &TagForFrame, &FeatureUnloaded,
    &Tag, &NewFrameToken, &GetState
};
// Dynamic initialization registers the observer before DllMain runs.
const bool g_registered = FgInputHooks::RegisterInputObserver(&kObserver);
} // namespace
} // namespace SyntheticFg
