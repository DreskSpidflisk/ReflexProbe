#include "ControllerInternal.h"
#include "DiagnosticPane.h"
#include "../Common/ControlDescriptions.h"

#include <windowsx.h>
#include <wchar.h>
#include <stdio.h>
#include <string.h>

namespace ReflexProbeController {

void ResetLiveStateTracking()
{
    g_app.haveStateEvent = false;
    g_app.stateEvent = {};
    g_app.stateRepeatCount = 0;
    g_app.stateSleepCount = 0;
    g_app.stateSuppressedSleepCount = 0;
    for (size_t i = 0; i < kFgTrackedStreams; ++i)
        g_app.fgRuns[i] = {};
    g_app.fgTrackingOverflowWarned = false;
    for (size_t i = 0; i < kPresentationTrackedStreams; ++i)
        g_app.presentationRuns[i] = {};
    g_app.presentationTrackingOverflowWarned = false;
    for (auto& run : g_app.fgInputRuns)
        run = {};
    g_app.fgInputOverflowWarned = false;
}

bool EnsureRawDebugBuffer()
{
    if (g_app.rawDebugEvents)
        return true;

    const SIZE_T bytes = static_cast<SIZE_T>(kRawDebugCapacity * sizeof(CapturedReflexEvent));
    g_app.rawDebugEvents = static_cast<CapturedReflexEvent*>(
        HeapAlloc(GetProcessHeap(), 0, bytes));
    return g_app.rawDebugEvents != nullptr;
}

void ResetRawDebugCapture()
{
    g_app.rawDebugCount = 0;
    g_app.rawDebugWriteIndex = 0;
    g_app.rawDebugTotalCaptured = 0;
    g_app.rawDebugWrapped = false;
    g_app.rawRingWrapNoticePending = false;
    g_app.rawUiBatchWarningShown = false;
}

void FreeRawDebugBuffer()
{
    if (g_app.rawDebugEvents)
        HeapFree(GetProcessHeap(), 0, g_app.rawDebugEvents);
    g_app.rawDebugEvents = nullptr;
    ResetRawDebugCapture();
}

void ClearCaptureHistory()
{
    // Clear is deliberately idle-only. Never reset controller bookkeeping while
    // an injected target can still be publishing into the shared transport ring.
    if (g_app.process || g_app.watchArmed)
        return;

    FreeRawDebugBuffer();
    ResetLiveStateTracking();
    ResetCurrentEffectiveState();
    g_app.statusLimitWarningShown = false;
    UpdateWrappedInventoryLabel();
    UpdateDiagnosticLogCaption();

    if (g_app.status) {
        SetWindowTextW(g_app.status, L"");
        SetStatusFollow(true);
        // Restore only the startup banner, applying fresh timestamps to each line.
        // No captured events, session history or Clear marker are replayed.
        ReplayStartupDiagnostics();
    }
}

bool CaptureRawDebugEvent(const CapturedReflexEvent& event)
{
    if (!EnsureRawDebugBuffer())
        return false;

    g_app.rawDebugEvents[g_app.rawDebugWriteIndex] = event;
    g_app.rawDebugWriteIndex = (g_app.rawDebugWriteIndex + 1) % kRawDebugCapacity;
    ++g_app.rawDebugTotalCaptured;

    if (g_app.rawDebugCount < kRawDebugCapacity) {
        ++g_app.rawDebugCount;
    } else if (!g_app.rawDebugWrapped) {
        g_app.rawDebugWrapped = true;
        g_app.rawRingWrapNoticePending = true;
    }

    return true;
}

const wchar_t* BackendName(LONG backend)
{
    switch (backend) {
    case ReflexProbeProtocol::ReflexBackendModernSetOptions:
        return L"Streamline 2.x+ slReflexSetOptions";
    case ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants:
        return L"Streamline 1.x slSetFeatureConstants";
    case ReflexProbeProtocol::ReflexBackendLegacyPluginConstants:
        return L"Streamline 1.x sl.reflex plugin gateway";
    case ReflexProbeProtocol::ReflexBackendNativeNvapiD3D:
        return L"Native NVAPI D3D Reflex";
    default:
        return L"unknown";
    }
}

const wchar_t* BackendCallName(LONG backend)
{
    switch (backend) {
    case ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants:
        return L"slSetFeatureConstants";
    case ReflexProbeProtocol::ReflexBackendLegacyPluginConstants:
        return L"sl.reflex!slSetConstants";
    case ReflexProbeProtocol::ReflexBackendNativeNvapiD3D:
        return L"NvAPI_D3D_SetSleepMode";
    default:
        return L"slReflexSetOptions";
    }
}

// Distinguishes a call the probe made for Force Apply from a game call.
const wchar_t* ReflexCallName(const CapturedReflexEvent& event)
{
    if (event.kind == ReflexProbeProtocol::ReflexEventForceApply)
        return event.backend == ReflexProbeProtocol::ReflexBackendNativeNvapiD3D
            ? L"Force Apply NvAPI_D3D_SetSleepMode" : L"Force Apply slReflexSetOptions";
    return BackendCallName(event.backend);
}

const wchar_t* BackendSleepCallName(LONG backend)
{
    return backend == ReflexProbeProtocol::ReflexBackendNativeNvapiD3D
        ? L"NvAPI_D3D_Sleep"
        : L"slReflexSleep";
}

CaptureMode CurrentCaptureMode()
{
    return g_app.captureMode;
}

const wchar_t* ReflexModeName(LONG mode)
{
    switch (mode) {
    case 0:
        return L"Off";
    case 1:
        return L"On";
    case 2:
        return L"On + Boost";
    default:
        return L"Unknown";
    }
}

// Avoid needless Win32 STATIC text changes even when different internal
// values round to identical display text. The window title is fixed.
void SetWindowTextIfChanged(HWND window, const wchar_t* desired)
{
    if (!window || !desired)
        return;

    const size_t desiredLength = wcslen(desired);
    if (desiredLength < 384 &&
        GetWindowTextLengthW(window) == static_cast<int>(desiredLength)) {
        wchar_t current[384]{};
        GetWindowTextW(window, current, static_cast<int>(_countof(current)));
        if (wcscmp(current, desired) == 0)
            return;
    }
    SetWindowTextW(window, desired);
}

void UpdateWrappedInventoryLabel()
{
    using namespace ReflexProbeProtocol;
    unsigned count = 0;
    for (uint32_t n = 0; n < WrappedFunctionCount; ++n)
        if (g_app.wrappedFunctionBits & WrappedFunctionBit(static_cast<WrappedFunction>(n)))
            ++count;
    wchar_t label[160]{};
    swprintf_s(label, L"%u Function%s Wrapped \x25BE",
        count, count == 1 ? L"" : L"s");
    SetWindowTextIfChanged(g_app.wrappedInventory, label);
}

namespace {
const wchar_t* ContinuityTransitionText(LONG status)
{
    using namespace ReflexProbeProtocol;
    switch (status) {
    case ContinuitySequential: return L"Sequential Submission Pattern Selected";
    case ContinuityBatched: return L"Batched Submission Pattern Selected";
    case ContinuityLegacyTags: return L"Legacy Tag Pattern Selected (tags only)";
    case ContinuityLegacyTokens: return L"Legacy Tag Pattern Selected (token, constants and tags)";
    case ContinuityPrepared: return L"Private Texture Prepared";
    case ContinuityActive: return L"Intervention Active";
    case ContinuityWaiting: return L"Waiting for Native Baseline";
    case ContinuityNative: return L"Native Baseline Validated";
    case ContinuityRejected: return L"Resource Preparation / Compatibility Rejected";
    case ContinuitySuspended: return L"Intervention Suspended";
    case ContinuityFaulted: return L"Intervention Faulted";
    case ContinuityUnloaded: return L"Feature Unloaded; Intervention Disabled";
    default: return L"Unknown";
    }
}

// Operational transitions only, from the existing 50 ms poll. The DLL
// publishes a state change at most once per transition, never per frame.
void LogSyntheticTransitions()
{
    using namespace ReflexProbeProtocol;
    if (!g_app.shared || !g_app.shared->syntheticFgInputs || !g_app.loggedInjectedBuild)
        return;
    const LONG path = InterlockedCompareExchange(&g_app.shared->continuityPath, 0, 0);
    if (path && path != g_app.loggedContinuityPath) {
        g_app.loggedContinuityPath = path;
        wchar_t line[160]{};
        swprintf_s(line, L"Synthetic FG Inputs: %s", ContinuityTransitionText(path));
        AppendDisplayLineAtQpc(line, 0);
    }
    const LONG status = InterlockedCompareExchange(&g_app.shared->continuityStatus, 0, 0);
    if (status == g_app.loggedContinuityStatus)
        return;
    g_app.loggedContinuityStatus = status;
    if (status == ContinuityUnavailable) {
        AppendStatusLine(L"Synthetic FG Inputs: not built into the injected DLL; no intervention.");
        return;
    }
    wchar_t line[256]{};
    swprintf_s(line, L"Synthetic FG Inputs: %s", ContinuityTransitionText(status));
    const LONG hr = InterlockedCompareExchange(&g_app.shared->continuityHr, 0, 0);
    const LONG width = InterlockedCompareExchange(&g_app.shared->continuityWidth, 0, 0);
    const LONG height = InterlockedCompareExchange(&g_app.shared->continuityHeight, 0, 0);
    if (hr || width || height) {
        const size_t used = wcslen(line);
        swprintf_s(line + used, _countof(line) - used, L" code=0x%08X size=%ldx%ld",
            static_cast<uint32_t>(hr), width, height);
    }
    AppendDisplayLineAtQpc(line, 0);
}
} // namespace

void UpdateSyntheticStatusLabel()
{
    using namespace ReflexProbeProtocol;
    const bool enabled = g_app.reflexProbing && g_app.fgProbing &&
        g_app.fgSyntheticInputs &&
        Button_GetCheck(g_app.reflexProbing) == BST_CHECKED &&
        Button_GetCheck(g_app.fgProbing) == BST_CHECKED &&
        Button_GetCheck(g_app.fgSyntheticInputs) == BST_CHECKED;
    LONG status = enabled ? ContinuityWaiting : -1;
    if (enabled && g_app.shared) {
        status = InterlockedCompareExchange(&g_app.shared->continuityStatus, 0, 0);
        // Until the DLL has initialized, the controller's initial value
        // means pending rather than absent.
        if (status == ContinuityUnavailable && !g_app.loggedInjectedBuild)
            status = ContinuityWaiting;
        if (status == ContinuityActive) {
            // No new timer: use the existing 50 ms shared-state poll.
            // Avoid indefinitely claiming activity after submissions stop.
            const LONG64 count = InterlockedCompareExchange64(
                &g_app.shared->continuitySuccessCount, 0, 0);
            const ULONGLONG now = GetTickCount64();
            if (count != g_app.observedContinuitySuccessCount) {
                g_app.observedContinuitySuccessCount = count;
                g_app.observedContinuitySuccessTick = now;
            }
            if (!count || now - g_app.observedContinuitySuccessTick > 500)
                status = ContinuitySuspended;
        }
    }
    if (g_app.displayedContinuityStatus == status) return;
    g_app.displayedContinuityStatus = status;
    const wchar_t* label = L"Synthetic FG Inputs: Waiting";
    switch (status) {
    case -1: label = L"Synthetic FG Inputs: Disabled"; break;
    case ContinuityPrepared: label = L"Synthetic FG Inputs: Learning"; break;
    case ContinuityNative: label = L"Synthetic FG Inputs: Ready"; break;
    case ContinuityActive: label = L"Synthetic FG Inputs: Active"; break;
    case ContinuityRejected: label = L"Synthetic FG Inputs: Incompatible"; break;
    case ContinuitySuspended: label = L"Synthetic FG Inputs: Suspended"; break;
    case ContinuityFaulted: label = L"Synthetic FG Inputs: Faulted"; break;
    case ContinuityUnloaded: label = L"Synthetic FG Inputs: Unloaded"; break;
    case ContinuityUnavailable: label = L"Synthetic FG Inputs: Not in DLL"; break;
    }
    SetWindowTextIfChanged(g_app.syntheticState, label);
}

void ResetCurrentEffectiveState()
{
    g_app.displayedContinuityStatus = -2;
    g_app.observedContinuitySuccessCount = 0;
    g_app.observedContinuitySuccessTick = 0;
    g_app.loggedContinuityStatus = -1;
    g_app.loggedContinuityPath = 0;
    UpdateSyntheticStatusLabel();
    g_app.haveEffectiveState = false;
    g_app.currentEffectiveMode = 0;
    g_app.currentEffectiveUs = 0;
    g_app.haveFgLabelState = false;
    g_app.fgLabelMode = 0;
    g_app.fgLabelGeneratedFrames = 0;
    g_app.fgLabelMenuDetection = false;
    g_app.havePresentLabelState = false;
    g_app.presentLabelSyncInterval = 0;
    g_app.presentLabelAllowTearing = false;

    const bool reflexEnabled = g_app.reflexProbing &&
        Button_GetCheck(g_app.reflexProbing) == BST_CHECKED;
    const bool fgEnabled = g_app.fgProbing &&
        Button_GetCheck(g_app.fgProbing) == BST_CHECKED;
    const bool presentEnabled = g_app.presentationProbing &&
        Button_GetCheck(g_app.presentationProbing) == BST_CHECKED;

    SetWindowTextIfChanged(g_app.currentState,
        reflexEnabled ? L"Reflex: Unknown | Limit: Unknown"
            : ReflexProbeUi::ReflexProbingDisabled.wide);
    SetWindowTextIfChanged(g_app.fgState,
        fgEnabled ? L"DLSS FG: Waiting for SetOptions"
            : ReflexProbeUi::FgProbingDisabled.wide);
    SetWindowTextIfChanged(g_app.presentState,
        presentEnabled ? L"Present: Waiting for Present/Present1"
            : ReflexProbeUi::PresentationProbingDisabled.wide);
}

void SetForceApplyEnabled(HWND button, bool enabled)
{
    if (!button || (IsWindowEnabled(button) != FALSE) == enabled)
        return;
    // Do not leave keyboard focus on a disabled control.
    if (!enabled && GetFocus() == button)
        SetFocus(g_app.window);
    EnableWindow(button, enabled);
}

void SetForceApplyReflexEnabled(bool enabled)
{
    SetForceApplyEnabled(g_app.forceApplyReflex, enabled);
}

void ResetForceApplyReflex()
{
    if (g_app.forceApplyThread)
        CloseHandle(g_app.forceApplyThread);
    g_app.forceApplyThread = nullptr;
    g_app.haveReflexRequest = false;
    g_app.reflexRequestSequence = 0;
    g_app.reflexRequestBackend = ReflexProbeProtocol::ReflexBackendUnknown;
    g_app.reflexActivation = 0;
    g_app.reflexPendingSince = 0;
    g_app.loggedNvapiReplayAvailable = false;
    g_app.loggedNvapiReplayUnavailable = false;
    SetForceApplyReflexEnabled(false);
}

// Would repeating the game's last request now forward something different
// from what was last accepted? Same policy order as the injected setter hook.
bool ReflexChangePending()
{
    auto* shared = g_app.shared;
    if (!shared || !g_app.haveReflexRequest || !g_app.reflexRequestSequence ||
        !shared->forceApplyReflexEntry)
        return false;

    LONG mode = g_app.reflexRequestedMode;
    if (g_app.reflexRequestBackend == ReflexProbeProtocol::ReflexBackendModernSetOptions &&
        mode == 0 && g_app.reflexActivation &&
        (static_cast<uint32_t>(shared->fgPolicyBits) & ReflexProbeProtocol::FgKeepReflexOn))
        mode = g_app.reflexActivation;
    if (mode == 1 && shared->forceBoostWhenOn)
        mode = 2;
    const uint32_t frameLimitUs = shared->overrideEnabled
        ? static_cast<uint32_t>(shared->overrideUs) : g_app.reflexRequestedUs;
    return mode != g_app.currentEffectiveMode || frameLimitUs != g_app.currentEffectiveUs;
}

ForceApplyStartResult StartForceApplyReflex()
{
    using R = ForceApplyStartResult;
    if (!g_app.process || !g_app.shared || !g_app.haveReflexRequest ||
        !g_app.reflexRequestSequence || !g_app.shared->forceApplyReflexEntry)
        return R::Unavailable;
    if (g_app.forceApplyThread) return R::Locked;
    if (!ReflexChangePending()) return R::Unchanged;
    // Both the local and remote action honor the same settling delay.
    if (!g_app.forceApplyReflex || !IsWindowEnabled(g_app.forceApplyReflex))
        return R::Locked;

    SetForceApplyReflexEnabled(false);
    g_app.reflexPendingSince = 0;
    const uint64_t argument = (static_cast<uint64_t>(g_app.reflexRequestBackend) << 32) |
        g_app.reflexRequestSequence;
    g_app.forceApplyThread = CreateRemoteThread(g_app.process, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(g_app.shared->forceApplyReflexEntry),
        reinterpret_cast<LPVOID>(static_cast<uintptr_t>(argument)), 0, nullptr);
    if (!g_app.forceApplyThread) {
        wchar_t line[128]{};
        swprintf_s(line, L"Force Apply: CreateRemoteThread failed (%lu).", GetLastError());
        AppendStatusLine(line);
        return R::Failed;
    }
    return R::Started;
}

// Call before draining events: once the thread has exited, its event is
// already published and the same poll sees the result.
void FinishForceApplyReflex()
{
    if (!g_app.forceApplyThread || WaitForSingleObject(g_app.forceApplyThread, 0) != WAIT_OBJECT_0)
        return;

    DWORD result = 0;
    const BOOL haveResult = GetExitCodeThread(g_app.forceApplyThread, &result);
    const DWORD error = haveResult ? ERROR_SUCCESS : GetLastError();
    CloseHandle(g_app.forceApplyThread);
    g_app.forceApplyThread = nullptr;
    if (!haveResult) {
        wchar_t line[128]{};
        swprintf_s(line, L"Force Apply: GetExitCodeThread failed (%lu).", error);
        AppendStatusLine(line);
    } else if (result == ReflexProbeProtocol::ForceApplyNoRequest)
        AppendStatusLine(L"Force Apply: no accepted replayable game request; nothing was sent.");
    else if (result == ReflexProbeProtocol::ForceApplyModuleUnloaded)
        AppendStatusLine(L"Force Apply: the Reflex module is no longer loaded; nothing was sent.");
    else if (result == ReflexProbeProtocol::ForceApplyRequestChanged)
        AppendStatusLine(L"Force Apply: game request changed or was not coherently published; nothing was sent.");
    else if (result != ReflexProbeProtocol::ForceApplySubmitted) {
        wchar_t line[128]{};
        swprintf_s(line, L"Force Apply: unexpected thread exit code 0x%08lX.", result);
        AppendStatusLine(line);
    }
}

void UpdateForceApplyReflex()
{
    // Games that call the setter every frame pick a change up by themselves.
    // The delay keeps the button from flashing for them.
    constexpr ULONGLONG kPendingDelayMs = 250;
    if (g_app.forceApplyThread || !ReflexChangePending()) {
        g_app.reflexPendingSince = 0;
        SetForceApplyReflexEnabled(false);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (!g_app.reflexPendingSince)
        g_app.reflexPendingSince = now;
    SetForceApplyReflexEnabled(now - g_app.reflexPendingSince >= kPendingDelayMs);
}

// FG has the same one-shot thread lifecycle as Reflex, but uses the
// already drained FG options events rather than a second injected snapshot.
void ResetForceApplyFg()
{
    if (g_app.forceApplyFgThread)
        CloseHandle(g_app.forceApplyFgThread);
    g_app.forceApplyFgThread = nullptr;
    g_app.haveFgReplayRequest = false;
    g_app.fgReplayRequest = {};
    g_app.fgReplayHistory = {};
    g_app.fgReplayHistoryComplete = true;
    g_app.fgReplayLatestSerial = 0;
    g_app.fgQuietSerial = 0;
    g_app.fgQuietSince = 0;
    g_app.fgPendingSince = 0;
    SetForceApplyEnabled(g_app.forceApplyFg, false);
}

void InvalidateFgReplayHistory()
{
    // A lost event may have changed a viewport's verified Off history.
    // Active-mode replay can recover from a new accepted event; do not guess
    // the missing history for a later Off override during this acquisition.
    g_app.haveFgReplayRequest = false;
    g_app.fgReplayHistoryComplete = false;
    g_app.fgPendingSince = 0;
}

void RememberFgReplayRequest(const CapturedReflexEvent& event)
{
    using namespace ReflexProbeProtocol;
    if (event.kind == FgEventForceApply) {
        // A manual success changes the forwarded state, not the original
        // game request or its successful-activation history.
        if (event.result == 0 && g_app.haveFgReplayRequest &&
            g_app.fgReplayRequest.viewport == event.fg.viewport) {
            auto& request = g_app.fgReplayRequest;
            request.forwardedMode = event.fg.forwardedMode;
            request.forwardedGeneratedFrames = event.fg.forwardedGeneratedFrames;
            request.forwardedFlags = event.fg.forwardedFlags;
        }
        return;
    }
    if (event.kind != FgEventSetOptions)
        return;
    if (event.sequence <= g_app.fgReplayLatestSerial) {
        // Concurrent publication can invert the game ordinals.
        InvalidateFgReplayHistory();
        return;
    }
    if (event.sequence != g_app.fgReplayLatestSerial + 1)
        InvalidateFgReplayHistory();
    g_app.fgReplayLatestSerial = event.sequence;
    if (event.result != 0)
        return; // keep last accepted original request, not a rejected one

    const FgEventData& fg = event.fg;
    if (g_app.fgReplayHistoryComplete && FgActiveMode(fg.forwardedMode) &&
        (FgActiveMode(fg.mode) || (fg.mode == kFgModeOff && fg.forwardedMode == kFgModeOn)))
        g_app.fgReplayHistory.Remember(fg.viewport, fg.mode, fg.generatedFrames);

    // An accepted incompatible ABI supersedes the previous replay candidate.
    g_app.haveFgReplayRequest = fg.replayable != 0;
    if (g_app.haveFgReplayRequest)
        g_app.fgReplayRequest = fg;
}

bool FgChangePending(uint32_t& policy, ReflexProbeProtocol::FgVerifiedValue& history)
{
    using namespace ReflexProbeProtocol;
    auto* shared = g_app.shared;
    if (!shared || !shared->probeDlssFgEnabled || !shared->forceApplyFgEntry ||
        !g_app.haveFgReplayRequest || !g_app.fgReplayLatestSerial ||
        ReadAcquire(&shared->fgSetCallSerial) != g_app.fgReplayLatestSerial)
        return false;

    const auto& fg = g_app.fgReplayRequest;
    policy = static_cast<uint32_t>(ReadAcquire(&shared->fgPolicyBits));
    if (fg.mode == kFgModeOff && (policy & FgOverrideOff)) {
        if (!g_app.fgReplayHistoryComplete)
            return false;
        history = g_app.fgReplayHistory.Find(fg.viewport);
    }
    const FgPolicyValues requested{fg.mode, fg.generatedFrames, fg.flags};
    const FgPolicyValues forwarded{fg.forwardedMode, fg.forwardedGeneratedFrames,
        fg.forwardedFlags};
    const auto compatibility = static_cast<FgMultiplierCompatibility>(
        ReadAcquire(&shared->fgMultiplierCompatibility));
    return !FgSameValues(ApplyFgPolicy(fg.optionsVersion, requested, policy, history,
        compatibility), forwarded);
}

constexpr ULONGLONG kFgPendingDelayMs = 250;

ForceApplyStartResult StartForceApplyFg()
{
    using namespace ReflexProbeProtocol;
    using R = ForceApplyStartResult;
    auto* shared = g_app.shared;
    if (!g_app.process || !shared || !shared->forceApplyFgEntry || !g_app.haveFgReplayRequest)
        return R::Unavailable;
    if (g_app.forceApplyFgThread)
        return R::Locked;
    uint32_t policy = 0;
    FgVerifiedValue history{};
    if (!FgChangePending(policy, history))
        return R::Unchanged;
    const ULONGLONG now = GetTickCount64();
    if (!g_app.forceApplyFg || !IsWindowEnabled(g_app.forceApplyFg) ||
        !g_app.fgPendingSince || !g_app.fgQuietSince ||
        g_app.fgQuietSerial != g_app.fgReplayLatestSerial ||
        now - g_app.fgQuietSince < kFgPendingDelayMs ||
        now - g_app.fgPendingSince < kFgPendingDelayMs)
        return R::Locked;

    SetForceApplyEnabled(g_app.forceApplyFg, false);
    g_app.fgPendingSince = 0;
    const LONG serial = g_app.fgReplayLatestSerial;
    shared->fgReplayCommand = {g_app.fgReplayRequest, history, policy};
    InterlockedExchange(&shared->fgReplayGameSerial, serial);
    g_app.forceApplyFgThread = CreateRemoteThread(g_app.process, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(shared->forceApplyFgEntry),
        reinterpret_cast<LPVOID>(static_cast<uintptr_t>(serial)), 0, nullptr);
    if (!g_app.forceApplyFgThread) {
        wchar_t line[128]{};
        swprintf_s(line, L"FG Force Apply: CreateRemoteThread failed (%lu).", GetLastError());
        AppendStatusLine(line);
        return R::Failed;
    }
    return R::Started;
}

void FinishForceApplyFg()
{
    if (!g_app.forceApplyFgThread ||
        WaitForSingleObject(g_app.forceApplyFgThread, 0) != WAIT_OBJECT_0)
        return;
    DWORD result = 0;
    const BOOL haveResult = GetExitCodeThread(g_app.forceApplyFgThread, &result);
    const DWORD error = haveResult ? ERROR_SUCCESS : GetLastError();
    CloseHandle(g_app.forceApplyFgThread);
    g_app.forceApplyFgThread = nullptr;
    using namespace ReflexProbeProtocol;
    if (!haveResult) {
        wchar_t line[128]{};
        swprintf_s(line, L"FG Force Apply: GetExitCodeThread failed (%lu).", error);
        AppendStatusLine(line);
    } else if (result == ForceApplyNoRequest)
        AppendStatusLine(L"FG Force Apply: no replayable game request; nothing was sent.");
    else if (result == ForceApplyModuleUnloaded)
        AppendStatusLine(L"FG Force Apply: FG module no longer available; nothing was sent.");
    else if (result == ForceApplyRequestChanged)
        AppendStatusLine(L"FG Force Apply: game submitted new settings; nothing was sent.");
    else if (result == ForceApplyPolicyChanged)
        AppendStatusLine(L"FG Force Apply: override policy changed; nothing was sent.");
    else if (result != ForceApplySubmitted) {
        wchar_t line[128]{};
        swprintf_s(line, L"FG Force Apply: unexpected thread exit code 0x%08lX.", result);
        AppendStatusLine(line);
    }
}

void UpdateForceApplyFg()
{
    if (!g_app.shared || !g_app.shared->probeDlssFgEnabled)
        return;
    const LONG serial = ReadAcquire(&g_app.shared->fgSetCallSerial);
    const ULONGLONG now = GetTickCount64();
    if (serial != g_app.fgQuietSerial) {
        g_app.fgQuietSerial = serial;
        g_app.fgQuietSince = now;
    }
    uint32_t policy = 0;
    ReflexProbeProtocol::FgVerifiedValue history{};
    if (g_app.forceApplyFgThread || !FgChangePending(policy, history)) {
        g_app.fgPendingSince = 0;
        SetForceApplyEnabled(g_app.forceApplyFg, false);
        return;
    }
    if (!g_app.fgPendingSince)
        g_app.fgPendingSince = now;
    SetForceApplyEnabled(g_app.forceApplyFg, g_app.fgQuietSince &&
        now - g_app.fgQuietSince >= kFgPendingDelayMs &&
        now - g_app.fgPendingSince >= kFgPendingDelayMs);
}

// Report the first accepted candidate of each eligibility class. This is
// discovery information, not per-call capture; no new game-thread formatting.
void ReportNvapiReplayEligibility(const CapturedReflexEvent& event)
{
    using namespace ReflexProbeProtocol;
    if (event.backend != ReflexBackendNativeNvapiD3D || event.result != 0 ||
        (event.kind != ReflexEventSettings && event.kind != ReflexEventReplayUnavailable))
        return;
    const bool entryAvailable = g_app.shared && g_app.shared->forceApplyReflexEntry;
    if (event.kind == ReflexEventSettings && event.reflexReplayable) {
        if (g_app.loggedNvapiReplayAvailable)
            return;
        g_app.loggedNvapiReplayAvailable = true;
        AppendStatusLineAtQpc(entryAvailable
            ? L"Force Apply NVAPI: replayable game request observed; thread entry available."
            : L"Force Apply NVAPI: replayable game request observed; thread entry unavailable.",
            event.qpc);
        return;
    }
    if (g_app.loggedNvapiReplayUnavailable)
        return;
    g_app.loggedNvapiReplayUnavailable = true;
    const auto& d = event.nvapiReplay;
    wchar_t line[384]{};
    const wchar_t* entry = entryAvailable ? L"available" : L"unavailable";
    const wchar_t* device = d.presence & NvapiReplayHasDevice ? L"present" : L"null";
    if (!(d.presence & NvapiReplayHasParams)) {
        swprintf_s(line, L"Force Apply NVAPI: accepted null options; replay unavailable (device=%s, thread entry=%s).",
            device, entry);
    } else if (!(d.presence & NvapiReplayHasV1Layout)) {
        swprintf_s(line,
            L"Force Apply NVAPI: unsupported options layout (version=%u, size=%u, raw=0x%08X, expected version=1, size=44, device=%s, thread entry=%s); replay unavailable.",
            d.version >> 16, d.version & 0xffffu, d.version, device, entry);
    } else {
        swprintf_s(line,
            L"Force Apply NVAPI: rejected replay candidate (version=%u, size=%u, lowLatency=%u, boost=%u, markers=%u, minQueueTime=%u, reservedNonzeroMask=0x%08X, device=%s, thread entry=%s).",
            d.version >> 16, d.version & 0xffffu, d.flags & 0xffu,
            (d.flags >> 8) & 0xffu, (d.flags >> 16) & 0xffu, d.flags >> 24,
            d.reservedMask, device, entry);
    }
    AppendStatusLineAtQpc(line, event.qpc);
}

void RememberReflexRequest(const CapturedReflexEvent& event)
{
    if (event.kind != ReflexProbeProtocol::ReflexEventSettings)
        return;
    const bool modern = event.backend == ReflexProbeProtocol::ReflexBackendModernSetOptions;
    if (event.result != 0) {
        if (modern)
            g_app.reflexActivation = 0;
        return;
    }
    const bool native = event.backend == ReflexProbeProtocol::ReflexBackendNativeNvapiD3D;
    g_app.haveReflexRequest = (modern || native) && event.reflexReplayable != 0;
    g_app.reflexRequestBackend = g_app.haveReflexRequest ?
        event.backend : ReflexProbeProtocol::ReflexBackendUnknown;
    g_app.reflexRequestSequence = g_app.haveReflexRequest ?
        static_cast<uint32_t>(event.sequence) : 0u;
    g_app.reflexRequestedMode = event.requestedMode;
    g_app.reflexRequestedUs = event.requestedUs;
    if (modern && (event.requestedMode == 1 || event.requestedMode == 2))
        g_app.reflexActivation = event.requestedMode;
}

void UpdateCurrentEffectiveState(const CapturedReflexEvent& event)
{
    RememberReflexRequest(event);
    if (event.result != 0)
        return;

    if (g_app.haveEffectiveState &&
        g_app.currentEffectiveMode == event.effectiveMode &&
        g_app.currentEffectiveUs == event.effectiveUs) {
        return;
    }

    g_app.haveEffectiveState = true;
    g_app.currentEffectiveMode = event.effectiveMode;
    g_app.currentEffectiveUs = event.effectiveUs;

    const wchar_t* mode = ReflexModeName(event.effectiveMode);
    wchar_t label[320]{};

    if (event.effectiveUs) {
        const double fps = 1000000.0 / static_cast<double>(event.effectiveUs);
        swprintf_s(label,
            L"Reflex: %s | Limit: %.3f FPS",
            mode, fps);
     } else {
        swprintf_s(label,
            L"Reflex: %s | Limit: None (0 us)",
            mode);
     }

    SetWindowTextIfChanged(g_app.currentState, label);
}

void FormatValuePair(const wchar_t* field, const wchar_t* requested,
                     const wchar_t* forwarded, wchar_t* out, size_t outCount)
{
    if (wcscmp(requested, forwarded) == 0)
        swprintf_s(out, outCount, L"%s=%s", field, requested);
    else
        swprintf_s(out, outCount, L"%s=%s -> %s", field, requested, forwarded);
}

void FormatFrameLimitValue(uint32_t microseconds, wchar_t* out, size_t outCount)
{
    if (microseconds) {
        swprintf_s(out, outCount, L"%u us (%.3f FPS)", microseconds,
            1000000.0 / static_cast<double>(microseconds));
    } else {
        swprintf_s(out, outCount, L"0 us (no explicit frame limit)");
    }
}

void FormatReflexEvent(const CapturedReflexEvent& event, wchar_t* line, size_t lineCount)
{
    wchar_t mode[128]{};
    wchar_t requestedLimit[96]{};
    wchar_t forwardedLimit[96]{};
    wchar_t frameLimit[240]{};

    FormatValuePair(L"mode", ReflexModeName(event.requestedMode),
        ReflexModeName(event.effectiveMode), mode, _countof(mode));
    FormatFrameLimitValue(event.requestedUs, requestedLimit, _countof(requestedLimit));
    FormatFrameLimitValue(event.effectiveUs, forwardedLimit, _countof(forwardedLimit));
    FormatValuePair(L"frameLimit", requestedLimit, forwardedLimit,
        frameLimit, _countof(frameLimit));

    swprintf_s(line, lineCount, L"%s #%ld: %s, %s, result=%ld",
        ReflexCallName(event), event.sequence, mode, frameLimit, event.result);
}

void FormatReflexDisplayLine(const CapturedReflexEvent& event, bool newState,
                            wchar_t* line, size_t lineCount)
{
    wchar_t raw[384]{};
    FormatReflexEvent(event, raw, _countof(raw));
    if (newState)
        swprintf_s(line, lineCount, L"+ Reflex State: %s", raw);
    else
        wcscpy_s(line, lineCount, raw);
}

void FormatSleepDisplayLine(const CapturedReflexEvent& event,
                            wchar_t* line, size_t lineCount)
{
    swprintf_s(line, lineCount, L"%s #%ld: %sresult=%ld",
        BackendSleepCallName(event.backend), event.sequence,
        event.effectiveMode ? L"suppressed; synthetic " : L"", event.result);
}

void AppendReflexEvent(const CapturedReflexEvent& event, bool newState)
{
    wchar_t line[512]{};
    FormatReflexDisplayLine(event, newState, line, _countof(line));
    AppendDisplayLineAtQpc(line, event.qpc);
}


const wchar_t* FgModeName(uint32_t mode)
{
    switch (mode) {
    case 0: return L"Off";
    case 1: return L"On";
    case 2: return L"Auto";
    case 3: return L"Dynamic";
    default: return L"Unknown";
    }
}

const wchar_t* FgBooleanName(uint32_t value)
{
    if (value == 0)
        return L"No";
    if (value == 1)
        return L"Yes";
    return L"Unknown";
}

void FormatFgDisplayLine(const CapturedReflexEvent& event, bool newState,
                         wchar_t* line, size_t lineCount, bool detailed = true)
{
    const ReflexProbeProtocol::FgEventData& fg = event.fg;
    if (event.kind == ReflexProbeProtocol::SrEventSetOptions) {
        const wchar_t* names[] = {L"Off", L"Performance", L"Balanced", L"Quality",
            L"Ultra Performance", L"Ultra Quality", L"DLAA"};
        if (fg.optionsPresent) {
            wchar_t output[64]{};
            if (fg.colorWidth == UINT32_MAX || fg.colorHeight == UINT32_MAX ||
                !fg.colorWidth || !fg.colorHeight)
                wcscpy_s(output, L"unspecified");
            else
                swprintf_s(output, L"%ux%u", fg.colorWidth, fg.colorHeight);
            swprintf_s(line, lineCount, L"%sDLSS SR #%ld: viewport=%u, mode=%s (%u), output=%s, result=%ld",
                newState ? L"+ " : L"", event.sequence, fg.viewport,
                fg.mode < _countof(names) ? names[fg.mode] : L"Unknown",
                fg.mode, output, event.result);
        } else {
            swprintf_s(line, lineCount, L"%sDLSS SR #%ld: viewport=%u, unknown options ABI, result=%ld",
                newState ? L"+ " : L"", event.sequence, fg.viewport, event.result);
        }
        return;
    }
    const bool manual = event.kind == ReflexProbeProtocol::FgEventForceApply;
    const wchar_t* prefix = manual ? L"+ FG Force Apply: " :
        !newState ? L"" : (event.kind == ReflexProbeProtocol::FgEventSetOptions
            ? L"+ FG SetOptions: " : L"+ FG GetState: ");
    if (event.kind == ReflexProbeProtocol::FgEventSetOptions || manual) {
        wchar_t requestedMode[64]{};
        wchar_t forwardedMode[64]{};
        wchar_t mode[160]{};
        swprintf_s(requestedMode, L"%s (%u)", FgModeName(fg.mode), fg.mode);
        swprintf_s(forwardedMode, L"%s (%u)", FgModeName(fg.forwardedMode), fg.forwardedMode);
        FormatValuePair(L"mode", requestedMode, forwardedMode, mode, _countof(mode));

        wchar_t requestedFrames[48]{};
        wchar_t forwardedFrames[48]{};
        wchar_t frames[128]{};
        swprintf_s(requestedFrames, L"%u (%uX)", fg.generatedFrames, fg.generatedFrames + 1);
        swprintf_s(forwardedFrames, L"%u (%uX)",
            fg.forwardedGeneratedFrames, fg.forwardedGeneratedFrames + 1);
        FormatValuePair(L"framesToGenerate", requestedFrames, forwardedFrames,
            frames, _countof(frames));

        wchar_t menuDetection[96]{};
        FormatValuePair(L"fullscreenMenuDetection",
            (fg.flags & 0x10u) ? L"On" : L"Off",
            (fg.forwardedFlags & 0x10u) ? L"On" : L"Off",
            menuDetection, _countof(menuDetection));

        wchar_t retention[96]{};
        FormatValuePair(L"retainResourcesWhenOff",
            (fg.flags & 0x08u) ? L"On" : L"Off",
            (fg.forwardedFlags & 0x08u) ? L"On" : L"Off",
            retention, _countof(retention));

        if (!detailed) {
            swprintf_s(line, lineCount,
                L"%sslDLSSGSetOptions #%ld: %s, %s, %s, %s, dynamicResolution=%s, dynamicRes=%ux%u, inputSize=%ux%u, backbufferSize=%ux%u, result=%ld",
                prefix, event.sequence, mode, frames, menuDetection, retention,
                (fg.flags & 0x02u) ? L"On" : L"Off",
                fg.dynamicWidth, fg.dynamicHeight, fg.motionDepthWidth, fg.motionDepthHeight,
                fg.colorWidth, fg.colorHeight, event.result);
            return;
        }

        wchar_t requestedFlags[24]{};
        wchar_t forwardedFlags[24]{};
        wchar_t flags[96]{};
        swprintf_s(requestedFlags, L"0x%08X", fg.flags);
        swprintf_s(forwardedFlags, L"0x%08X", fg.forwardedFlags);
        FormatValuePair(L"flags", requestedFlags, forwardedFlags, flags, _countof(flags));

        float targetFps = 0;
        memcpy(&targetFps, &fg.targetFrameRateBits, sizeof(targetFps));
        const wchar_t* overrideMarker =
            (fg.mode != fg.forwardedMode ||
             fg.generatedFrames != fg.forwardedGeneratedFrames ||
             fg.flags != fg.forwardedFlags)
                ? L" [OVERRIDE]" : L"";
        wchar_t extras[256]{};
        if (fg.optionsVersion >= 3)
            swprintf_s(extras, L", queueParallelism=%u", fg.parallelism);
        if (fg.optionsVersion >= 4) {
            wchar_t tail[100]{};
            swprintf_s(tail, L", UIRecomposition=%s", FgBooleanName(fg.uiRecomposition));
            wcscat_s(extras, tail);
        }
        if (fg.optionsVersion >= 5) {
            wchar_t tail[100]{};
            swprintf_s(tail, L", dynamicTargetFPS=%.3f", targetFps);
            wcscat_s(extras, tail);
        }
        swprintf_s(line, lineCount,
            L"%sslDLSSGSetOptions #%ld: viewport=%u, version=%u, "
            L"%s, %s, %s%s "
            L"[%s, %s, "
            L"dynamicResolution=%s, showOnlyInterpolated=%s, requestVRAM=%s], "
            L"dynamicRes=%ux%u, backBuffers=%u, inputSize=%ux%u, backbufferSize=%ux%u, "
            L"bufferFormats[color=%u mvec=%u depth=%u hudless=%u UI=%u], "
            L"errorCallback=%s%s, result=%ld",
            prefix, event.sequence, fg.viewport, fg.optionsVersion,
            mode, frames, flags, overrideMarker,
            menuDetection, retention,
            (fg.flags & 0x02u) ? L"On" : L"Off",
            (fg.flags & 0x01u) ? L"On" : L"Off",
            (fg.flags & 0x04u) ? L"On" : L"Off",
            fg.dynamicWidth, fg.dynamicHeight, fg.numBackBuffers,
            fg.motionDepthWidth, fg.motionDepthHeight, fg.colorWidth, fg.colorHeight,
            fg.colorBufferFormat, fg.motionBufferFormat, fg.depthBufferFormat,
            fg.hudlessBufferFormat, fg.uiBufferFormat,
            fg.errorCallbackPresent ? L"Present" : L"None",
            extras, event.result);
    } else {
        wchar_t options[240]{};
        // Query inputs belong in Raw debug; State changes describes returned
        // persistent state, never the arguments of the query that obtained it.
        if (fg.optionsPresent && !newState) {
            swprintf_s(options,
                L", inputOptions[v%u mode=%s (%u), framesToGenerate=%u, "
                L"flags=0x%08X, fullscreenMenuDetection=%s]",
                fg.optionsVersion, FgModeName(fg.mode), fg.mode,
                fg.generatedFrames, fg.flags,
                (fg.flags & 0x10u) ? L"On" : L"Off");
        }
        if (!fg.stateValid) {
            swprintf_s(line, lineCount,
                L"%sslDLSSGGetState #%ld: viewport=%u, stateVersion=%u%s, result=%ld "
                L"(state unavailable; output not interpreted)",
                prefix, event.sequence, fg.viewport, fg.stateVersion, options, event.result);
        } else {
            wchar_t stateExtras[240]{};
            if (fg.stateVersion >= 2)
                swprintf_s(stateExtras,
                    L", maxFramesToGenerate=%u (%uX max), VSyncAvailable=%s",
                    fg.maxGeneratedFrames, fg.maxGeneratedFrames + 1,
                    FgBooleanName(fg.vsyncAvailable));
            if (fg.stateVersion >= 4) {
                wchar_t tail[80]{};
                swprintf_s(tail, L", dynamicMFGSupported=%s",
                    FgBooleanName(fg.dynamicMfgAvailable));
                wcscat_s(stateExtras, tail);
            }
            swprintf_s(line, lineCount,
                L"%sslDLSSGGetState #%ld: viewport=%u, stateVersion=%u, "
                L"status=0x%08X (%s), minDimension=%u%s, "
                L"framesPresentedSincePreviousGetState=%u [transient]%s, result=%ld",
                prefix, event.sequence, fg.viewport, fg.stateVersion,
                fg.status, fg.status ? L"status flags set" : L"OK",
                fg.minDimension, stateExtras, fg.framesPresented, options, event.result);
        }
    }
}

void AppendFgTraceThread(const CapturedReflexEvent& event, wchar_t* line, size_t count)
{
    const size_t used = wcslen(line);
    if (event.fgTraceThreadId && used < count && count - used >= 32)
        swprintf_s(line + used, count - used, L" tid=%u", event.fgTraceThreadId);
}

void AppendFgEvent(const CapturedReflexEvent& event, bool newState, bool detailed = true)
{
    wchar_t line[1024]{};
    FormatFgDisplayLine(event, newState, line, _countof(line), detailed);
    AppendDisplayLineAtQpc(line, event.qpc);
}

void AppendFgRepeatCount(const FgStateRun& run, LONGLONG eventQpc)
{
    const bool normalSetOptions =
        run.kind == ReflexProbeProtocol::FgEventSetOptions &&
        !g_app.fgDetailedDiagnostics;
    const uint64_t count = normalSetOptions ? run.pendingDisplayRepeats : run.repeats;
    if (!count)
        return;

    wchar_t line[180]{};
    const bool isSetOptions = run.kind == ReflexProbeProtocol::FgEventSetOptions;
    const wchar_t* callName = isSetOptions ? L"slDLSSGSetOptions" :
        run.kind == ReflexProbeProtocol::SrEventSetOptions ? L"slDLSSSetOptions" : L"slDLSSGGetState";
    if (normalSetOptions) {
        // Exact complete-state repetitions, potentially across multiple
        // hidden state transitions; do not claim a single state persisted.
        swprintf_s(line,
            L"- FG SetOptions: %llu repeated calls since %s #%ld (viewport=%u).",
            static_cast<unsigned long long>(count),
            callName, run.displayed.sequence, run.viewport);
    } else {
        const wchar_t* label = isSetOptions ? L"FG SetOptions" :
            run.kind == ReflexProbeProtocol::SrEventSetOptions ? L"DLSS SR" : L"FG GetState";
        swprintf_s(line,
            L"- %s: %llu repeated calls since %s #%ld (viewport=%u).",
            label,
            static_cast<unsigned long long>(count),
            callName, run.displayed.sequence, run.viewport);
    }
    AppendDisplayLineAtQpc(line, eventQpc);
}

void AppendFgSnapshot(const FgStateRun& run, LONGLONG eventQpc)
{
    if (run.kind != ReflexProbeProtocol::FgEventSetOptions)
        return;
    wchar_t state[1024]{};
    wchar_t line[1152]{};
    FormatFgDisplayLine(run.previous, false, state, _countof(state),
        g_app.fgDetailedDiagnostics);
    swprintf_s(line, L"FG State snapshot: %s", state);
    AppendDisplayLineAtQpc(line, eventQpc);
}

void FinishFgDisplayIntervals(LONGLONG eventQpc, bool includeGetState)
{
    for (size_t i = 0; i < kFgTrackedStreams; ++i) {
        FgStateRun& run = g_app.fgRuns[i];
        if (!run.used || (!includeGetState &&
            run.kind != ReflexProbeProtocol::FgEventSetOptions))
            continue;
        AppendFgRepeatCount(run, eventQpc);
        run.repeats = 0;
        run.pendingDisplayRepeats = 0;
        run.displayed = run.previous;
    }
}

bool SetFgDetailedDiagnostics(bool detailed)
{
    // Only State Changes exposes this preference. Leave its saved value
    // intact while the checkbox is unavailable.
    if (!g_app.fgDetailedDiagnosticsControl ||
        !IsWindowEnabled(g_app.fgDetailedDiagnosticsControl))
        return false;

    // Drain already-published events under the preceding display policy.
    // A final drain may also run target cleanup and refresh the controls.
    PollSharedState();
    if (!IsWindowEnabled(g_app.fgDetailedDiagnosticsControl))
        return false;
    Button_SetCheck(g_app.fgDetailedDiagnosticsControl,
        detailed ? BST_CHECKED : BST_UNCHECKED);
    if (g_app.fgDetailedDiagnostics == detailed)
        return true;
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    if (g_app.captureMode == CaptureModeStateChanges)
        FinishFgDisplayIntervals(qpc.QuadPart, false);
    g_app.fgDetailedDiagnostics = detailed;
    AppendStatusLineAtQpc(detailed
        ? L"Detailed FG diagnostics enabled."
        : L"Detailed FG diagnostics disabled; normal FG SetOptions view active.",
        qpc.QuadPart);
    if (g_app.captureMode == CaptureModeStateChanges) {
        for (size_t i = 0; i < kFgTrackedStreams; ++i) {
            if (g_app.fgRuns[i].used)
                AppendFgSnapshot(g_app.fgRuns[i], qpc.QuadPart);
        }
    }
    return true;
}

bool SameVisibleFgSetOptions(const CapturedReflexEvent& a, const CapturedReflexEvent& b)
{
    constexpr uint32_t kVisibleFlags = 0x10u | 0x08u | 0x02u;
    return a.result == b.result &&
           a.fg.mode == b.fg.mode &&
           a.fg.forwardedMode == b.fg.forwardedMode &&
           a.fg.generatedFrames == b.fg.generatedFrames &&
           a.fg.forwardedGeneratedFrames == b.fg.forwardedGeneratedFrames &&
           a.fg.colorWidth == b.fg.colorWidth &&
           a.fg.colorHeight == b.fg.colorHeight &&
           (((a.fg.flags | b.fg.flags) & 0x02u) ||
               (a.fg.dynamicWidth == b.fg.dynamicWidth &&
                a.fg.dynamicHeight == b.fg.dynamicHeight &&
                a.fg.motionDepthWidth == b.fg.motionDepthWidth &&
                a.fg.motionDepthHeight == b.fg.motionDepthHeight)) &&
           (a.fg.flags & kVisibleFlags) == (b.fg.flags & kVisibleFlags) &&
           (a.fg.forwardedFlags & kVisibleFlags) ==
               (b.fg.forwardedFlags & kVisibleFlags);
}

bool SameFgState(const CapturedReflexEvent& a, const CapturedReflexEvent& b)
{
    if (a.kind != b.kind || a.result != b.result)
        return false;

    if (a.kind == ReflexProbeProtocol::FgEventGetState) {
        const ReflexProbeProtocol::FgEventData& left = a.fg;
        const ReflexProbeProtocol::FgEventData& right = b.fg;
        // GetState's optional DLSSGOptions are *query inputs*. Alternating
        // calls with options and nullptr (as DOOM: The Dark Ages does) must
        // not create a new runtime state. Compare only captured output fields.
        // framesPresented is transient since the preceding GetState call.
        if (left.viewport != right.viewport ||
            left.stateVersion != right.stateVersion ||
            left.stateValid != right.stateValid)
            return false;

        // An unsuccessful query has no valid output. The result code above
        // still distinguishes errors; caller inputs never do.
        if (!left.stateValid)
            return true;

        if (left.status != right.status ||
            left.minDimension != right.minDimension)
            return false;

        if (left.stateVersion >= 2 &&
            (left.maxGeneratedFrames != right.maxGeneratedFrames ||
             left.vsyncAvailable != right.vsyncAvailable))
            return false;

        return left.stateVersion < 4 ||
            left.dynamicMfgAvailable == right.dynamicMfgAvailable;
    }

    // SetOptions is a requested configuration, so all its input fields are
    // meaningful for change detection. Keep that existing behavior.
    // Replay-only data does not add new diagnostic state transitions.
    return memcmp(&a.fg, &b.fg, offsetof(ReflexProbeProtocol::FgEventData, replayable)) == 0;
}

void HandleCapturedFgEvent(const CapturedReflexEvent& event)
{
    const bool raw = CurrentCaptureMode() == CaptureModeRawDebug;
    if (raw)
        CaptureRawDebugEvent(event);

    FgStateRun* available = nullptr;
    for (size_t i = 0; i < kFgTrackedStreams; ++i) {
        FgStateRun& run = g_app.fgRuns[i];
        if (run.used && run.kind == event.kind &&
            run.viewport == event.fg.viewport) {
            if (raw) {
                // Preserve latest complete state through Raw without
                // incurring any formatting or state-change reporting cost.
                run.previous = event;
                run.displayed = event;
                return;
            }

            if (SameFgState(run.previous, event)) {
                ++run.repeats;
                // Keep snapshots' call ordinal current without copying the
                // entire event or changing the full-state comparison.
                run.previous.sequence = event.sequence;
                if (run.kind == ReflexProbeProtocol::FgEventSetOptions)
                    ++run.pendingDisplayRepeats;
            } else {
                const bool showState =
                    run.kind != ReflexProbeProtocol::FgEventSetOptions ||
                    g_app.fgDetailedDiagnostics ||
                    !SameVisibleFgSetOptions(run.displayed, event);
                if (showState) {
                    AppendFgRepeatCount(run, event.qpc);
                    AppendFgEvent(event, true, g_app.fgDetailedDiagnostics);
                    run.displayed = event;
                    run.pendingDisplayRepeats = 0;
                }
                // Hidden changes still update the true full-state baseline.
                run.previous = event;
                run.repeats = 0;
            }
            return;
        }
        if (!run.used && !available)
            available = &run;
    }

    if (!available) {
        if (!raw && !g_app.fgTrackingOverflowWarned) {
            g_app.fgTrackingOverflowWarned = true;
            AppendStatusLine(L"WARNING: FG tracker exceeded 32 viewport/function streams; "
                L"excess streams are logged uncompressed.");
        }
        if (!raw)
            AppendFgEvent(event, true, g_app.fgDetailedDiagnostics);
        return;
    }

    available->used = true;
    available->kind = event.kind;
    available->viewport = event.fg.viewport;
    available->previous = event;
    available->displayed = event;
    available->repeats = 0;
    available->pendingDisplayRepeats = 0;
    if (!raw)
        AppendFgEvent(event, true, g_app.fgDetailedDiagnostics);
}

void UpdateCurrentFgState(const CapturedReflexEvent& event)
{
    // GetState reports query results, not the game's requested FG engagement.
    // Like Reflex, report only the last successfully forwarded settings.
    if ((event.kind != ReflexProbeProtocol::FgEventSetOptions &&
         event.kind != ReflexProbeProtocol::FgEventForceApply) ||
        !g_app.fgState || event.result != 0)
        return;

    const ReflexProbeProtocol::FgEventData& fg = event.fg;
    const bool menuDetection = (fg.forwardedFlags & 0x10u) != 0;
    if (g_app.haveFgLabelState &&
        g_app.fgLabelMode == fg.forwardedMode &&
        g_app.fgLabelGeneratedFrames == fg.forwardedGeneratedFrames &&
        g_app.fgLabelMenuDetection == menuDetection)
        return;

    wchar_t label[320]{};
    swprintf_s(label, L"DLSS FG: %s | %uX | Menu Detection: %s",
        FgModeName(fg.forwardedMode), fg.forwardedGeneratedFrames + 1,
        menuDetection ? L"On" : L"Off");
    if (SetWindowTextW(g_app.fgState, label)) {
        g_app.haveFgLabelState = true;
        g_app.fgLabelMode = fg.forwardedMode;
        g_app.fgLabelGeneratedFrames = fg.forwardedGeneratedFrames;
        g_app.fgLabelMenuDetection = menuDetection;
    }
}

// The status row shows the last successful Present's effective arguments,
// not the game's request or the display's actual scanout mode. Cache exactly
// what is visible: changing unrelated Present flags/results must not redraw.
void UpdateCurrentPresentState(const CapturedReflexEvent& event)
{
    if (event.kind != ReflexProbeProtocol::PresentationEventPresent ||
        !g_app.presentState || event.result < 0)
        return;

    const auto& present = event.presentation;
    const bool allowTearing = (present.forwardedPresentFlags & 0x200u) != 0;
    if (g_app.havePresentLabelState &&
        g_app.presentLabelSyncInterval == present.forwardedSyncInterval &&
        g_app.presentLabelAllowTearing == allowTearing)
        return;

    wchar_t label[160]{};
    swprintf_s(label, L"Present: SyncInterval %u | Allow Tearing: %s",
        present.forwardedSyncInterval, allowTearing ? L"On" : L"Off");
    if (SetWindowTextW(g_app.presentState, label)) {
        g_app.havePresentLabelState = true;
        g_app.presentLabelSyncInterval = present.forwardedSyncInterval;
        g_app.presentLabelAllowTearing = allowTearing;
    }
}

const wchar_t* FgInputApiName(uint32_t api)
{
    switch (api) {
    case ReflexProbeProtocol::FgInputConstants: return L"slSetConstants";
    case ReflexProbeProtocol::FgInputTag: return L"slSetTag";
    case ReflexProbeProtocol::FgInputTagForFrame: return L"slSetTagForFrame";
    case ReflexProbeProtocol::FgInputFrameToken: return L"slGetNewFrameToken";
    case ReflexProbeProtocol::FgInputFeatureLoaded: return L"slSetFeatureLoaded(DLSS-G)";
    default: return L"unknown input API";
    }
}

void FormatFgInputEvent(const CapturedReflexEvent& event, wchar_t* line, size_t count)
{
    using namespace ReflexProbeProtocol;
    const auto& d = event.fgInput;
    wchar_t viewport[16] = L"-", frame[16] = L"-";
    if (d.viewport != kFgInputUnknown)
        swprintf_s(viewport, L"%u", d.viewport);
    if (d.frame != kFgInputUnknown)
        swprintf_s(frame, L"%u", d.frame);
    if (d.api == FgInputConstants) {
        swprintf_s(line, count,
            L"FG input #%ld %s: vp=%s frame=%s v=%u reset=%u cameraMotion=%u depthInverted=%u result=%ld",
            event.sequence, FgInputApiName(d.api), viewport, frame, d.version,
            d.reset, d.cameraMotion, d.depthInverted, event.result);
    } else if (d.api == FgInputTag || d.api == FgInputTagForFrame) {
        swprintf_s(line, count,
            L"FG input #%ld %s: vp=%s frame=%s count=%u tags=0x%02X nonNull=0x%02X null=0x%02X now=0x%02X eval=0x%02X present=0x%02X uninspected=%u result=%ld",
            event.sequence, FgInputApiName(d.api), viewport, frame, d.count,
            d.tagMask, d.nonNullMask, d.nullMask, d.nowMask, d.evaluateMask,
            d.presentMask, d.uninspected, event.result);
        for (uint32_t i = 0; i < d.detailCount && i < kFgTagDetailLimit; ++i) {
            const auto& t = d.details[i];
            const size_t used = wcslen(line);
            if (used >= count || count - used < 360)
                break;
            swprintf_s(line + used, count - used,
                L" t%u[v=%u g=%08X id=%u life=%u rv=%u rg=%08X%s n=%u fmt=%u %ux%u st=%08X ext=%ux%u]",
                i, t.tagVersion, t.tagGuidFirst, t.type, t.lifecycle,
                t.resourceVersion, t.resourceGuidFirst,
                t.resourceVersion == 0 && t.nativePresent != kFgInputUnknown
                    ? L" layout=zero-header-candidate" : L"",
                t.nativePresent,
                t.format, t.width, t.height, t.state, t.extentWidth, t.extentHeight);
            const auto& n = t.firstNativeDesc;
            if (n.status != FgNativeDescNone) {
                const size_t pos = wcslen(line);
                const wchar_t* status = L"unknown";
                switch (n.status) {
                case FgNativeDescVerified: status = L"ok"; break;
                case FgNativeDescRejected: status = L"descriptor-rejected"; break;
                case FgNativeDescQueryFailed: status = L"QI-failed"; break;
                case FgNativeDescException: status = L"exception"; break;
                default: break;
                }
                if (n.status == FgNativeDescVerified)
                    swprintf_s(line + pos, count - pos,
                        L" firstNativeDesc=%s dim=%u fmt=%u %ux%u array=%u mips=%u samples=%u quality=%u flags=%08X",
                        status, n.dimension, n.format, n.width, n.height, n.arraySize,
                        n.mipLevels, n.samples, n.sampleQuality, n.flags);
                else
                    swprintf_s(line + pos, count - pos,
                        L" firstNativeDesc=%s hr=%08X", status, n.hr);
            }
        }
    } else if (d.api == FgInputFeatureLoaded) {
        swprintf_s(line, count, L"FG input #%ld %s: requestedLoaded=%u result=%ld",
            event.sequence, FgInputApiName(d.api), d.loaded, event.result);
    } else {
        swprintf_s(line, count, L"FG input #%ld %s: returnedFrame=%s result=%ld",
            event.sequence, FgInputApiName(d.api), frame, event.result);
    }
}

void AppendFgInputRepeat(const FgInputRun& run, LONGLONG qpc)
{
    if (!run.repeats)
        return;
    wchar_t line[256]{};
    swprintf_s(line, L"- FG input: %llu equivalent calls since %s #%ld (frame index excluded).",
        static_cast<unsigned long long>(run.repeats),
        FgInputApiName(run.event.fgInput.api), run.event.sequence);
    AppendDisplayLineAtQpc(line, qpc);
}

void HandleFgInputEvent(const CapturedReflexEvent& event)
{
    if (CurrentCaptureMode() == CaptureModeRawDebug) {
        CaptureRawDebugEvent(event);
        return;
    }
    const auto& d = event.fgInput;
    FgInputRun* available = nullptr;
    for (auto& run : g_app.fgInputRuns) {
        if (!run.used) {
            if (!available)
                available = &run;
            continue;
        }
        const auto& previous = run.event.fgInput;
        if (previous.api != d.api || previous.viewport != d.viewport ||
            previous.tagMask != d.tagMask || previous.count != d.count)
            continue;
        if (d.api == ReflexProbeProtocol::FgInputFrameToken &&
            previous.explicitFrameIndex != d.explicitFrameIndex)
            continue;
        // Single frame-based resource tags can represent several independent
        // roles within every rendered frame. The coarse mask aliases unknown
        // IDs (including scaling input/output), and even known IDs may be
        // submitted with distinct D3D12 states or cleared around evaluation.
        // Count these roles independently; do not treat their interleaving
        // as a change of metadata within a role.
        if (d.api == ReflexProbeProtocol::FgInputTagForFrame &&
            d.count == 1) {
            if (previous.detailCount != d.detailCount)
                continue;
            if (d.detailCount == 1) {
                const auto& a = previous.details[0];
                const auto& b = d.details[0];
                if (a.type != b.type || a.nativePresent != b.nativePresent ||
                    a.state != b.state)
                    continue;
            }
        }
        auto oldState = previous;
        auto newState = d;
        oldState.frame = newState.frame = 0;
        if (d.api == ReflexProbeProtocol::FgInputFrameToken)
            oldState.requestedFrame = newState.requestedFrame = 0;
        if (run.event.result == event.result &&
            memcmp(&oldState, &newState, sizeof(oldState)) == 0) {
            ++run.repeats;
            return;
        }
        AppendFgInputRepeat(run, event.qpc);
        available = &run;
        break;
    }
    if (!available) {
        if (!g_app.fgInputOverflowWarned) {
            AppendDisplayLineAtQpc(L"WARNING: FG input state tracking full; use Raw debug for all input calls.", event.qpc);
            g_app.fgInputOverflowWarned = true;
        }
        return;
    }
    *available = {};
    available->used = true;
    available->event = event;
    wchar_t line[2048]{};
    FormatFgInputEvent(event, line, _countof(line));
    AppendDisplayLineAtQpc(line, event.qpc);
}

bool AppendCapturedEventToBuffer(TextBuffer& buffer, const CapturedReflexEvent& event, bool newState)
{
    wchar_t line[2048]{};
    if (event.kind == ReflexProbeProtocol::FgInputEvent) {
        FormatFgInputEvent(event, line, _countof(line));
        if (!newState && event.fgTraceThreadId) {
            AppendFgTraceThread(event, line, _countof(line));
            const auto& d = event.fgInput;
            const size_t used = wcslen(line);
            if (d.api == ReflexProbeProtocol::FgInputFrameToken &&
                used < _countof(line) && _countof(line) - used >= 40) {
                if (d.explicitFrameIndex)
                    swprintf_s(line + used, _countof(line) - used, L" requestedFrame=%u", d.requestedFrame);
                else
                    wcscat_s(line, L" requestedFrame=implicit");
            }
        }
        return AppendTextBufferLineAtQpc(buffer, line, event.qpc);
    }
    if (event.kind == ReflexProbeProtocol::PresentationEventPresent ||
        event.kind == ReflexProbeProtocol::PresentationEventSwapChain) {
        FormatPresentationEvent(event, line, _countof(line));
        return AppendTextBufferLineAtQpc(buffer, line, event.qpc);
    }
    if (event.kind == ReflexProbeProtocol::FgEventSetOptions ||
        event.kind == ReflexProbeProtocol::FgEventForceApply ||
        event.kind == ReflexProbeProtocol::FgEventGetState ||
        event.kind == ReflexProbeProtocol::SrEventSetOptions) {
        wchar_t fgLine[1024]{};
        FormatFgDisplayLine(event, newState, fgLine, _countof(fgLine));
        if (!newState)
            AppendFgTraceThread(event, fgLine, _countof(fgLine));
        return AppendTextBufferLineAtQpc(buffer, fgLine, event.qpc);
    }
    if (event.kind == ReflexProbeProtocol::ReflexEventSleep)
        FormatSleepDisplayLine(event, line, _countof(line));
    else
        FormatReflexDisplayLine(event, newState, line, _countof(line));
    return AppendTextBufferLineAtQpc(buffer, line, event.qpc);
}

bool SameReflexState(const CapturedReflexEvent& a, const CapturedReflexEvent& b)
{
    return a.kind == b.kind && a.backend == b.backend &&
           a.requestedMode == b.requestedMode &&
           a.effectiveMode == b.effectiveMode &&
           a.requestedUs == b.requestedUs &&
           a.effectiveUs == b.effectiveUs &&
           a.result == b.result;
}

void FormatRepeatCount(uint64_t repeatCount, const CapturedReflexEvent& state,
                       wchar_t* line, size_t lineCount)
{
    swprintf_s(line, lineCount, L"- Reflex State: %llu repeated calls since %s #%ld.",
        static_cast<unsigned long long>(repeatCount),
        ReflexCallName(state), state.sequence);
}

void AppendRepeatCount(uint64_t repeatCount, const CapturedReflexEvent& state,
                       LONGLONG eventQpc)
{
    if (!repeatCount)
        return;

    wchar_t line[180]{};
    FormatRepeatCount(repeatCount, state, line, _countof(line));
    AppendDisplayLineAtQpc(line, eventQpc);
}

bool SleepCountingCurrentlyEnabled()
{
    return g_app.countReflexSleep &&
           Button_GetCheck(g_app.countReflexSleep) == BST_CHECKED;
}

void AppendSleepCount(uint64_t sleepCount, const CapturedReflexEvent& state,
                      LONGLONG eventQpc)
{
    // SL1 has no sleep wrapper in ReflexProbe. Never present unavailable
    // measurement as a zero; zero only becomes meaningful after a sleep
    // event has actually been intercepted for this target.
    if (!g_app.shared)
        return;

    // An unrelated resolver may change the global discovery label while this
    // Reflex run is active. Only the captured event's backend controls whether
    // Sleep counts are supported for this run.
    if (state.backend == ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants ||
        state.backend == ReflexProbeProtocol::ReflexBackendLegacyPluginConstants)
        return;

    if (!sleepCount &&
        (!SleepCountingCurrentlyEnabled() ||
         InterlockedCompareExchange(&g_app.shared->sleepCallSerial, 0, 0) == 0))
        return;

    wchar_t line[180]{};
    if (g_app.stateSuppressedSleepCount)
        swprintf_s(line, L"Reflex Sleep: %llu calls (%llu forwarded, %llu suppressed) since %s #%ld.",
            static_cast<unsigned long long>(sleepCount),
            static_cast<unsigned long long>(sleepCount - g_app.stateSuppressedSleepCount),
            static_cast<unsigned long long>(g_app.stateSuppressedSleepCount),
            ReflexCallName(state), state.sequence);
    else
        swprintf_s(line, L"Reflex Sleep: %llu calls since %s #%ld.",
            static_cast<unsigned long long>(sleepCount),
            ReflexCallName(state), state.sequence);
    AppendDisplayLineAtQpc(line, eventQpc);
}

void FinalizeStateRun(LONGLONG eventQpc)
{
    if (g_app.haveStateEvent) {
        AppendRepeatCount(g_app.stateRepeatCount, g_app.stateEvent, eventQpc);
        AppendSleepCount(g_app.stateSleepCount, g_app.stateEvent, eventQpc);
    }
    for (size_t i = 0; i < kFgTrackedStreams; ++i) {
        if (g_app.fgRuns[i].used)
            AppendFgRepeatCount(g_app.fgRuns[i], eventQpc);
    }
    for (const auto& run : g_app.presentationRuns)
        if (run.used)
            AppendPresentationRepeat(run, eventQpc);
    for (const auto& run : g_app.fgInputRuns)
        if (run.used)
            AppendFgInputRepeat(run, eventQpc);
    ResetLiveStateTracking();
}

void SetCaptureSelection(CaptureMode mode)
{
    if (g_app.captureModeChoice)
        SendMessageW(g_app.captureModeChoice, CB_SETCURSEL, static_cast<WPARAM>(mode), 0);
}

bool SetCaptureMode(CaptureMode mode, bool showError)
{
    switch (mode) {
    case CaptureModeStateChanges:
    case CaptureModeRawDebug:
    case CaptureModeBootstrapOnly:
        break;
    default:
        SetCaptureSelection(g_app.captureMode);
        return false;
    }

    if (mode == g_app.captureMode) {
        SetCaptureSelection(mode);
        return true;
    }

    // Consume already-published events under the old capture policy.
    PollSharedState();
    if (mode == CaptureModeRawDebug && !EnsureRawDebugBuffer()) {
        if (showError)
            MessageBoxW(g_app.window,
                L"Could not allocate the bounded Raw debug capture buffer.",
                L"ReflexProbe", MB_ICONERROR);
        SetCaptureSelection(g_app.captureMode);
        return false;
    }

    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    const CaptureMode previous = g_app.captureMode;
    if (previous == CaptureModeStateChanges && mode == CaptureModeBootstrapOnly) {
        FinalizeStateRun(qpc.QuadPart);
    } else if (previous == CaptureModeStateChanges) {
        if (g_app.haveStateEvent) {
            AppendRepeatCount(g_app.stateRepeatCount, g_app.stateEvent, qpc.QuadPart);
            AppendSleepCount(g_app.stateSleepCount, g_app.stateEvent, qpc.QuadPart);
        }
        FinishFgDisplayIntervals(qpc.QuadPart, true);
        for (const auto& run : g_app.presentationRuns)
            if (run.used)
                AppendPresentationRepeat(run, qpc.QuadPart);
    }

    // Bootstrap boundaries discard diagnostic intervals, not operational labels.
    // Retain the existing raw buffer until the next raw acquisition or Clear.
    if (mode == CaptureModeBootstrapOnly || previous == CaptureModeBootstrapOnly)
        ResetLiveStateTracking();
    if (previous == CaptureModeBootstrapOnly) {
        // Report the current synthetic status on the next diagnostic poll.
        g_app.loggedContinuityStatus = -1;
        g_app.loggedContinuityPath = 0;
    }

    // Reset Reflex presentation, not the last observed complete FG state.
    // Raw mode continues updating that FG state as calls arrive.
    g_app.haveStateEvent = false;
    g_app.stateRepeatCount = 0;
    g_app.stateSleepCount = 0;
    g_app.stateSuppressedSleepCount = 0;
    for (auto& run : g_app.presentationRuns)
        run = {};
    g_app.presentationTrackingOverflowWarned = false;
    if (mode == CaptureModeRawDebug)
        ResetRawDebugCapture();

    g_app.captureMode = mode;
    SetCaptureSelection(mode);
    UpdateAcquisitionControls();

    if (mode == CaptureModeRawDebug) {
        AppendStatusLineAtQpc(
            L"Capture mode changed to Raw debug. Raw retention starts now; earlier calls are not reconstructed.",
            qpc.QuadPart);
    } else if (mode == CaptureModeBootstrapOnly) {
        AppendStatusLineAtQpc(L"Capture mode changed to Bootstrap Only.", qpc.QuadPart);
    } else if (previous == CaptureModeBootstrapOnly) {
        AppendStatusLineAtQpc(
            L"Capture mode changed to State changes. New diagnostic intervals start now.",
            qpc.QuadPart);
    } else {
        wchar_t line[224]{};
        swprintf_s(line,
            L"Capture mode changed to State changes. Raw debug stopped after %llu captured call(s); current FG states shown as snapshots.",
            static_cast<unsigned long long>(g_app.rawDebugTotalCaptured));
        AppendStatusLineAtQpc(line, qpc.QuadPart);
        for (size_t i = 0; i < kFgTrackedStreams; ++i) {
            FgStateRun& run = g_app.fgRuns[i];
            if (!run.used)
                continue;
            run.repeats = 0;
            run.pendingDisplayRepeats = 0;
            run.displayed = run.previous;
            AppendFgSnapshot(run, qpc.QuadPart);
        }
    }

    return true;
}
void HandleCapturedReflexEvent(const CapturedReflexEvent& event)
{
    if (event.kind == ReflexProbeProtocol::FgInputEvent) {
        HandleFgInputEvent(event);
        return;
    }
    if (event.kind == ReflexProbeProtocol::PresentationEventPresent ||
        event.kind == ReflexProbeProtocol::PresentationEventSwapChain) {
        if (CurrentCaptureMode() == CaptureModeRawDebug)
            CaptureRawDebugEvent(event);
        else
            HandlePresentationEvent(event);
        return;
    }
    if (event.kind == ReflexProbeProtocol::FgEventForceApply) {
        if (CurrentCaptureMode() == CaptureModeRawDebug)
            CaptureRawDebugEvent(event);
        else
            AppendFgEvent(event, true, true);
        return;
    }
    if (event.kind == ReflexProbeProtocol::FgEventSetOptions ||
        event.kind == ReflexProbeProtocol::FgEventGetState ||
        event.kind == ReflexProbeProtocol::SrEventSetOptions) {
        HandleCapturedFgEvent(event);
        return;
    }

    if (CurrentCaptureMode() == CaptureModeRawDebug) {
        CaptureRawDebugEvent(event);
        return;
    }

    if (event.kind == ReflexProbeProtocol::ReflexEventSleep) {
        if (g_app.haveStateEvent) {
            ++g_app.stateSleepCount;
            if (event.effectiveMode) ++g_app.stateSuppressedSleepCount;
        }
        return;
    }

    if (!g_app.haveStateEvent) {
        g_app.haveStateEvent = true;
        g_app.stateEvent = event;
        g_app.stateRepeatCount = 0;
        g_app.stateSleepCount = 0;
        g_app.stateSuppressedSleepCount = 0;
        AppendReflexEvent(event, true);
    } else if (event.kind != ReflexProbeProtocol::ReflexEventForceApply &&
               SameReflexState(g_app.stateEvent, event)) {
        ++g_app.stateRepeatCount;
    } else {
        AppendRepeatCount(g_app.stateRepeatCount, g_app.stateEvent, event.qpc);
        AppendSleepCount(g_app.stateSleepCount, g_app.stateEvent, event.qpc);
        AppendReflexEvent(event, true);
        g_app.stateEvent = event;
        g_app.stateRepeatCount = 0;
        g_app.stateSleepCount = 0;
        g_app.stateSuppressedSleepCount = 0;
    }
}
void RecordRunBoundary(LONGLONG eventQpc)
{
    if (CurrentCaptureMode() == CaptureModeStateChanges)
        FinalizeStateRun(eventQpc);
    else
        ResetLiveStateTracking();
}

void PollSharedState()
{
    if (!g_app.process || !g_app.shared)
        return;

    const LONG wrapped = InterlockedCompareExchange(&g_app.shared->wrappedFunctionBits, 0, 0);
    if (wrapped != g_app.wrappedFunctionBits) {
        g_app.wrappedFunctionBits = wrapped;
        UpdateWrappedInventoryLabel();
    }
    const bool targetExited = WaitForSingleObject(g_app.process, 0) == WAIT_OBJECT_0;
    if (!targetExited) RefreshFgMultiplierCompatibility();
    const bool rawDebug = CurrentCaptureMode() == CaptureModeRawDebug;
    const bool bootstrapOnly = CurrentCaptureMode() == CaptureModeBootstrapOnly;
    TextBuffer rawBatch{};
    bool rawBatchSuccess = true;

    if (!g_app.loggedInjectedBuild && g_app.shared->injectedBuild[0]) {
        wchar_t line[256]{};
        swprintf_s(line, L"Injected DLL reports build: %s", g_app.shared->injectedBuild);
        AppendStatusLine(line);
        g_app.loggedInjectedBuild = true;
    }
    if (!bootstrapOnly)
        LogSyntheticTransitions();
    UpdateSyntheticStatusLabel();

    const LONG backend = InterlockedCompareExchange(&g_app.shared->backend, 0, 0);
    const LONG hookState = InterlockedCompareExchange(&g_app.shared->hookState, 0, 0);
    if (hookState != g_app.lastHookState) {
        const LONG previousHookState = g_app.lastHookState;
        g_app.lastHookState = hookState;
        const bool warnLegacySleep =
            g_app.shared->wrapReflexSleep != 0 &&
            (backend == ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants ||
             backend == ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
        const wchar_t* legacySleepNote = warnLegacySleep
            ? L"\r\nNOTE: Reflex Sleep counting and suppression unavailable for Streamline 1.x (not intercepted by ReflexProbe)."
            : L"";
        wchar_t line[2300]{};
        switch (hookState) {
        case ReflexProbeProtocol::HookStateWaitingForDll:
            wcscpy_s(line, g_app.shared->probeReflexEnabled
                ? L"Waiting for a Reflex interception path..."
                : g_app.shared->probeDlssFgEnabled
                    ? L"Waiting for a Streamline 2.x DLSS FG interception path."
                    : L"Waiting for a DXGI swap-chain creation / Present path...");
            break;
        case ReflexProbeProtocol::HookStateInterceptArmed:
            swprintf_s(line, L"Interception armed: %s. Waiting for sl.reflex.dll to resolve its plugin gateway.",
                BackendName(backend));
            break;
        case ReflexProbeProtocol::HookStateReflexFound:
            swprintf_s(line, L"Found Reflex backend: %s%s\r\nModule: %s\r\nFile version: %s",
                BackendName(backend), legacySleepNote,
                g_app.shared->reflexPath[0] ? g_app.shared->reflexPath : L"(path unavailable)",
                g_app.shared->reflexVersion[0] ? g_app.shared->reflexVersion : L"unknown");
            break;
        case ReflexProbeProtocol::HookStateHooked:
            swprintf_s(line, L"Hook active: %s via %s%s\r\nModule: %s\r\nFile version: %s",
                BackendCallName(backend), BackendName(backend),
                previousHookState == ReflexProbeProtocol::HookStateReflexFound
                    ? L"" : legacySleepNote,
                g_app.shared->reflexPath[0] ? g_app.shared->reflexPath : L"sl.reflex.dll",
                g_app.shared->reflexVersion[0] ? g_app.shared->reflexVersion : L"unknown");
            break;
        case ReflexProbeProtocol::HookStateError:
            swprintf_s(line, L"Injected DLL error: %s",
                g_app.shared->lastError[0] ? g_app.shared->lastError : L"unknown error");
            break;
        default:
            swprintf_s(line, L"Unknown hook state: %ld", hookState);
            break;
        }
        AppendStatusLine(line);
        UpdateAcquisitionControls(); // refresh backend-dependent Sleep availability
    }

    const LONG fgHookBits = InterlockedCompareExchange(&g_app.shared->fgHookBits, 0, 0);
    const LONG newFgHooks = fgHookBits & ~g_app.lastFgHookBits;
    if (newFgHooks) {
        if (newFgHooks & 1) {
            wchar_t line[1500]{};
            swprintf_s(line, L"FG hook active: slDLSSGSetOptions\r\nModule: %s\r\nVersion: %s\r\nMethod: %s",
                g_app.shared->fgPath[0] ? g_app.shared->fgPath : L"(unknown)",
                g_app.shared->fgVersion[0] ? g_app.shared->fgVersion : L"(unknown)",
                g_app.shared->fgMethod[0] ? g_app.shared->fgMethod : L"(unknown)");
            AppendStatusLine(line);
        }
        if (newFgHooks & 2) {
            AppendStatusLine(L"FG hook active: slDLSSGGetState (runtime-reported state now observable).");
        }
        for (uint32_t api = 0; api < ReflexProbeProtocol::FgInputApiCount; ++api) {
            const LONG bit = ReflexProbeProtocol::kFgInputFirstHookBit << api;
            if (newFgHooks & bit) {
                wchar_t line[192]{};
                swprintf_s(line, L"FG input hook armed: %s", FgInputApiName(api));
                AppendStatusLine(line);
            }
        }
        g_app.lastFgHookBits = fgHookBits;
    }

    // One-shot discovery notes are outside the high-volume capture ring.
    // The injected side remembers each reported bit for the process lifetime.
    using namespace ReflexProbeProtocol;
    struct DiscoveryLabel { LONG bit; const wchar_t* label; };
    static constexpr DiscoveryLabel discoveryLabels[] = {
        {FgDiscoveryExportVerified, L"worker verified interposer export"},
        {FgDiscoveryExportMissing, L"worker export unavailable"},
        {FgDiscoveryExportForeign, L"worker export not owned by interposer"},
        {FgDiscoveryResolverSeen, L"GetProcAddress request observed"},
        {FgDiscoveryResolverNull, L"GetProcAddress returned null"},
        {FgDiscoveryOtherModule, L"resolver requested another module"},
        {FgDiscoveryBeforeVerification, L"resolver before matching interposer verification"},
        {FgDiscoveryPointerMismatch, L"resolver result differs from verified export"},
        {FgDiscoveryCallerRejected, L"resolver caller excluded"},
        {FgDiscoveryBindingRejected, L"original binding rejected"},
        {FgDiscoveryDynamicArmed, L"dynamic wrapper returned"},
        {FgDiscoveryNamedImport, L"named interposer IAT import observed"},
        {FgDiscoveryImportMismatch, L"named IAT slot differs from verified export before hook armed"},
        {FgDiscoveryImportArmed, L"direct IAT wrapper installed"},
        {FgDiscoveryFeatureResolver, L"slGetFeatureFunction request observed"},
        {FgDiscoveryEarlyExportVerified, L"early direct PE export verified"},
        {FgDiscoveryEarlyExportRejected, L"early direct PE export unavailable or rejected"}
    };
    for (uint32_t api = 0; api < FgInputApiCount; ++api) {
        const LONG notes = InterlockedExchange(&g_app.shared->fgInputDiscoveryPending[api], 0);
        for (const auto& item : discoveryLabels) {
            if (!(notes & item.bit))
                continue;
            wchar_t line[256]{};
            swprintf_s(line, L"FG discovery: %s: %s", FgInputApiName(api), item.label);
            AppendStatusLine(line);
        }
    }

    const LONG presentationBits = InterlockedCompareExchange(
        &g_app.shared->presentationHookBits, 0, 0);
    const LONG newPresentationHooks = presentationBits & ~g_app.lastPresentationHookBits;
    if (newPresentationHooks) {
        if (newPresentationHooks & 1)
            AppendStatusLine(L"DXGI factory interception active; waiting for a swap chain.");
        if (newPresentationHooks & 2)
            AppendStatusLine(L"DXGI Present interception active (policy overrides optional).");
        if (newPresentationHooks & 4)
            AppendStatusLine(L"DXGI Present1 interception active (policy overrides optional).");
        if (newPresentationHooks & 8)
            AppendStatusLine(L"DXGI ResizeBuffers interception active (observation only).");
        if (newPresentationHooks & 16)
            AppendStatusLine(L"D3D11 direct device-and-swap-chain creation intercepted.");
        if (!bootstrapOnly && (newPresentationHooks & 32))
            AppendStatusLine(L"WARNING: Recursive DXGI factory forwarding detected; aborted a nested call. Check Steam overlay chaining.");
        if (!bootstrapOnly && (newPresentationHooks & 64))
            AppendStatusLine(L"WARNING: DXGI Present predecessor lookup failed; no safe forwarding pointer for this vtable.");
        g_app.lastPresentationHookBits = presentationBits;
    }

    FinishForceApplyReflex();
    FinishForceApplyFg();
    const LONG currentSerial = InterlockedCompareExchange(&g_app.shared->eventSerial, 0, 0);
    LONG first = g_app.lastEventSerial + 1;
    const LONG available = currentSerial - first + 1;
    if (available > static_cast<LONG>(ReflexProbeProtocol::kEventCapacity)) {
        InvalidateFgReplayHistory();
        if (!bootstrapOnly) {
            const LONG lost = available - static_cast<LONG>(ReflexProbeProtocol::kEventCapacity);
            LARGE_INTEGER qpc{};
            QueryPerformanceCounter(&qpc);
            RecordRunBoundary(qpc.QuadPart);

            wchar_t line[256]{};
            swprintf_s(line,
                L"WARNING: Probe transport ring overrun; %ld call(s) were lost before the controller drained them. Capture continuity is broken at this point.",
                lost);
            AppendStatusLineAtQpc(line, qpc.QuadPart);
        }

        first = currentSerial - static_cast<LONG>(ReflexProbeProtocol::kEventCapacity) + 1;
        g_app.lastEventSerial = first - 1;
    }

    LONG processedSerial = g_app.lastEventSerial;
    LONG exitedSkipped = 0;
    LONG exitedSkippedStart = 0;
    bool gapOpen = false;
    for (LONG serial = first; serial <= currentSerial; ++serial) {
        if (serial <= 0)
            continue;

        const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
        const ReflexProbeProtocol::ReflexEvent& event = g_app.shared->events[index];
        const LONG storedSerial = InterlockedCompareExchange(
            const_cast<volatile LONG*>(&event.sequence), 0, 0);
        if (storedSerial != serial) {
            if (!targetExited)
                break; // A writer may still be finishing this event.

            // No writers can finish after process termination. Skip isolated
            // gaps rather than losing every valid event behind one dead writer.
            if (!bootstrapOnly) {
                if (!gapOpen) {
                    LARGE_INTEGER qpc{};
                    QueryPerformanceCounter(&qpc);
                    RecordRunBoundary(qpc.QuadPart);
                    exitedSkippedStart = serial;
                    gapOpen = true;
                }
                ++exitedSkipped;
            }
            processedSerial = serial;
            continue;
        }

        CapturedReflexEvent captured{};
        captured.qpc = event.qpc;
        captured.sequence = event.callSequence;
        captured.kind = event.kind;
        captured.requestedMode = event.requestedMode;
        captured.effectiveMode = event.effectiveMode;
        captured.result = event.result;
        captured.backend = event.backend;
        captured.requestedUs = event.requestedUs;
        captured.effectiveUs = event.effectiveUs;
        if (captured.kind == ReflexProbeProtocol::ReflexEventSettings)
            captured.reflexReplayable = event.reflexReplayable;
        if (captured.backend == ReflexProbeProtocol::ReflexBackendNativeNvapiD3D &&
            captured.result == 0 &&
            ((captured.kind == ReflexProbeProtocol::ReflexEventSettings && !captured.reflexReplayable) ||
             captured.kind == ReflexProbeProtocol::ReflexEventReplayUnavailable))
            captured.nvapiReplay = event.nvapiReplay;
        if (captured.kind == ReflexProbeProtocol::FgEventSetOptions ||
            captured.kind == ReflexProbeProtocol::FgEventForceApply ||
            captured.kind == ReflexProbeProtocol::FgEventGetState ||
            captured.kind == ReflexProbeProtocol::SrEventSetOptions) {
            captured.fg = event.fg;
            captured.fgTraceThreadId = event.fgTraceThreadId;
        }
        if (captured.kind == ReflexProbeProtocol::FgInputEvent) {
            captured.fgInput = event.fgInput;
            captured.fgTraceThreadId = event.fgTraceThreadId;
        }
        if (captured.kind == ReflexProbeProtocol::PresentationEventPresent ||
            captured.kind == ReflexProbeProtocol::PresentationEventSwapChain)
            captured.presentation = event.presentation;
        // A ring writer can lap this slot while we copy the payload.
        // Do not consume a mixed event even if the first sequence matched.
        const LONG copiedSerial = InterlockedCompareExchange(
            const_cast<volatile LONG*>(&event.sequence), 0, 0);
        if (copiedSerial != serial) {
            if (!bootstrapOnly) {
                LARGE_INTEGER qpc{};
                QueryPerformanceCounter(&qpc);
                RecordRunBoundary(qpc.QuadPart);
            }
            if (!targetExited)
                break;
            if (!bootstrapOnly) {
                if (!gapOpen) {
                    exitedSkippedStart = serial;
                    gapOpen = true;
                }
                ++exitedSkipped;
            }
            processedSerial = serial;
            continue;
        }
        if (gapOpen) {
            wchar_t message[224]{};
            swprintf_s(message,
                L"WARNING: final probe drain skipped %ld unavailable event(s) starting at serial #%ld.",
                exitedSkipped, exitedSkippedStart);
            AppendStatusLineAtQpc(message, captured.qpc);
            gapOpen = false;
            exitedSkipped = 0;
        }
        if (captured.kind == ReflexProbeProtocol::FgEventSetOptions ||
            captured.kind == ReflexProbeProtocol::FgEventForceApply) {
            RememberFgReplayRequest(captured);
            UpdateCurrentFgState(captured);
        }
        ReportNvapiReplayEligibility(captured);
        if (captured.kind == ReflexProbeProtocol::ReflexEventReplayUnavailable) {
            // An accepted unknown NVAPI request invalidates replay eligibility,
            // but tells us nothing about the last forwarded mode or limit.
            g_app.haveReflexRequest = false;
            g_app.reflexRequestSequence = 0;
            g_app.reflexRequestBackend = ReflexProbeProtocol::ReflexBackendUnknown;
            processedSerial = serial;
            continue;
        }
        if (captured.kind == ReflexProbeProtocol::ReflexEventSettings ||
            captured.kind == ReflexProbeProtocol::ReflexEventForceApply)
            UpdateCurrentEffectiveState(captured);
        if (captured.kind == ReflexProbeProtocol::PresentationEventPresent)
            UpdateCurrentPresentState(captured);
        if (captured.kind == ReflexProbeProtocol::ReflexEventSleep &&
            captured.sequence == 1) {
            wchar_t line[192]{};
            swprintf_s(line, L"Reflex Sleep interception confirmed: %s (first counted call %s).",
                BackendSleepCallName(captured.backend), captured.effectiveMode ? L"suppressed" : L"forwarded");
            AppendStatusLineAtQpc(line, captured.qpc);
        }
        // Explicit Force Apply calls remain visible even in Bootstrap Only.
        // Ordinary runtime capture stays suppressed; do not create a state
        // run or retain raw history just for a manual action.
        if (bootstrapOnly && captured.kind == ReflexProbeProtocol::ReflexEventForceApply)
            AppendReflexEvent(captured, false);
        if (bootstrapOnly && captured.kind == ReflexProbeProtocol::FgEventForceApply)
            AppendFgEvent(captured, true, true);
        // Operational labels and first-call discovery above are mode independent.
        // Bootstrap Only consumes events but does not build diagnostic history.
        if (!bootstrapOnly) {
            HandleCapturedReflexEvent(captured);
            if (rawDebug && rawBatchSuccess)
                rawBatchSuccess = AppendCapturedEventToBuffer(rawBatch, captured, false);
        }
        processedSerial = serial;
    }

    if (gapOpen) {
        wchar_t message[224]{};
        swprintf_s(message,
            L"WARNING: final probe drain skipped %ld unavailable event(s) starting at serial #%ld.",
            exitedSkipped, exitedSkippedStart);
        AppendStatusLine(message);
    }
    if (processedSerial > g_app.lastEventSerial)
        g_app.lastEventSerial = processedSerial;

    if (rawDebug) {
        if (rawBatchSuccess && rawBatch.length) {
            AppendLiveStatus(rawBatch.data);
        } else if (!rawBatchSuccess && !g_app.rawUiBatchWarningShown) {
            g_app.rawUiBatchWarningShown = true;
            AppendStatusLine(L"WARNING: Live Raw debug UI batching ran out of temporary RAM. The bounded binary Raw debug capture remains active.");
        }

        if (g_app.rawRingWrapNoticePending) {
            g_app.rawRingWrapNoticePending = false;
            AppendStatusLine(L"Raw debug retention reached 131072 calls; oldest retained raw calls are now overwritten as new calls arrive.");
        }
    }
    FreeTextBuffer(rawBatch);
    UpdateForceApplyReflex();
    UpdateForceApplyFg();

    if (targetExited) {
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        RecordRunBoundary(qpc.QuadPart);

        DWORD exitCode = 0;
        GetExitCodeProcess(g_app.process, &exitCode);
        wchar_t line[160]{};
        swprintf_s(line, L"Target exited with code %lu.", exitCode);
        AppendStatusLineAtQpc(line, qpc.QuadPart);
        CleanupTarget();
    }
}

} // namespace ReflexProbeController
