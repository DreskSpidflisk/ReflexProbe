#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#include "../Common/Protocol.h"

namespace ReflexProbeController {

constexpr UINT_PTR kPollTimer = 1;
constexpr UINT_PTR kWatchTimer = 2;
constexpr UINT kWatchPollIntervalMs = 10;
constexpr WPARAM kStatusTextLimit = 16u * 1024u * 1024u;
constexpr size_t kInitialTextBufferCapacity = 8 * 1024;
constexpr size_t kRawDebugCapacity = 131072;
constexpr UINT kPollIntervalMs = 50;
constexpr int kMinStatusZoom = 70;
constexpr int kMaxStatusZoom = 200;
constexpr int kStatusZoomStep = 10;
constexpr int kStatusZoomCount = (kMaxStatusZoom - kMinStatusZoom) / kStatusZoomStep + 1;

enum ControlId : int {
    IDC_GAME_PATH = 1001,
    IDC_BROWSE,
    IDC_ARGUMENTS,
    IDC_OVERRIDE_ENABLE,
    IDC_OVERRIDE_FPS,
    IDC_LAUNCH,
    IDC_STATUS,
    IDC_WORD_WRAP,
    IDC_CAPTURE_MODE,
    IDC_CAPTURE_RESERVED,
    IDC_WATCH,
    IDC_ATTACH, // Reserved for future Attach UI.
    IDC_FORCE_BOOST,
    IDC_COUNT_REFLEX_SLEEP,
    IDC_CLEAR_HISTORY,
    IDC_REFLEX_PROBING,
    IDC_FG_PROBING,
    IDC_FG_FORCE_AUTO_ON,
    IDC_FG_MENU_OVERRIDE,
    IDC_FG_MENU_OFF,
    IDC_FG_MENU_ON,
    IDC_FG_RETENTION_OVERRIDE,
    IDC_FG_RETENTION_OFF,
    IDC_FG_RETENTION_ON,
    IDC_FG_WRAP_GET_STATE,
    IDC_FG_DETAILED_DIAGNOSTICS,
    IDC_FG_MULTIPLIER_OVERRIDE,
    IDC_FG_MULTIPLIER_CHOICE,
    IDC_FG_OVERRIDE_OFF_AFTER_ON,
    IDC_FG_OFF_MODE_CHOICE,
    IDC_PRESENTATION_PROBING,
    IDC_PRESENTATION_SYNC_OVERRIDE,
    IDC_PRESENTATION_SYNC_CHOICE,
    IDC_PRESENTATION_TEARING_OVERRIDE,
    IDC_PRESENTATION_TEARING_OFF,
    IDC_PRESENTATION_TEARING_ON,
    IDC_OVERRIDE_REFRESH_CHOICE,
    IDC_FG_INPUT_TRACE,
    IDC_WRAPPED_INVENTORY,
    IDC_ENABLE_HOTKEYS,
    IDC_FG_SYNTHETIC_INPUTS,
    IDC_STATUS_ZOOM,
    IDC_LISTENING_MODE,
    IDC_REMOTE_ACTION,
    IDC_STATUS_FOLLOW,
    IDC_FG_INPUT_STATUS,
    IDC_DIAGNOSTIC_TABS,
    IDC_FG_INPUT_LIST,
    IDC_FG_INPUT_DETAILS,
    IDC_FORCE_APPLY_REFLEX,
    IDC_SUPPRESS_REFLEX_SLEEP,
    IDC_FORCE_APPLY_FG // Controller-only experimental action
};

struct FgPolicy {
    bool forceOnWhenAuto = false;
    bool overrideOffAfterSuccessfulOn = false;
    bool offOverrideAlways = false; // mode dropdown: On (After Success) is the default
    bool forceOff = false;
    bool overrideMultiplier = false;
    uint32_t multiplierFrames = 1; // 1=2X; checkbox off by default
    bool overrideMenu = false;
    bool menuDetectionOn = false;
    bool overrideRetention = false;
    bool retainResourcesWhenOff = true; // when checked, default radio is On
    bool wrapGetState = false;
    bool traceInputs = false;
    bool observeInputs = false;
    bool syntheticInputs = false;
    bool keepReflexOn = false; // selected with Synthetic FG
};

inline LONG PackFgPolicy(const FgPolicy& p)
{
    using namespace ReflexProbeProtocol;
    uint32_t bits = (p.multiplierFrames & kFgMultiplierMask) << kFgMultiplierShift;
    if (p.forceOnWhenAuto) bits |= FgForceAuto;
    if (p.forceOff) bits |= FgForceOff;
    else {
        if (p.overrideOffAfterSuccessfulOn) bits |= FgOverrideOff;
        if (p.offOverrideAlways) bits |= FgOffAlways;
    }
    if (p.overrideMultiplier) bits |= FgOverrideMultiplier;
    if (p.overrideMenu) bits |= FgOverrideMenu;
    if (p.menuDetectionOn) bits |= FgMenuOn;
    if (p.overrideRetention) bits |= FgOverrideRetention;
    if (p.retainResourcesWhenOff) bits |= FgRetentionOn;
    if (p.keepReflexOn) bits |= FgKeepReflexOn;
    return static_cast<LONG>(bits);
}

struct PresentationPolicy {
    bool overrideSyncInterval = false;
    uint32_t syncInterval = 0;
    bool overrideTearing = false;
    bool allowTearing = false;
};

enum CaptureMode : uint32_t {
    CaptureModeStateChanges = 0,
    CaptureModeRawDebug = 1,
    CaptureModeBootstrapOnly = 2
};

struct CapturedReflexEvent {
    LONGLONG qpc;
    LONG sequence;
    LONG kind;
    LONG requestedMode;
    LONG effectiveMode;
    LONG result;
    LONG backend;
    uint32_t requestedUs;
    uint32_t effectiveUs;
    union { uint32_t fgTraceThreadId; uint32_t reflexReplayable; };
    // Same discriminator as the transport event. Capture.cpp already copies
    // only the matching member and checks the published sequence afterward.
    union {
        ReflexProbeProtocol::FgEventData fg{};
        ReflexProbeProtocol::PresentationEventData presentation;
        ReflexProbeProtocol::FgInputData fgInput;
        ReflexProbeProtocol::NvapiReplayDiagnostic nvapiReplay;
    };
};
#ifdef _WIN64
static_assert(sizeof(CapturedReflexEvent) == 504, "Unexpected x64 capture event layout");
#endif

struct FgStateRun {
    bool used = false;
    LONG kind = 0;
    uint32_t viewport = 0;
    CapturedReflexEvent previous{}; // last complete state, regardless of visibility
    CapturedReflexEvent displayed{}; // latest state shown in State changes mode
    uint64_t repeats = 0; // identical calls in current complete-state run
    uint64_t pendingDisplayRepeats = 0; // genuine repeats since last displayed state
};

constexpr size_t kFgTrackedStreams = 32;
constexpr size_t kPresentationTrackedStreams = 32;
struct PresentationStateRun {
    bool used = false;
    uint64_t swapChain = 0;
    uint32_t method = 0;
    CapturedReflexEvent state{};
    uint64_t repeats = 0;
};

// Bounded, independent state-change streams, keyed by API/viewport/tag mask.
struct FgInputRun {
    bool used = false;
    CapturedReflexEvent event{};
    uint64_t repeats = 0;
};

struct TextBuffer {
    wchar_t* data = nullptr;
    size_t length = 0;
    size_t capacity = 0;
};

struct AppState {
    HINSTANCE instance = nullptr;
    HWND window = nullptr;

    HWND gameLabel = nullptr;
    HWND gamePath = nullptr;
    WNDPROC gamePathOriginalProc = nullptr;
    HWND browse = nullptr;
    HWND argumentsLabel = nullptr;
    HWND arguments = nullptr;
    HWND reflexGroup = nullptr;
    HWND reflexProbing = nullptr;
    HWND forceApplyReflex = nullptr;
    HWND fgGroup = nullptr;
    HWND presentationGroup = nullptr;
    HWND presentationProbing = nullptr;
    HWND presentationSyncOverride = nullptr;
    HWND presentationSyncChoice = nullptr;
    HWND presentationTearingOverride = nullptr;
    HWND presentationTearingFrame = nullptr;
    HWND presentationTearingOff = nullptr;
    HWND presentationTearingOn = nullptr;
    HWND fgProbing = nullptr;
    HWND forceApplyFg = nullptr;
    HWND fgMultiplierOverride = nullptr;
    HWND fgMultiplierChoice = nullptr;
    int fgMultiplierSelection = 0; // committed index, independent of popup highlight
    ReflexProbeProtocol::FgMultiplierCompatibility fgMultiplierCompatibility =
        ReflexProbeProtocol::FgMultiplierCompatibility::Pending;
    uint32_t fgMultiplierMax = 6;
    HWND fgOverrideOffAfterOn = nullptr;
    HWND fgOffModeChoice = nullptr;
    HWND fgMenuOverride = nullptr;
    HWND fgMenuFrame = nullptr;
    HWND fgMenuOff = nullptr;
    HWND fgMenuOn = nullptr;
    HWND fgRetentionOverride = nullptr;
    HWND fgRetentionFrame = nullptr;
    HWND fgRetentionOff = nullptr;
    HWND fgRetentionOn = nullptr;
    HWND fgForceAutoOn = nullptr;
    HWND fgGetState = nullptr;
    HWND fgInputTrace = nullptr;
    HWND fgInputStatus = nullptr;
    HWND fgSyntheticInputs = nullptr;
    bool syntheticOffOverrideLocked = false;
    bool savedStandaloneOffOverride = false;
    HWND fgDetailedDiagnosticsControl = nullptr;
    HWND overrideEnable = nullptr;
    HWND overrideRefreshChoice = nullptr;
    HWND overrideFps = nullptr;
    uint32_t overrideRefreshHz = 0; // 0 = Custom FPS
    wchar_t customOverrideFps[64] = L"158";
    HWND fpsLabel = nullptr;
    HWND forceBoost = nullptr;
    HWND countReflexSleep = nullptr;
    HWND suppressReflexSleep = nullptr;
    HWND reflexSleepFrame = nullptr;
    HWND reflexSleepLabel = nullptr;
    HWND launch = nullptr;
    HWND watch = nullptr;
    HWND enableHotkeys = nullptr;
#ifdef REFLEXPROBE_REMOTE
    HWND remoteAction = nullptr;
    HWND remoteStatus = nullptr;
    HWND remoteDivider = nullptr;
#endif
    HWND currentState = nullptr;
    HWND fgState = nullptr;
    HWND syntheticState = nullptr;
    HWND stateDivider = nullptr;
    HWND presentState = nullptr;
    HWND diagnosticTabs = nullptr;
    HWND fgInputsSummary = nullptr;
    HWND fgInputsDetails = nullptr;
    HWND fgInputsList = nullptr;
    bool fgInputsVisible = false;
    HWND wrappedInventory = nullptr;
    HWND captureModeLabel = nullptr;
    HWND captureModeChoice = nullptr;
    HWND clearHistory = nullptr;
    HWND wordWrap = nullptr;
    HWND statusFollow = nullptr;
    HWND statusZoom = nullptr;
    HWND status = nullptr;
    WNDPROC statusOriginalProc = nullptr;
    HFONT statusZoomFont = nullptr; // Owned whenever a custom font is selected.
    HANDLE statusFontResource = nullptr;
    int statusZoomPercent = 100;
    int statusWheelRemainder = 0;
    bool statusFollowEnabled = true;

    HANDLE process = nullptr;
    DWORD processId = 0;
    HANDLE mapping = nullptr;
    ReflexProbeProtocol::SharedState* shared = nullptr;

    LONG lastHookState = -1;
    LONG lastFgHookBits = 0;
    LONG wrappedFunctionBits = 0;
    LONG displayedContinuityStatus = -1;
    LONG64 observedContinuitySuccessCount = 0;
    ULONGLONG observedContinuitySuccessTick = 0;
    LONG loggedContinuityStatus = -1;
    LONG loggedContinuityPath = 0;
    LONG lastPresentationHookBits = 0;
    LONG lastEventSerial = 0;
    bool loggedInjectedBuild = false;
    bool rawUiBatchWarningShown = false;
    bool statusLimitWarningShown = false;

    bool haveEffectiveState = false;
    LONG currentEffectiveMode = 0;
    uint32_t currentEffectiveUs = 0;

    // Force Apply: the game's last accepted replayable Reflex request, compared
    // with the current policy and the last forwarded state on each poll.
    bool haveReflexRequest = false;
    uint32_t reflexRequestSequence = 0;
    LONG reflexRequestBackend = ReflexProbeProtocol::ReflexBackendUnknown;
    LONG reflexRequestedMode = 0;
    uint32_t reflexRequestedUs = 0;
    LONG reflexActivation = 0; // mirrors the DLL's Keep Reflex On memory
    ULONGLONG reflexPendingSince = 0; // 0 = nothing pending
    HANDLE forceApplyThread = nullptr;
    bool loggedNvapiReplayAvailable = false;
    bool loggedNvapiReplayUnavailable = false;

    // FG replay is Controller-owned, independent of capture mode or the
    // diagnostic ring's retained history. No second per-game-call snapshot.
    bool haveFgReplayRequest = false;
    ReflexProbeProtocol::FgEventData fgReplayRequest{};
    ReflexProbeProtocol::FgVerifiedHistory fgReplayHistory{};
    bool fgReplayHistoryComplete = true;
    LONG fgReplayLatestSerial = 0; // last drained game call, including rejections
    LONG fgQuietSerial = 0;        // most recent sampled live game call ordinal
    ULONGLONG fgQuietSince = 0;
    ULONGLONG fgPendingSince = 0;
    HANDLE forceApplyFgThread = nullptr;

    // Cache only the configuration fields displayed by the FG status label.
    // High-frequency identical SetOptions submissions require no Win32 text I/O.
    bool haveFgLabelState = false;
    uint32_t fgLabelMode = 0;
    uint32_t fgLabelGeneratedFrames = 0;
    bool fgLabelMenuDetection = false;

    // Only the two effective fields shown in the Present status row. This is
    // independent of State changes / Raw capture and avoids per-Present draws.
    bool havePresentLabelState = false;
    uint32_t presentLabelSyncInterval = 0;
    bool presentLabelAllowTearing = false;

    bool watchArmed = false;
    wchar_t watchTargetPath[ReflexProbeProtocol::kPathChars]{};
    bool watchOverrideEnabled = false;
    uint32_t watchOverrideUs = 0;
    bool watchForceBoostWhenOn = false;
    LONG watchReflexSleepPolicy = 0;
    bool watchProbeReflex = true;
    bool watchProbeDlssFg = false;
    bool watchProbePresentation = false;
    FgPolicy watchFgPolicy{};
    LONGLONG watchStartQpc = 0;

    CaptureMode captureMode = CaptureModeStateChanges;
    bool fgDetailedDiagnostics = false;
    CapturedReflexEvent* rawDebugEvents = nullptr;
    size_t rawDebugCount = 0;
    size_t rawDebugWriteIndex = 0;
    uint64_t rawDebugTotalCaptured = 0;
    bool rawDebugWrapped = false;
    bool rawRingWrapNoticePending = false;

    // RAM-only startup banner, stored without timestamps for Clear replay.
    TextBuffer startupDiagnostics{};
    TextBuffer displayScratch{}; // reused UI-thread-only line assembly
    bool capturingStartupDiagnostics = false;

    bool haveStateEvent = false;
    CapturedReflexEvent stateEvent{};
    uint64_t stateRepeatCount = 0;
    uint64_t stateSleepCount = 0;
    uint64_t stateSuppressedSleepCount = 0;
    FgStateRun fgRuns[kFgTrackedStreams]{};
    PresentationStateRun presentationRuns[kPresentationTrackedStreams]{};
    bool presentationTrackingOverflowWarned = false;
    bool fgTrackingOverflowWarned = false;
    FgInputRun fgInputRuns[64]{};
    bool fgInputOverflowWarned = false;
};

extern AppState g_app;

PresentationPolicy ReadPresentationPolicyFromUi();
void LogInitialPresentationPolicy(bool probingEnabled);
void LogInitialTargetPolicy(bool overrideEnabled, uint32_t overrideUs, bool forceBoostWhenOn,
                            LONG reflexSleepPolicy, bool probeReflex, bool probeDlssFg,
                            bool probePresentation, const FgPolicy& fgPolicy);
void CleanupTarget();
void UpdateAcquisitionControls();
#ifdef REFLEXPROBE_REMOTE
void TrackControllerViewChoice(HWND control, UINT notification);
void RecordControllerViewChoice(HWND control);
#endif

void SetChildFont(HWND child, HFONT font);
// Newly emitted formatted diagnostics, including Raw Debug batches.
void AppendLiveStatus(const wchar_t* text);
// Local-only restoration of the startup banner after Clear.
void ReplayStartupDiagnostics();
bool AppendTextBufferLineAtQpc(TextBuffer& buffer, const wchar_t* text, LONGLONG eventQpc);
void FreeTextBuffer(TextBuffer& buffer);
void AppendDisplayLineAtQpc(const wchar_t* text, LONGLONG eventQpc);
void AppendStatusLineAtQpc(const wchar_t* text, LONGLONG eventQpc);
void AppendStatusLine(const wchar_t* text);
void RecreateStatusControl(bool wordWrap);
bool HandleStatusZoomWheel(WPARAM wParam, LPARAM lParam);
void ApplyStatusZoomSelection();
void SetStatusFollow(bool enabled);
void InitializeStatusFont();
void ReleaseStatusFont();
void ShowStatusFontLicense();

const wchar_t* PathFileName(const wchar_t* path);
void PathDirectory(const wchar_t* path, wchar_t* out, size_t outCount);
bool GetSiblingDllPath(wchar_t* out, size_t outCount);
void LogBinaryIdentity();
bool GetLocalFunctionOwner(void* function, HMODULE& owner, wchar_t* moduleName, size_t moduleNameCount);
bool WaitForRemoteFunctionOwner(DWORD processId, const wchar_t* moduleName, uintptr_t& baseOut, DWORD timeoutMs);
bool InjectDll(HANDLE process, DWORD processId, const wchar_t* dllPath,
               bool allowPostLoadVerificationRecovery,
               wchar_t* error, size_t errorCount);
bool CreateSharedState(DWORD processId, const wchar_t* targetPath,
                       bool overrideEnabled, uint32_t overrideUs, bool forceBoostWhenOn,
                       LONG reflexSleepPolicy, bool probeReflex, bool probeDlssFg,
                       bool probePresentation,
                       const FgPolicy& fgPolicy, wchar_t* error, size_t errorCount);
bool ArmProcessWatch(const wchar_t* targetPath, bool overrideEnabled, uint32_t overrideUs,
                     bool forceBoostWhenOn, LONG reflexSleepPolicy,
                     bool probeReflex, bool probeDlssFg, bool probePresentation, const FgPolicy& fgPolicy,
                     wchar_t* error, size_t errorCount);
void CancelProcessWatch(bool logCancellation);
void PollProcessWatch();
bool AttachRunningProcess(const wchar_t* targetPath, bool overrideEnabled, uint32_t overrideUs,
                          bool forceBoostWhenOn, LONG reflexSleepPolicy,
                          bool probeReflex, bool probeDlssFg, bool probePresentation, const FgPolicy& fgPolicy,
                     wchar_t* error, size_t errorCount);

void FormatPresentationEvent(const CapturedReflexEvent& event, wchar_t* line, size_t count);
void AppendPresentationRepeat(const PresentationStateRun& run, LONGLONG qpc);
void HandlePresentationEvent(const CapturedReflexEvent& event);
void ResetLiveStateTracking();
bool EnsureRawDebugBuffer();
void ResetRawDebugCapture();
void FreeRawDebugBuffer();
void ClearCaptureHistory();
void SetCaptureSelection(CaptureMode mode);
bool SetCaptureMode(CaptureMode mode, bool showError = true);
// Controller-thread capture operations; keep display controls synchronized.
bool SetFgDetailedDiagnostics(bool detailed);
void ResetCurrentEffectiveState();
enum class ForceApplyStartResult { Started, Unchanged, Unavailable, Locked, Failed };
ForceApplyStartResult StartForceApplyReflex();
void ResetForceApplyReflex();
ForceApplyStartResult StartForceApplyFg();
void ResetForceApplyFg();
void UpdateWrappedInventoryLabel();
void UpdateSyntheticStatusLabel();
void PollSharedState();
void RefreshFgMultiplierCompatibility();

} // namespace ReflexProbeController
