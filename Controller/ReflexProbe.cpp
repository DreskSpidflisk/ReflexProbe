#ifdef REFLEXPROBE_REMOTE
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <iphlpapi.h>
#include <string>
#include <vector>
#endif
#include "ControllerInternal.h"
#include "ResourceIds.h"
#include "ControllerView.h"
#include "../Common/ControlDescriptions.h"
#include "../Common/Version.h"
#ifdef REFLEXPROBE_REMOTE
#include "RemoteListener.h"
#include "../Common/RemoteProtocol.h"
#include <commctrl.h>
#endif

#include <windowsx.h>
#include <commdlg.h>
#include <wchar.h>
#include <stdio.h>
#include <math.h>
#include <float.h>

#pragma comment(lib, "comdlg32.lib")

namespace ReflexProbeController {

constexpr wchar_t kWindowClass[] = L"ReflexProbeControlWindow";

AppState g_app;
namespace Ui = ReflexProbeUi;

constexpr int kSettingControlIds[] = {
    IDC_REFLEX_PROBING,
    IDC_OVERRIDE_ENABLE,
    IDC_FORCE_BOOST,
    IDC_COUNT_REFLEX_SLEEP,
    IDC_FG_PROBING,
    IDC_FG_FORCE_AUTO_ON,
    IDC_FG_MULTIPLIER_OVERRIDE,
    IDC_FG_OVERRIDE_OFF_AFTER_ON,
    IDC_FG_MENU_OVERRIDE,
    IDC_FG_MENU_OFF,
    IDC_FG_MENU_ON,
    IDC_FG_RETENTION_OVERRIDE,
    IDC_FG_RETENTION_OFF,
    IDC_FG_RETENTION_ON,
    IDC_FG_WRAP_GET_STATE,
    IDC_FG_INPUT_TRACE,
    IDC_FG_SYNTHETIC_INPUTS,
    IDC_FG_DETAILED_DIAGNOSTICS,
    IDC_PRESENTATION_PROBING,
    IDC_PRESENTATION_SYNC_OVERRIDE,
    IDC_PRESENTATION_TEARING_OVERRIDE,
    IDC_PRESENTATION_TEARING_OFF,
    IDC_PRESENTATION_TEARING_ON,
    IDC_ENABLE_HOTKEYS,
    IDC_OVERRIDE_REFRESH_CHOICE,
    IDC_FG_MULTIPLIER_CHOICE,
    IDC_FG_OFF_MODE_CHOICE,
    IDC_PRESENTATION_SYNC_CHOICE,
    IDC_CAPTURE_MODE,
    IDC_OVERRIDE_FPS,
};
static_assert(_countof(kSettingControlIds) == Ui::FieldCount);

constexpr int kBrowseWidth = 96;
constexpr int kAcquisitionButtonWidth = 116;
constexpr int kAcquisitionButtonHeight = 28;
constexpr int kAcquisitionGap = 8;
constexpr int kPolicyGap = 8;
constexpr int kInlineGap = 5;
constexpr int kOverrideRefreshWidth = 80;
constexpr int kOverrideFpsWidth = 68;
constexpr uint32_t kDefaultRefreshHz = 165;
constexpr uint32_t kRefreshPresets[] = { 60, 120, 144, 165, 180, 240, 360, 480, 500 };
constexpr int kClearWidth = 58;
constexpr int kCaptureGap = 7;
constexpr int kInventoryWidth = 152;
constexpr int kMinStatusZoomWidth = 46;
// Preserve the established minimum window width; control spacing is tightened
// independently rather than letting the narrower Reflex row shrink the window.
constexpr int kMinimumClientWidth = 743;

constexpr int kReflexGroupTop = 71;
constexpr int kReflexGroupHeight = 56;
constexpr int kFgGroupTop = 142;
constexpr int kFgGroupHeight = 122;
constexpr int kPresentationGroupTop = 277;
constexpr int kPresentationGroupHeight = 56;
// Preserve the acquisition-button block height at narrow widths.
constexpr int kRuntimeTop = kPresentationGroupTop + kPresentationGroupHeight + 4;
constexpr int kStatusHeadingTop = 408;
constexpr int kAcquisitionStatusGap = 8;
constexpr int kFgHotkeyBase = 0x4000;
constexpr int kFgHotkeyCount = 6;
int g_registeredFgHotkeys = 0;

bool IsSelectedGameExecutableValid()
{
    if (!g_app.gamePath)
        return false;

    wchar_t gamePath[ReflexProbeProtocol::kPathChars]{};
    GetWindowTextW(g_app.gamePath, gamePath, static_cast<int>(_countof(gamePath)));
    if (!gamePath[0])
        return false;

    const DWORD attributes = GetFileAttributesW(gamePath);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

int MinimumStatusHeaderWidth();
int MinimumTopHeaderWidth();

int MinimumWindowTrackWidth(HWND window)
{
    const int statusWidth = MinimumStatusHeaderWidth();
    int clientWidth = statusWidth > kMinimumClientWidth ? statusWidth : kMinimumClientWidth;
    const int topWidth = MinimumTopHeaderWidth();
    if (topWidth > clientWidth) clientWidth = topWidth;
    RECT frame{ 0, 0, clientWidth, 1 };
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (AdjustWindowRectEx(&frame, style, FALSE, exStyle))
        return frame.right - frame.left;
    return clientWidth;
}

LRESULT CALLBACK GamePathEditProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_KEYDOWN && wParam == VK_RETURN) {
        UpdateAcquisitionControls();
        return 0;
    }
    if (message == WM_CHAR && wParam == VK_RETURN)
        return 0;

    if (g_app.gamePathOriginalProc)
        return CallWindowProcW(g_app.gamePathOriginalProc, window, message, wParam, lParam);
    return DefWindowProcW(window, message, wParam, lParam);
}

uint32_t ReflexIntervalForRefreshRate(uint32_t refreshHz)
{
    // Empirically observed NVIDIA under-refresh ceiling (see TestFindings.md):
    // add 1/3600 second of headroom to the display refresh interval.
    return static_cast<uint32_t>(1000000.0 / refreshHz + 1000000.0 / 3600.0 + 0.5);
}

uint32_t CurrentMonitorRefreshRate(HWND window)
{
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&info)))
        return kDefaultRefreshHz;

    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) ||
        !(mode.dmFields & DM_DISPLAYFREQUENCY) || mode.dmDisplayFrequency <= 1)
        return kDefaultRefreshHz;

    return mode.dmDisplayFrequency;
}

LRESULT AddReflexRefreshChoice(uint32_t refreshHz)
{
    wchar_t label[32]{};
    if (refreshHz)
        swprintf_s(label, L"%u Hz", refreshHz);
    else
        wcscpy_s(label, Ui::Custom.wide);

    const LRESULT index = SendMessageW(g_app.overrideRefreshChoice, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(label));
    if (index >= 0)
        SendMessageW(g_app.overrideRefreshChoice, CB_SETITEMDATA, index, refreshHz);
    return index;
}

void UpdateReflexLimitSelection()
{
    const LRESULT index = SendMessageW(g_app.overrideRefreshChoice, CB_GETCURSEL, 0, 0);
    const LRESULT data = index >= 0
        ? SendMessageW(g_app.overrideRefreshChoice, CB_GETITEMDATA, index, 0) : CB_ERR;
    const uint32_t refreshHz = data > 0 ? static_cast<uint32_t>(data) : 0;
    if (refreshHz == g_app.overrideRefreshHz)
        return;

    if (!g_app.overrideRefreshHz)
        GetWindowTextW(g_app.overrideFps, g_app.customOverrideFps,
            static_cast<int>(_countof(g_app.customOverrideFps)));

    g_app.overrideRefreshHz = refreshHz;
    if (refreshHz) {
        wchar_t fpsText[64]{};
        const uint32_t interval = ReflexIntervalForRefreshRate(refreshHz);
        swprintf_s(fpsText, L"%.3f", 1000000.0 / interval);
        SetWindowTextW(g_app.overrideFps, fpsText);
    } else {
        SetWindowTextW(g_app.overrideFps, g_app.customOverrideFps);
    }
}

void InitializeReflexLimitChoice(HWND window)
{
    // Called once after the main window has been positioned, before showing it.
    // Never follow later window moves or display-mode changes automatically.
    const uint32_t refreshHz = CurrentMonitorRefreshRate(window);
    LRESULT selected = CB_ERR;
    LRESULT fallback = CB_ERR;
    bool inserted = false;
    for (const uint32_t preset : kRefreshPresets) {
        if (!inserted && refreshHz < preset) {
            selected = AddReflexRefreshChoice(refreshHz);
            inserted = true;
        }
        const LRESULT index = AddReflexRefreshChoice(preset);
        if (preset == kDefaultRefreshHz)
            fallback = index;
        if (preset == refreshHz) {
            selected = index;
            inserted = true;
        }
    }
    if (!inserted)
        selected = AddReflexRefreshChoice(refreshHz);
    const LRESULT custom = AddReflexRefreshChoice(0);
    if (selected < 0)
        selected = fallback >= 0 ? fallback : custom;
    if (selected >= 0)
        SendMessageW(g_app.overrideRefreshChoice, CB_SETCURSEL, selected, 0);

    UpdateReflexLimitSelection();
    UpdateAcquisitionControls();
}

bool ParseCustomFps(const wchar_t* fpsText, uint32_t& frameLimitUs)
{
    wchar_t* end = nullptr;
    const double fps = wcstod(fpsText, &end);
    if (end == fpsText || !_finite(fps) || fps < 0.0)
        return false;

    if (fps == 0.0) {
        frameLimitUs = 0;
        return true;
    }

    double interval = 1000000.0 / fps;
    if (interval < 1.0)
        interval = 1.0;
    if (interval > 4294967295.0)
        interval = 4294967295.0;

    frameLimitUs = static_cast<uint32_t>(interval + 0.5);
    return true;
}

bool ParseOverrideFromUi(bool& enabled, uint32_t& frameLimitUs, wchar_t* error, size_t errorCount)
{
    enabled = Button_GetCheck(g_app.overrideEnable) == BST_CHECKED;
    frameLimitUs = 0;

    if (!enabled)
        return true;

    if (g_app.overrideRefreshHz) {
        frameLimitUs = ReflexIntervalForRefreshRate(g_app.overrideRefreshHz);
        return true;
    }

    wchar_t fpsText[64]{};
    GetWindowTextW(g_app.overrideFps, fpsText, static_cast<int>(_countof(fpsText)));

    if (!ParseCustomFps(fpsText, frameLimitUs)) {
        swprintf_s(error, errorCount, L"Override FPS must be zero or a positive number.");
        return false;
    }
    return true;
}

bool ReflexProbingSelected()
{
    return g_app.reflexProbing && Button_GetCheck(g_app.reflexProbing) == BST_CHECKED;
}

bool PresentationProbingSelected()
{
    return g_app.presentationProbing && Button_GetCheck(g_app.presentationProbing) == BST_CHECKED;
}

bool FgProbingSelected()
{
    return g_app.fgProbing && Button_GetCheck(g_app.fgProbing) == BST_CHECKED;
}

PresentationPolicy ReadPresentationPolicyFromUi()
{
    PresentationPolicy policy{};
    if (PresentationProbingSelected()) {
        policy.overrideSyncInterval = Button_GetCheck(g_app.presentationSyncOverride) == BST_CHECKED;
        const LRESULT index = SendMessageW(g_app.presentationSyncChoice, CB_GETCURSEL, 0, 0);
        if (index >= 0 && index <= 4)
            policy.syncInterval = static_cast<uint32_t>(index);
        policy.overrideTearing = Button_GetCheck(g_app.presentationTearingOverride) == BST_CHECKED;
        policy.allowTearing = Button_GetCheck(g_app.presentationTearingOn) == BST_CHECKED;
    }
    return policy;
}

void LogInitialPresentationPolicy(bool probingEnabled)
{
    if (!probingEnabled)
        return;
    const PresentationPolicy policy = ReadPresentationPolicyFromUi();
    wchar_t line[160]{};
    if (policy.overrideSyncInterval) {
        swprintf_s(line, L"Initial DXGI SyncInterval override: %u (live).", policy.syncInterval);
        AppendStatusLine(line);
    } else {
        AppendStatusLine(L"Initial DXGI SyncInterval override: disabled.");
    }
    AppendStatusLine(!policy.overrideTearing
        ? L"Initial DXGI ALLOW_TEARING override: disabled."
        : policy.allowTearing
            ? L"Initial DXGI ALLOW_TEARING override: On (eligible swap chains only)."
            : L"Initial DXGI ALLOW_TEARING override: Off.");
}

void ApplyPresentationPolicyToShared()
{
    if (!g_app.shared || !PresentationProbingSelected())
        return;
    const PresentationPolicy policy = ReadPresentationPolicyFromUi();
    InterlockedExchange(&g_app.shared->presentationSyncInterval,
        static_cast<LONG>(policy.syncInterval));
    InterlockedExchange(&g_app.shared->presentationSyncOverrideEnabled,
        policy.overrideSyncInterval ? 1 : 0);
    InterlockedExchange(&g_app.shared->presentationTearingOverrideOn,
        policy.allowTearing ? 1 : 0);
    InterlockedExchange(&g_app.shared->presentationTearingOverrideEnabled,
        policy.overrideTearing ? 1 : 0);
    InterlockedIncrement(&g_app.shared->configSequence);
    if (g_app.captureMode == CaptureModeBootstrapOnly)
        return;
    wchar_t line[180]{};
    if (policy.overrideSyncInterval) {
        swprintf_s(line, L"DXGI policy: SyncInterval forced to %u on the next Present/Present1.", policy.syncInterval);
        AppendStatusLine(line);
    } else {
        AppendStatusLine(L"DXGI policy: SyncInterval override disabled; game requests pass through.");
    }
    AppendStatusLine(!policy.overrideTearing
        ? L"DXGI policy: ALLOW_TEARING override disabled."
        : policy.allowTearing
            ? L"DXGI policy: ALLOW_TEARING forced On where valid (nonzero SyncInterval clears it)."
            : L"DXGI policy: ALLOW_TEARING forced Off.");
}

FgPolicy ReadFgPolicyFromUi()
{
    FgPolicy policy{};
    if (FgProbingSelected()) {
        policy.forceOnWhenAuto = Button_GetCheck(g_app.fgForceAutoOn) == BST_CHECKED;
        policy.overrideOffAfterSuccessfulOn =
            Button_GetCheck(g_app.fgOverrideOffAfterOn) == BST_CHECKED;
        policy.offOverrideAlways =
            SendMessageW(g_app.fgOffModeChoice, CB_GETCURSEL, 0, 0) == 1;
        policy.overrideMultiplier = Button_GetCheck(g_app.fgMultiplierOverride) == BST_CHECKED;
        const LRESULT multiplierIndex = SendMessageW(
            g_app.fgMultiplierChoice, CB_GETCURSEL, 0, 0);
        if (multiplierIndex >= 0 && multiplierIndex <= 4)
            policy.multiplierFrames = static_cast<uint32_t>(multiplierIndex + 1);
        policy.overrideMenu = Button_GetCheck(g_app.fgMenuOverride) == BST_CHECKED;
        policy.menuDetectionOn = Button_GetCheck(g_app.fgMenuOn) == BST_CHECKED;
        policy.overrideRetention = Button_GetCheck(g_app.fgRetentionOverride) == BST_CHECKED;
        policy.retainResourcesWhenOff = Button_GetCheck(g_app.fgRetentionOn) == BST_CHECKED;
        policy.wrapGetState = Button_GetCheck(g_app.fgGetState) == BST_CHECKED;
        policy.syntheticInputs = ReflexProbingSelected() &&
            Button_GetCheck(g_app.fgSyntheticInputs) == BST_CHECKED;
        // FG requires Reflex: Synthetic FG also keeps the game's own Reflex
        // activation when the game later requests Off.
        if (policy.syntheticInputs)
            policy.overrideOffAfterSuccessfulOn = policy.keepReflexOn = true;
        policy.traceInputs = Button_GetCheck(g_app.fgInputTrace) == BST_CHECKED;
    }
    return policy;
}

void ApplyFgPolicyToShared()
{
    if (!g_app.shared || !FgProbingSelected())
        return;
    const FgPolicy policy = ReadFgPolicyFromUi();
    InterlockedExchange(&g_app.shared->fgPolicyBits, PackFgPolicy(policy));
    InterlockedIncrement(&g_app.shared->configSequence);
    if (g_app.captureMode == CaptureModeBootstrapOnly)
        return;
    AppendStatusLine(policy.forceOnWhenAuto
        ? L"FG policy: Force Auto to On enabled; applies to next SetOptions call."
        : L"FG policy: Force Auto to On disabled.");
    AppendStatusLine(!policy.overrideOffAfterSuccessfulOn
        ? L"FG policy: Off override disabled."
        : policy.offOverrideAlways
            ? L"FG policy: Off override Always; forward On using submitted frame count unless multiplier override is enabled."
            : L"FG policy: Off override After success; reuse last successful On/Auto request for the same viewport.");
    if (policy.overrideMultiplier) {
        wchar_t multiplierLine[128]{};
        swprintf_s(multiplierLine,
            L"FG policy: multiplier override %uX; applies to next game SetOptions call.",
            policy.multiplierFrames + 1);
        AppendStatusLine(multiplierLine);
    } else {
        AppendStatusLine(L"FG policy: multiplier override disabled.");
    }
    AppendStatusLine(!policy.overrideMenu
        ? L"FG policy: fullscreen-menu-detection override disabled."
        : (policy.menuDetectionOn
            ? L"FG policy: fullscreen-menu-detection override forced On."
            : L"FG policy: fullscreen-menu-detection override forced Off."));
    AppendStatusLine(!policy.overrideRetention
        ? L"FG policy: resource-retention override disabled."
        : (policy.retainResourcesWhenOff
            ? L"FG policy: resource-retention override forced On (retained VRAM possible while Off)."
            : L"FG policy: resource-retention override forced Off."));
}

void UnregisterFgHotkeys(HWND window)
{
    while (g_registeredFgHotkeys > 0) {
        UnregisterHotKey(window, kFgHotkeyBase + g_registeredFgHotkeys);
        --g_registeredFgHotkeys;
    }
}

void SetFgHotkeysEnabled(HWND window, bool enabled)
{
    if (!enabled) {
        UnregisterFgHotkeys(window);
        return;
    }
    if (g_registeredFgHotkeys == kFgHotkeyCount)
        return;

    for (int multiplier = 1; multiplier <= kFgHotkeyCount; ++multiplier) {
        if (!RegisterHotKey(window, kFgHotkeyBase + multiplier,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
                static_cast<UINT>('0' + multiplier))) {
            const DWORD error = GetLastError();
            UnregisterFgHotkeys(window);
            Button_SetCheck(g_app.enableHotkeys, BST_UNCHECKED);
            wchar_t line[160]{};
            swprintf_s(line,
                L"Hotkeys not enabled: Ctrl+Alt+%d registration failed (%lu).",
                multiplier, error);
            AppendStatusLine(line);
            return;
        }
        ++g_registeredFgHotkeys;
    }
}

// Local GUI notifications and hotkeys share the same post-edit operations.
// The controls have already been updated by the input path.
void CommitFgUiChange(bool refreshAvailability)
{
    if (refreshAvailability)
        UpdateAcquisitionControls();
    ApplyFgPolicyToShared();
}

void CommitPresentationUiChange(bool refreshAvailability)
{
    if (refreshAvailability)
        UpdateAcquisitionControls();
    ApplyPresentationPolicyToShared();
}

void ApplyFgMultiplierHotkey(int multiplier)
{
    if (g_registeredFgHotkeys != kFgHotkeyCount ||
        !g_app.enableHotkeys || Button_GetCheck(g_app.enableHotkeys) != BST_CHECKED ||
        !g_app.fgMultiplierOverride || !IsWindowEnabled(g_app.fgMultiplierOverride))
        return;

    const bool wasChecked = Button_GetCheck(g_app.fgMultiplierOverride) == BST_CHECKED;
    if (multiplier == 1) {
        if (!wasChecked)
            return;
        Button_SetCheck(g_app.fgMultiplierOverride, BST_UNCHECKED);
    } else {
        if (!g_app.fgMultiplierChoice ||
            (wasChecked && !IsWindowEnabled(g_app.fgMultiplierChoice)))
            return;
        const int index = multiplier - 2;
        const LRESULT previous = SendMessageW(g_app.fgMultiplierChoice, CB_GETCURSEL, 0, 0);
        if (wasChecked && previous == index)
            return;
        if (SendMessageW(g_app.fgMultiplierChoice, CB_SETCURSEL, index, 0) == CB_ERR)
            return;
#ifdef REFLEXPROBE_REMOTE
        RecordControllerViewChoice(g_app.fgMultiplierChoice);
#endif
        Button_SetCheck(g_app.fgMultiplierOverride, BST_CHECKED);
        if (wasChecked) {
            CommitFgUiChange(false);
            return;
        }
    }

    // Update dependencies and publish the final GUI state once.
    CommitFgUiChange(true);
}

bool ApplyPolicyToShared(bool logFrameLimit, bool logBoost, bool showError = true)
{
    if (!g_app.shared)
        return true;

    bool enabled = false;
    uint32_t frameLimitUs = 0;
    wchar_t error[256]{};
    if (!ParseOverrideFromUi(enabled, frameLimitUs, error, _countof(error))) {
        if (showError)
            MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    const bool forceBoostWhenOn = Button_GetCheck(g_app.forceBoost) == BST_CHECKED;

    InterlockedExchange(&g_app.shared->overrideUs, static_cast<LONG>(frameLimitUs));
    InterlockedExchange(&g_app.shared->overrideEnabled, enabled ? 1 : 0);
    InterlockedExchange(&g_app.shared->forceBoostWhenOn, forceBoostWhenOn ? 1 : 0);
    InterlockedIncrement(&g_app.shared->configSequence);
    if (g_app.captureMode == CaptureModeBootstrapOnly)
        return true;

    wchar_t line[320]{};
    if (logFrameLimit) {
        if (enabled && frameLimitUs)
            swprintf_s(line, L"Frame-limit override armed: %u us (%.3f FPS). Takes effect on the next Reflex settings call.",
                frameLimitUs, 1000000.0 / static_cast<double>(frameLimitUs));
        else if (enabled)
            wcscpy_s(line, L"Frame-limit override armed: 0 us (no explicit Reflex frame limit). Takes effect on the next Reflex settings call.");
        else
            wcscpy_s(line, L"Frame-limit override disabled. Game frameLimitUs requests will pass through unchanged.");
        AppendStatusLine(line);
    }

    if (logBoost) {
        if (forceBoostWhenOn)
            wcscpy_s(line, L"Force Boost when Reflex On enabled. Plain On requests will be forwarded as On + Boost on the next Reflex settings call.");
        else
            wcscpy_s(line, L"Force Boost when Reflex On disabled. Reflex mode requests will pass through unchanged.");
        AppendStatusLine(line);
    }
    return true;
}
bool CommitReflexLimitUiChange(bool refreshSelection, bool refreshAvailability, bool showError = true)
{
    if (refreshSelection)
        UpdateReflexLimitSelection();
    if (refreshAvailability)
        UpdateAcquisitionControls();
    return ApplyPolicyToShared(true, false, showError);
}

void CommitProbeSelectionUiChange()
{
    UpdateAcquisitionControls();
    if (!g_app.process && !g_app.watchArmed && !g_app.haveEffectiveState)
        ResetCurrentEffectiveState();
    else
        UpdateSyntheticStatusLabel();
}

// One availability decision drives both the native control and its
// remote explanation. Prerequisites take precedence over lifecycle locks.
void SetSettingAvailability(HWND control, Ui::Field field, bool prerequisites, bool locked)
{
    const auto reason = ReflexProbeRemoteProtocol::ResolveAvailability(prerequisites, locked);
    RecordControlAvailability(field, reason);
    EnableWindow(control, ReflexProbeRemoteProtocol::IsAvailable(reason));
}

void UpdateAcquisitionControls()
{
    const bool targetActive = g_app.process != nullptr;
    const bool watching = g_app.watchArmed;
    const bool validTarget = IsSelectedGameExecutableValid();
    const bool reflexEnabled = ReflexProbingSelected();
    const bool fgEnabled = FgProbingSelected();
    const bool anyProbe = reflexEnabled || fgEnabled || PresentationProbingSelected();
    const bool probeSelectionLocked = targetActive || watching;

    if (g_app.launch)
        EnableWindow(g_app.launch, validTarget && anyProbe && !targetActive && !watching);
    if (g_app.watch) {
        EnableWindow(g_app.watch, watching || (validTarget && anyProbe && !targetActive));
        SetWindowTextW(g_app.watch, watching ? L"Cancel Watch" : L"Watch + Inject");
    }

    if (g_app.gamePath)
        EnableWindow(g_app.gamePath, !watching);
    if (g_app.browse)
        EnableWindow(g_app.browse, !watching);
    if (g_app.arguments)
        EnableWindow(g_app.arguments, !watching);

    if (g_app.reflexProbing)
        SetSettingAvailability(g_app.reflexProbing, Ui::Field::ReflexProbing, true, probeSelectionLocked);
    if (g_app.fgProbing)
        SetSettingAvailability(g_app.fgProbing, Ui::Field::FgProbing, true, probeSelectionLocked);
    if (g_app.presentationProbing)
        SetSettingAvailability(g_app.presentationProbing, Ui::Field::PresentationProbing, true, probeSelectionLocked);
    const bool presentationEnabled = PresentationProbingSelected();
    if (g_app.presentationSyncOverride)
        SetSettingAvailability(g_app.presentationSyncOverride, Ui::Field::SyncOverride, presentationEnabled, watching);
    if (g_app.presentationSyncChoice)
        SetSettingAvailability(g_app.presentationSyncChoice, Ui::Field::SyncInterval, presentationEnabled &&
            Button_GetCheck(g_app.presentationSyncOverride) == BST_CHECKED, watching);
    if (g_app.presentationTearingOverride)
        SetSettingAvailability(g_app.presentationTearingOverride, Ui::Field::TearingOverride, presentationEnabled, watching);
    const bool tearingChecked = g_app.presentationTearingOverride &&
        Button_GetCheck(g_app.presentationTearingOverride) == BST_CHECKED;
    if (g_app.presentationTearingOff)
        SetSettingAvailability(g_app.presentationTearingOff, Ui::Field::TearingOff, presentationEnabled && tearingChecked, watching);
    if (g_app.presentationTearingOn)
        SetSettingAvailability(g_app.presentationTearingOn, Ui::Field::TearingOn, presentationEnabled && tearingChecked, watching);
    if (g_app.fgForceAutoOn)
        SetSettingAvailability(g_app.fgForceAutoOn, Ui::Field::ForceAuto, fgEnabled, watching);
    if (g_app.fgMultiplierOverride)
        SetSettingAvailability(g_app.fgMultiplierOverride, Ui::Field::MultiplierOverride, fgEnabled, watching);
    // Synthetic continuity requires both probes and an active FG policy.
    // Preserve the user's standalone Off override choice when leaving it.
    if (g_app.fgSyntheticInputs && (!reflexEnabled || !fgEnabled))
        Button_SetCheck(g_app.fgSyntheticInputs, BST_UNCHECKED);
    const bool syntheticSelected = reflexEnabled && fgEnabled &&
        g_app.fgSyntheticInputs &&
        Button_GetCheck(g_app.fgSyntheticInputs) == BST_CHECKED;
    if (g_app.fgOverrideOffAfterOn) {
        if (syntheticSelected && !g_app.syntheticOffOverrideLocked) {
            g_app.savedStandaloneOffOverride =
                Button_GetCheck(g_app.fgOverrideOffAfterOn) == BST_CHECKED;
        } else if (!syntheticSelected && g_app.syntheticOffOverrideLocked) {
            Button_SetCheck(g_app.fgOverrideOffAfterOn,
                g_app.savedStandaloneOffOverride ? BST_CHECKED : BST_UNCHECKED);
        }
        if (syntheticSelected)
            Button_SetCheck(g_app.fgOverrideOffAfterOn, BST_CHECKED);
        g_app.syntheticOffOverrideLocked = syntheticSelected;
        SetSettingAvailability(g_app.fgOverrideOffAfterOn, Ui::Field::FgOffOverride, fgEnabled && !syntheticSelected, watching);
    }
    const bool offOverrideChecked = g_app.fgOverrideOffAfterOn &&
        Button_GetCheck(g_app.fgOverrideOffAfterOn) == BST_CHECKED;
    if (g_app.fgOffModeChoice)
        SetSettingAvailability(g_app.fgOffModeChoice, Ui::Field::FgOffMode, fgEnabled && offOverrideChecked, watching);
    const bool multiplierChecked = g_app.fgMultiplierOverride &&
        Button_GetCheck(g_app.fgMultiplierOverride) == BST_CHECKED;
    if (g_app.fgMultiplierChoice)
        SetSettingAvailability(g_app.fgMultiplierChoice, Ui::Field::Multiplier, fgEnabled && multiplierChecked, watching);
    if (g_app.fgMenuOverride)
        SetSettingAvailability(g_app.fgMenuOverride, Ui::Field::MenuOverride, fgEnabled, watching);
    const bool menuOverrideChecked = g_app.fgMenuOverride &&
        Button_GetCheck(g_app.fgMenuOverride) == BST_CHECKED;
    if (g_app.fgMenuOff)
        SetSettingAvailability(g_app.fgMenuOff, Ui::Field::MenuOff, fgEnabled && menuOverrideChecked, watching);
    if (g_app.fgMenuOn)
        SetSettingAvailability(g_app.fgMenuOn, Ui::Field::MenuOn, fgEnabled && menuOverrideChecked, watching);
    if (g_app.fgRetentionOverride)
        SetSettingAvailability(g_app.fgRetentionOverride, Ui::Field::RetentionOverride, fgEnabled, watching);
    const bool retentionChecked = g_app.fgRetentionOverride &&
        Button_GetCheck(g_app.fgRetentionOverride) == BST_CHECKED;
    if (g_app.fgRetentionOff)
        SetSettingAvailability(g_app.fgRetentionOff, Ui::Field::RetentionOff, fgEnabled && retentionChecked, watching);
    if (g_app.fgRetentionOn)
        SetSettingAvailability(g_app.fgRetentionOn, Ui::Field::RetentionOn, fgEnabled && retentionChecked, watching);
    if (g_app.fgGetState)
        SetSettingAvailability(g_app.fgGetState, Ui::Field::GetState, fgEnabled, probeSelectionLocked);
    if (g_app.fgSyntheticInputs)
        SetSettingAvailability(g_app.fgSyntheticInputs, Ui::Field::Synthetic, reflexEnabled && fgEnabled, probeSelectionLocked);
    if (g_app.fgInputTrace)
        SetSettingAvailability(g_app.fgInputTrace, Ui::Field::InputTrace, fgEnabled, probeSelectionLocked);
    if (g_app.fgDetailedDiagnosticsControl) {
        // The stored State Changes preference survives a temporarily forced
        // checkbox state, just as the standalone FG Off override choice does.
        const bool stateChanges = g_app.captureMode == CaptureModeStateChanges;
        Button_SetCheck(g_app.fgDetailedDiagnosticsControl,
            stateChanges && g_app.fgDetailedDiagnostics ? BST_CHECKED : BST_UNCHECKED);
        SetSettingAvailability(g_app.fgDetailedDiagnosticsControl, Ui::Field::Diagnostics, fgEnabled && stateChanges, false);
    }

    if (g_app.overrideEnable)
        SetSettingAvailability(g_app.overrideEnable, Ui::Field::ReflexLimit, reflexEnabled, watching);
    const bool frameOverrideChecked =
        g_app.overrideEnable && Button_GetCheck(g_app.overrideEnable) == BST_CHECKED;
    const bool frameOverridePrerequisites = reflexEnabled && frameOverrideChecked;
    if (g_app.overrideRefreshChoice)
        SetSettingAvailability(g_app.overrideRefreshChoice, Ui::Field::Refresh, frameOverridePrerequisites, watching);
    if (g_app.overrideFps)
        SetSettingAvailability(g_app.overrideFps, Ui::Field::Fps, frameOverridePrerequisites && !g_app.overrideRefreshHz, watching);
    if (g_app.forceBoost)
        SetSettingAvailability(g_app.forceBoost, Ui::Field::ForceBoost, reflexEnabled, watching);
    if (g_app.countReflexSleep)
        SetSettingAvailability(g_app.countReflexSleep, Ui::Field::CountSleep, reflexEnabled, probeSelectionLocked);
    if (g_app.clearHistory)
        EnableWindow(g_app.clearHistory, !targetActive && !watching);
}

#ifdef REFLEXPROBE_REMOTE
// Only the stable settings catalogue is addressable. No general native
// message dispatch or acquisition commands are exposed.
namespace {
using Outcome = ReflexProbeRemoteProtocol::SettingOutcome;
HWND SettingControl(Ui::Field field)
{
    return Ui::Index(field) < Ui::FieldCount
        ? GetDlgItem(g_app.window, kSettingControlIds[Ui::Index(field)]) : nullptr;
}
Outcome SettingAvailability(Ui::Field field)
{
    const HWND control = SettingControl(field);
    if (control && IsWindowEnabled(control)) return Outcome::Accepted;
    return RecordedControlAvailability(field) == ReflexProbeRemoteProtocol::Availability::Locked
        ? Outcome::Locked : Outcome::Unavailable;
}
bool LocalChoiceOpen()
{
    const HWND choices[] = {g_app.overrideRefreshChoice, g_app.fgMultiplierChoice,
        g_app.fgOffModeChoice, g_app.presentationSyncChoice, g_app.captureModeChoice};
    for (HWND choice : choices)
        if (choice && SendMessageW(choice, CB_GETDROPPEDSTATE, 0, 0)) return true;
    return false;
}
bool CurrentCustomFpsValid()
{
    wchar_t text[64]{};
    GetWindowTextW(g_app.overrideFps, text, static_cast<int>(_countof(text)));
    uint32_t ignored = 0;
    return ParseCustomFps(text, ignored);
}
}

ReflexProbeRemoteProtocol::SettingOutcome ApplyRemoteSetting(
    const ReflexProbeRemoteProtocol::SettingRequest& request)
{
    namespace Wire = ReflexProbeRemoteProtocol;
    using F = Ui::Field;
    if (!Wire::ValidSettingRequest(request)) return Outcome::InvalidValue;
    // Native modal dialogs and open dropdowns may expose transient UI
    // state. Do not publish a hover selection as an accepted setting.
    if (!g_app.window || !IsWindowEnabled(g_app.window) || LocalChoiceOpen())
        return Outcome::Locked;
    const auto field = request.field;
    auto available = SettingAvailability(field);
    if (available != Outcome::Accepted) return available;
    HWND control = SettingControl(field);
    const auto value = request.value;

    if (field == F::CaptureMode) {
        const auto mode = static_cast<CaptureMode>(value);
        if (g_app.captureMode == mode) return Outcome::Unchanged;
        return SetCaptureMode(mode, false) ? Outcome::Accepted : Outcome::Failed;
    }
    if (field == F::Diagnostics) {
        const bool detailed = value != 0;
        if (g_app.fgDetailedDiagnostics == detailed) return Outcome::Unchanged;
        return SetFgDetailedDiagnostics(detailed) ? Outcome::Accepted : Outcome::Failed;
    }
    if (field == F::Fps) {
        wchar_t text[Wire::kMaxFpsText + 1]{};
        for (size_t i = 0; i < request.fps.size(); ++i)
            text[i] = static_cast<wchar_t>(request.fps[i]);
        uint32_t ignored = 0;
        if (!ParseCustomFps(text, ignored)) return Outcome::InvalidValue;
        if (!SetWindowTextW(control, text)) return Outcome::Failed;
        // Visible text is not necessarily already committed. Even matching
        // text must go through the normal FPS commit path.
        return CommitReflexLimitUiChange(false, false, false)
            ? Outcome::Accepted : Outcome::Failed;
    }
    if (Ui::Kind(field) == Ui::ControlKind::Choice) {
        LRESULT index = static_cast<LRESULT>(value);
        if (field == F::Multiplier) index -= 2;
        if (field == F::Refresh) {
            index = CB_ERR;
            const LRESULT count = SendMessageW(control, CB_GETCOUNT, 0, 0);
            for (LRESULT i = 0; i < count; ++i) {
                const LRESULT item = SendMessageW(control, CB_GETITEMDATA, i, 0);
                if (item != CB_ERR && static_cast<uint32_t>(item) == value) {
                    index = i;
                    break;
                }
            }
            if (index == CB_ERR) return Outcome::InvalidValue;
        }
        if (index < 0 || index >= SendMessageW(control, CB_GETCOUNT, 0, 0))
            return Outcome::InvalidValue;
        if (SendMessageW(control, CB_GETCURSEL, 0, 0) == index)
            return Outcome::Unchanged;
        if (field == F::Refresh && value == 0) {
            uint32_t ignored = 0;
            if (!ParseCustomFps(g_app.customOverrideFps, ignored)) return Outcome::InvalidValue;
        }
        if (SendMessageW(control, CB_SETCURSEL, index, 0) == CB_ERR)
            return Outcome::Failed;
        RecordControllerViewChoice(control);
        if (field == F::Refresh)
            return CommitReflexLimitUiChange(true, true, false) ? Outcome::Accepted : Outcome::Failed;
        if (field == F::SyncInterval) CommitPresentationUiChange(false);
        else CommitFgUiChange(false);
        return Outcome::Accepted;
    }
    if (const auto* pair = Ui::FindRadio(field)) {
        available = SettingAvailability(pair->on);
        if (available != Outcome::Accepted) return available;
        const HWND on = SettingControl(pair->on);
        const bool desired = value != 0;
        if ((Button_GetCheck(control) == BST_CHECKED) == !desired &&
            (Button_GetCheck(on) == BST_CHECKED) == desired)
            return Outcome::Unchanged;
        Button_SetCheck(control, desired ? BST_UNCHECKED : BST_CHECKED);
        Button_SetCheck(on, desired ? BST_CHECKED : BST_UNCHECKED);
        if (field == F::TearingOff) CommitPresentationUiChange(true);
        else CommitFgUiChange(true);
        return Outcome::Accepted;
    }
    const bool checked = value != 0;
    if ((Button_GetCheck(control) == BST_CHECKED) == checked) return Outcome::Unchanged;
    // Preflight the same numeric parser before a shared-policy commit can
    // display a local validation dialog. Leave the native draft untouched.
    if (!g_app.overrideRefreshHz &&
        ((field == F::ReflexLimit && checked) ||
         (field == F::ForceBoost && g_app.shared &&
          Button_GetCheck(g_app.overrideEnable) == BST_CHECKED)) &&
        !CurrentCustomFpsValid()) return Outcome::InvalidValue;
    Button_SetCheck(control, checked ? BST_CHECKED : BST_UNCHECKED);
    switch (field) {
    case F::ReflexProbing: case F::FgProbing: case F::PresentationProbing:
        CommitProbeSelectionUiChange(); break;
    case F::ReflexLimit:
        return CommitReflexLimitUiChange(false, true, false) ? Outcome::Accepted : Outcome::Failed;
    case F::ForceBoost:
        return ApplyPolicyToShared(false, true, false) ? Outcome::Accepted : Outcome::Failed;
    case F::CountSleep: case F::GetState: case F::InputTrace: break;
    case F::Synthetic:
        UpdateAcquisitionControls(); UpdateSyntheticStatusLabel(); break;
    case F::SyncOverride: case F::TearingOverride:
        CommitPresentationUiChange(true); break;
    case F::ForceAuto: case F::MultiplierOverride: case F::FgOffOverride:
    case F::MenuOverride: case F::RetentionOverride:
        CommitFgUiChange(true); break;
    default: return Outcome::InvalidValue;
    }
    return Outcome::Accepted;
}

void RefreshRemoteControls();
void SetListeningMode(HWND window, bool enabled);
namespace {
using ReflexProbeRemoteProtocol::Endpoint;
using ReflexProbeRemoteProtocol::Access;
namespace Wire = ReflexProbeRemoteProtocol;
Endpoint remoteEndpoint{};
constexpr int kRemoteActionWidth = 130;
HWND peerDialog = nullptr;
RemotePeersView renderedPeers{};
bool refreshingPeers = false;
bool peerDialogInitialized = false;

// Drafts survive closing the modeless dialog and stopping the listener.
std::wstring remoteAddressDraft;
std::wstring remotePortDraft = std::to_wstring(remoteEndpoint.port);
bool remoteDraftInitialized = false;
struct BindChoice { uint32_t ip; std::wstring caption; };
std::vector<BindChoice> bindChoices;

std::wstring Ipv4Text(uint32_t ip)
{
    wchar_t address[16]{};
    swprintf_s(address, L"%u.%u.%u.%u",
        static_cast<unsigned>(ip >> 24),
        static_cast<unsigned>((ip >> 16) & 255u),
        static_cast<unsigned>((ip >> 8) & 255u),
        static_cast<unsigned>(ip & 255u));
    return address;
}

std::wstring ControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring result(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(control, result.data(), length + 1);
    result.resize(static_cast<size_t>(copied));
    return result;
}

std::string NumericText(const std::wstring& value)
{
    std::string result;
    for (const wchar_t ch : value) {
        if (ch > 127) return {};
        result.push_back(static_cast<char>(ch));
    }
    return result;
}

void AddBindChoice(uint32_t ip, const wchar_t* name)
{
    for (const auto& choice : bindChoices)
        if (choice.ip == ip) return;
    bindChoices.push_back({ip, Ipv4Text(ip) + L" - " + name});
}

void EnumerateBindChoices()
{
    bindChoices.clear();
    // Microsoft recommends an initial 15 KiB buffer. Bound retries if
    // the adapter inventory changes while it is being enumerated.
    std::vector<unsigned char> buffer(15u * 1024u);
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
        GAA_FLAG_SKIP_DNS_SERVER;
    for (int attempt = 0; attempt < 3; ++attempt) {
        ULONG size = static_cast<ULONG>(buffer.size());
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        const ULONG result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
        if (result == ERROR_BUFFER_OVERFLOW) {
            buffer.resize(size);
            continue;
        }
        if (result != NO_ERROR) break;
        for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp) continue;
            for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
                const auto& address = unicast->Address;
                if (!address.lpSockaddr || address.lpSockaddr->sa_family != AF_INET ||
                    address.iSockaddrLength < static_cast<int>(sizeof(sockaddr_in))) continue;
                const auto* v4 = reinterpret_cast<const sockaddr_in*>(address.lpSockaddr);
                const uint32_t ip = ntohl(v4->sin_addr.s_addr);
                if (Wire::IsDevelopmentAddress(ip) && !Wire::IsLoopback(ip))
                    AddBindChoice(ip, adapter->FriendlyName ? adapter->FriendlyName : L"Adapter");
            }
        }
        break;
    }
    if (!remoteDraftInitialized) {
        // An address is a suggestion, never an instruction to start.
        // Multiple candidates (including VPNs) require an explicit choice.
        if (bindChoices.size() == 1) remoteAddressDraft = Ipv4Text(bindChoices.front().ip);
        remoteDraftInitialized = true;
    }
    AddBindChoice(0x7f000001u, L"Loopback");
    AddBindChoice(0u, L"All IPv4 interfaces");
}

void SaveRemoteDraft(HWND dialog)
{
    remoteAddressDraft = ControlText(GetDlgItem(dialog, IDC_REMOTE_BIND_ADDRESS));
    for (const auto& choice : bindChoices) {
        if (remoteAddressDraft == choice.caption) {
            remoteAddressDraft = Ipv4Text(choice.ip);
            break;
        }
    }
    remotePortDraft = ControlText(GetDlgItem(dialog, IDC_REMOTE_BIND_PORT));
}

void RefreshBindControls(HWND dialog, bool listening)
{
    HWND address = GetDlgItem(dialog, IDC_REMOTE_BIND_ADDRESS);
    HWND port = GetDlgItem(dialog, IDC_REMOTE_BIND_PORT);
    if (!listening) {
        EnumerateBindChoices();
        SendMessageW(address, CB_RESETCONTENT, 0, 0);
        for (const auto& choice : bindChoices)
            SendMessageW(address, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.caption.c_str()));
    }
    SetWindowTextW(address, remoteAddressDraft.c_str());
    SetWindowTextW(port, remotePortDraft.c_str());
    EnableWindow(address, !listening);
    EnableWindow(port, !listening);
    SetDlgItemTextW(dialog, IDC_REMOTE_LISTEN_TOGGLE,
        listening ? L"Stop Listening" : L"Start Listening");
}

bool ReadRemoteBind(HWND dialog)
{
    SaveRemoteDraft(dialog);
    const auto host = NumericText(remoteAddressDraft);
    const auto port = NumericText(remotePortDraft);
    Endpoint candidate{};
    if (!Wire::ParseBindEndpoint(host.c_str(), port.c_str(), candidate)) {
        MessageBoxW(dialog, L"Select a local private IPv4 address, loopback or all IPv4 interfaces "
            L"and enter a TCP port from 1 to 65535.", L"ReflexProbe Remote", MB_ICONWARNING);
        return false;
    }
    remoteEndpoint = candidate;
    remoteAddressDraft = Ipv4Text(candidate.ipv4);
    remotePortDraft = std::to_wstring(candidate.port);
    return true;
}

const RemotePeerView* PeerById(const RemotePeersView& view, uint64_t id)
{
    for (size_t i = 0; i < view.count; ++i)
        if (view.peers[i].id == id) return &view.peers[i];
    return nullptr;
}
uint64_t RowId(HWND list, int row)
{
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = row;
    return ListView_GetItem(list, &item) ? static_cast<uint64_t>(item.lParam) : 0;
}
uint64_t SelectedPeer(HWND dialog)
{
    HWND list = GetDlgItem(dialog, IDC_REMOTE_PEER_LIST);
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    return row < 0 ? 0 : RowId(list, row);
}
void UpdatePeerButtons(HWND dialog)
{
    const auto peers = ReadRemotePeers();
    const auto* peer = PeerById(peers, SelectedPeer(dialog));
    EnableWindow(GetDlgItem(dialog, IDC_REMOTE_PEER_READ_ONLY),
        peer && peer->access != Access::ReadOnly);
    EnableWindow(GetDlgItem(dialog, IDC_REMOTE_PEER_READ_WRITE),
        peer && peer->access != Access::ReadWrite);
    EnableWindow(GetDlgItem(dialog, IDC_REMOTE_PEER_DISCONNECT), peer != nullptr);
}
void SetPeerRowAccess(HWND list, int row, Access access)
{
    wchar_t pending[] = L"Pending", connected[] = L"Connected";
    wchar_t none[] = L"-", ro[] = L"Read-only", rw[] = L"Read-write";
    ListView_SetItemText(list, row, 1, access == Access::Pending ? pending : connected);
    ListView_SetItemText(list, row, 2, access == Access::Pending ? none :
        access == Access::ReadOnly ? ro : rw);
}
void RefreshPeerDialog(const RemotePeersView& peers, size_t pending)
{
    if (!peerDialog) return;
    const bool listening = RemoteListening();
    static bool previousListening = false;
    const bool initial = !peerDialogInitialized;
    bool changed = initial || listening != previousListening ||
        renderedPeers.count != peers.count;
    if (!changed) {
        for (size_t i = 0; i < peers.count; ++i) {
            const auto* old = PeerById(renderedPeers, peers.peers[i].id);
            if (!old || old->access != peers.peers[i].access) { changed = true; break; }
        }
    }
    if (!changed) return;
    if (initial || listening != previousListening) RefreshBindControls(peerDialog, listening);
    peerDialogInitialized = true;
    previousListening = listening;
    wchar_t endpoint[128]{};
    if (listening) {
        swprintf_s(endpoint, L"TCP Listening on %u.%u.%u.%u:%u (Unencrypted)",
            static_cast<unsigned>(remoteEndpoint.ipv4 >> 24),
            static_cast<unsigned>((remoteEndpoint.ipv4 >> 16) & 255u),
            static_cast<unsigned>((remoteEndpoint.ipv4 >> 8) & 255u),
            static_cast<unsigned>(remoteEndpoint.ipv4 & 255u),
            static_cast<unsigned>(remoteEndpoint.port));
    } else {
        wcscpy_s(endpoint, L"TCP Not Listening");
    }
    SetDlgItemTextW(peerDialog, IDC_REMOTE_PEER_ENDPOINT, endpoint);
    wchar_t count[96]{};
    swprintf_s(count, L"%u connected, %u pending - %u of %u peers",
        static_cast<unsigned>(peers.count - pending), static_cast<unsigned>(pending),
        static_cast<unsigned>(peers.count), static_cast<unsigned>(Wire::kMaxPeers));
    SetDlgItemTextW(peerDialog, IDC_REMOTE_PEER_COUNT, count);

    HWND list = GetDlgItem(peerDialog, IDC_REMOTE_PEER_LIST);
    refreshingPeers = true;
    // Retain surviving rows and their selection/focus. A new socket
    // never inherits the selection of a removed row with the same address.
    for (int row = ListView_GetItemCount(list) - 1; row >= 0; --row)
        if (!PeerById(peers, RowId(list, row))) ListView_DeleteItem(list, row);
    for (size_t i = 0; i < peers.count; ++i) {
        const auto& peer = peers.peers[i];
        int row = -1;
        for (int n = 0; n < ListView_GetItemCount(list); ++n)
            if (RowId(list, n) == peer.id) { row = n; break; }
        if (row < 0) {
            wchar_t address[32]{};
            swprintf_s(address, L"%ls:%u", peer.address, static_cast<unsigned>(peer.port));
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_PARAM;
            item.iItem = ListView_GetItemCount(list);
            item.pszText = address;
            item.lParam = static_cast<LPARAM>(peer.id);
            row = ListView_InsertItem(list, &item);
            if (row >= 0) SetPeerRowAccess(list, row, peer.access);
        } else {
            const auto* old = PeerById(renderedPeers, peer.id);
            if (!old || old->access != peer.access) SetPeerRowAccess(list, row, peer.access);
        }
    }
    refreshingPeers = false;
    renderedPeers = peers;
    UpdatePeerButtons(peerDialog);
}
INT_PTR CALLBACK PeerManagementDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_INITDIALOG: {
        peerDialog = dialog;
        renderedPeers = {};
        SendDlgItemMessageW(dialog, IDC_REMOTE_BIND_PORT, EM_SETLIMITTEXT, 15, 0);
        HWND list = GetDlgItem(dialog, IDC_REMOTE_PEER_LIST);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        wchar_t endpoint[] = L"Peer endpoint", state[] = L"State", access[] = L"Access";
        wchar_t* names[] = {endpoint, state, access};
        RECT area{};
        GetClientRect(list, &area);
        const int width = area.right - area.left;
        const int widths[] = {width * 46 / 100, width * 27 / 100, width - width * 46 / 100 - width * 27 / 100};
        for (int i = 0; i < 3; ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = names[i];
            column.cx = widths[i];
            ListView_InsertColumn(list, i, &column);
        }
        peerDialogInitialized = false;
        RefreshRemoteControls();
        return TRUE;
    }
    case WM_NOTIFY:
        if (!refreshingPeers && lParam &&
            reinterpret_cast<const NMHDR*>(lParam)->idFrom == IDC_REMOTE_PEER_LIST &&
            reinterpret_cast<const NMHDR*>(lParam)->code == LVN_ITEMCHANGED)
            UpdatePeerButtons(dialog);
        break;
    case WM_COMMAND: {
        const auto command = LOWORD(wParam);
        if (command == IDCANCEL) {
            if (!RemoteListening()) SaveRemoteDraft(dialog);
            DestroyWindow(dialog);
            return TRUE;
        }
        if (HIWORD(wParam) != BN_CLICKED) break;
        if (command == IDC_REMOTE_LISTEN_TOGGLE) {
            if (RemoteListening()) SetListeningMode(g_app.window, false);
            else if (ReadRemoteBind(dialog)) SetListeningMode(g_app.window, true);
            return TRUE;
        }
        const auto id = SelectedPeer(dialog);
        if (command == IDC_REMOTE_PEER_READ_ONLY) SetRemotePeerAccess(id, Access::ReadOnly);
        else if (command == IDC_REMOTE_PEER_READ_WRITE) SetRemotePeerAccess(id, Access::ReadWrite);
        else if (command == IDC_REMOTE_PEER_DISCONNECT) DisconnectRemotePeer(id);
        else break;
        RefreshRemoteControls();
        return TRUE;
    }
    case WM_CLOSE:
        if (!RemoteListening()) SaveRemoteDraft(dialog);
        DestroyWindow(dialog);
        return TRUE;
    case WM_NCDESTROY:
        if (peerDialog == dialog) { peerDialog = nullptr; renderedPeers = {}; peerDialogInitialized = false; }
        break;
    }
    return FALSE;
}
} // namespace

void RefreshRemoteControls()
{
    if (!g_app.remoteAction) return;
    const auto peers = ReadRemotePeers();
    size_t pending = 0;
    for (size_t i = 0; i < peers.count; ++i)
        if (peers.peers[i].access == Access::Pending) ++pending;
    const bool listening = RemoteListening();
    static bool previousListening = false;
    static size_t previousCount = Wire::kMaxPeers + 1, previousPending = 0;
    if (listening != previousListening || peers.count != previousCount || pending != previousPending) {
        previousListening = listening;
        previousCount = peers.count;
        previousPending = pending;
        wchar_t caption[48]{};
        if (!listening) wcscpy_s(caption, L"Not listening");
        else if (pending)
            swprintf_s(caption, L"Listening (%u+%u)", static_cast<unsigned>(peers.count - pending),
                static_cast<unsigned>(pending));
        else
            swprintf_s(caption, L"Listening (%u)", static_cast<unsigned>(peers.count));
        SetWindowTextW(g_app.remoteStatus, caption);
    }
    RefreshPeerDialog(peers, pending);
}

void HandleRemoteAction(HWND window)
{
    if (!peerDialog) {
        INITCOMMONCONTROLSEX controls{sizeof(INITCOMMONCONTROLSEX), ICC_LISTVIEW_CLASSES};
        if (!InitCommonControlsEx(&controls) ||
            !CreateDialogParamW(g_app.instance, MAKEINTRESOURCEW(IDD_REMOTE_PEERS),
                window, PeerManagementDialog, 0)) {
            MessageBoxW(window, L"Could not open Remote Management.", L"ReflexProbe Remote", MB_ICONWARNING);
            return;
        }
    }
    ShowWindow(peerDialog, SW_SHOW);
    SetForegroundWindow(peerDialog);
}

bool HandleRemotePeerNavigation(MSG& message)
{
    return peerDialog && (message.hwnd == peerDialog || IsChild(peerDialog, message.hwnd)) &&
        IsDialogMessageW(peerDialog, &message);
}

void StopListeningMode()
{
    StopRemoteListener();
    if (!g_app.process && g_app.window)
        KillTimer(g_app.window, kPollTimer);
    RefreshRemoteControls();
}

void SetListeningMode(HWND window, bool enabled)
{
    if (!enabled) {
        StopListeningMode();
        return;
    }

    int error = 0;
    if (!StartRemoteListener(remoteEndpoint, error)) {
        StopListeningMode();
        wchar_t line[160]{};
        swprintf_s(line, L"Could not start the configured listener (Winsock error %d).", error);
        MessageBoxW(peerDialog ? peerDialog : window, line, L"ReflexProbe Remote", MB_ICONWARNING);
        return;
    }
    if (!g_app.process && !SetTimer(window, kPollTimer, kPollIntervalMs, nullptr)) {
        StopListeningMode();
        MessageBoxW(peerDialog ? peerDialog : window, L"Could not start the listening timer.",
            L"ReflexProbe Remote", MB_ICONWARNING);
    }
    RefreshRemoteControls();
}
#endif

void CleanupTarget()
{
    if (g_app.watchArmed)
        CancelProcessWatch(false);

    if (g_app.shared) {
        UnmapViewOfFile(g_app.shared);
        g_app.shared = nullptr;
    }
    if (g_app.mapping) {
        CloseHandle(g_app.mapping);
        g_app.mapping = nullptr;
    }
    if (g_app.process) {
        CloseHandle(g_app.process);
        g_app.process = nullptr;
    }

    // Keep the existing 50 ms poll alive for an explicitly enabled listener.
    // Watch acquisition retains its independent 10 ms watch timer.
    if (g_app.window
#ifdef REFLEXPROBE_REMOTE
        && !RemoteListening()
#endif
        )
        KillTimer(g_app.window, kPollTimer);

    g_app.processId = 0;
    g_app.lastHookState = -1;
    g_app.lastFgHookBits = 0;
    g_app.wrappedFunctionBits = 0;
    UpdateWrappedInventoryLabel();
    g_app.lastPresentationHookBits = 0;
    g_app.lastEventSerial = 0;
    g_app.loggedInjectedBuild = false;
    g_app.rawUiBatchWarningShown = false;
    ResetLiveStateTracking();
    ResetCurrentEffectiveState();
    UpdateAcquisitionControls();
}

bool LaunchAndInject()
{
    if (g_app.process || g_app.watchArmed)
        return false;

    wchar_t gamePath[ReflexProbeProtocol::kPathChars]{};
    wchar_t arguments[4096]{};
    GetWindowTextW(g_app.gamePath, gamePath, static_cast<int>(_countof(gamePath)));
    GetWindowTextW(g_app.arguments, arguments, static_cast<int>(_countof(arguments)));

    if (!gamePath[0]) {
        MessageBoxW(g_app.window, L"Choose a game executable first.", L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    DWORD attributes = GetFileAttributesW(gamePath);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        MessageBoxW(g_app.window, L"The selected game executable does not exist.", L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    bool overrideEnabled = false;
    uint32_t overrideUs = 0;
    const bool forceBoostWhenOn = Button_GetCheck(g_app.forceBoost) == BST_CHECKED;
    const bool countReflexSleepCalls =
        Button_GetCheck(g_app.countReflexSleep) == BST_CHECKED;
    const bool probeReflex = ReflexProbingSelected();
    const bool probeDlssFg = FgProbingSelected();
    const bool probePresentation = PresentationProbingSelected();
    const FgPolicy fgPolicy = ReadFgPolicyFromUi();
    if (!probeReflex && !probeDlssFg && !probePresentation)
        return false;
    wchar_t error[512]{};
    if (probeReflex && !ParseOverrideFromUi(overrideEnabled, overrideUs, error, _countof(error))) {
        MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    if (g_app.captureMode == CaptureModeRawDebug) {
        if (!EnsureRawDebugBuffer()) {
            MessageBoxW(g_app.window,
                L"Could not allocate the bounded Raw debug capture buffer.",
                L"ReflexProbe", MB_ICONERROR);
            return false;
        }
        ResetRawDebugCapture();
    }
    ResetLiveStateTracking();

    wchar_t dllPath[MAX_PATH]{};
    if (!GetSiblingDllPath(dllPath, _countof(dllPath)) || GetFileAttributesW(dllPath) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_app.window,
            L"ReflexProbe64.dll was not found beside ReflexProbe.exe. Build both projects in the solution.",
            L"ReflexProbe", MB_ICONERROR);
        return false;
    }

    wchar_t workingDirectory[ReflexProbeProtocol::kPathChars]{};
    PathDirectory(gamePath, workingDirectory, _countof(workingDirectory));

    wchar_t commandLine[32768]{};
    if (arguments[0])
        swprintf_s(commandLine, L"\"%s\" %s", gamePath, arguments);
    else
        swprintf_s(commandLine, L"\"%s\"", gamePath);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};

    if (!CreateProcessW(gamePath, commandLine, nullptr, nullptr, FALSE, CREATE_SUSPENDED,
            nullptr, workingDirectory[0] ? workingDirectory : nullptr, &startup, &process)) {
        swprintf_s(error, L"CreateProcess failed (%lu).", GetLastError());
        MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONERROR);
        return false;
    }

    g_app.process = process.hProcess;
    g_app.processId = process.dwProcessId;

    BOOL targetIsWow64 = FALSE;
    if (IsWow64Process(process.hProcess, &targetIsWow64) && targetIsWow64) {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        MessageBoxW(g_app.window, L"ReflexProbe bootstrap supports x64 targets only.", L"ReflexProbe", MB_ICONERROR);
        CleanupTarget();
        return false;
    }

    if (!CreateSharedState(process.dwProcessId, gamePath,
            overrideEnabled, overrideUs, forceBoostWhenOn, countReflexSleepCalls,
            probeReflex, probeDlssFg, probePresentation, fgPolicy, error, _countof(error))) {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONERROR);
        CleanupTarget();
        return false;
    }

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    FARPROC loadLibrary = kernel32 ? GetProcAddress(kernel32, "LoadLibraryW") : nullptr;
    HMODULE owner = nullptr;
    wchar_t ownerName[MAX_PATH]{};
    uintptr_t remoteOwner = 0;
    bool resumed = false;

    const ULONGLONG ownerWaitStart = GetTickCount64();
    const bool ownerReady =
        loadLibrary &&
        GetLocalFunctionOwner(reinterpret_cast<void*>(loadLibrary),
            owner, ownerName, _countof(ownerName)) &&
        WaitForRemoteFunctionOwner(process.dwProcessId, ownerName, remoteOwner, 50);
    {
        wchar_t launchDiagnostic[224]{};
        swprintf_s(launchDiagnostic,
            L"Launch: remote LoadLibraryW owner %s after %llu ms; %s.",
            ownerReady ? L"found" : L"not found",
            static_cast<unsigned long long>(GetTickCount64() - ownerWaitStart),
            ownerReady ? L"target remains suspended during injection"
                       : L"resuming primary thread before injection");
        AppendStatusLine(launchDiagnostic);
    }
    if (!ownerReady) {
        ResumeThread(process.hThread);
        resumed = true;
    }

    if (!InjectDll(process.hProcess, process.dwProcessId, dllPath, true, error, _countof(error))) {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        MessageBoxW(g_app.window, error, L"ReflexProbe injection failed", MB_ICONERROR);
        CleanupTarget();
        return false;
    }

    if (!resumed)
        ResumeThread(process.hThread);
    CloseHandle(process.hThread);

    g_app.lastHookState = -1;
    g_app.lastFgHookBits = 0;
    g_app.lastPresentationHookBits = 0;
    g_app.lastEventSerial = 0;
    g_app.loggedInjectedBuild = false;
    g_app.rawUiBatchWarningShown = false;
    SetTimer(g_app.window, kPollTimer, kPollIntervalMs, nullptr);
    UpdateAcquisitionControls();

    wchar_t line[512]{};
    swprintf_s(line, L"Launched %s (PID %lu) and injected ReflexProbe64.dll.", PathFileName(gamePath), process.dwProcessId);
    AppendStatusLine(line);
    AppendStatusLine(probeReflex
        ? L"Reflex probing: enabled; supported Reflex functions can be wrapped."
        : L"Reflex probing: disabled; Reflex functions are passed through untouched.");
    AppendStatusLine(probeDlssFg
        ? (fgPolicy.wrapGetState
            ? L"DLSS FG probing: SetOptions and GetState intercepted."
            : L"DLSS FG probing: SetOptions intercepted; GetState pointer untouched.")
        : L"DLSS FG probing: disabled; FG functions are passed through untouched.");
    AppendStatusLine(probePresentation
        ? L"Presentation probing: DXGI Present/Present1 interception enabled; overrides independently optional."
        : L"Presentation probing: disabled.");
    LogInitialPresentationPolicy(probePresentation);
    if (probeDlssFg) {
        if (fgPolicy.traceInputs)
            AppendStatusLine(L"FG Input Tracing: enabled; Raw Debug shows individual calls, State Changes groups metadata.");
        else if (fgPolicy.syntheticInputs)
            AppendStatusLine(g_app.captureMode == CaptureModeBootstrapOnly
                ? L"FG Input Tracing: disabled; Synthetic FG Inputs status label remains active."
                : L"FG Input Tracing: disabled; only Synthetic FG Inputs operational transitions are reported.");
        else
            AppendStatusLine(L"FG Input Tracing: disabled.");
        AppendStatusLine(fgPolicy.syntheticInputs
            ? L"Synthetic FG Inputs: enabled (D3D12 frame-based and legacy-tag continuity; Reflex kept On after native activation; native activation required)."
            : L"Synthetic FG Inputs: disabled.");
        AppendStatusLine(fgPolicy.forceOnWhenAuto
            ? L"Initial FG Auto-to-On override: enabled."
            : L"Initial FG Auto-to-On override: disabled.");
        AppendStatusLine(!fgPolicy.overrideOffAfterSuccessfulOn
            ? L"Initial FG Off override: disabled."
            : fgPolicy.offOverrideAlways
                ? L"Initial FG Off override: Always (Off -> On, submitted frames unless separately overridden)."
                : L"Initial FG Off override: After success (last accepted On/Auto request per viewport).");
        if (fgPolicy.overrideMultiplier) {
            wchar_t multiplierLine[128]{};
            swprintf_s(multiplierLine,
                L"Initial FG multiplier override: %uX (next game SetOptions).",
                fgPolicy.multiplierFrames + 1);
            AppendStatusLine(multiplierLine);
        } else {
            AppendStatusLine(L"Initial FG multiplier override: disabled.");
        }
        AppendStatusLine(!fgPolicy.overrideMenu
            ? L"Initial FG menu-detection override: disabled."
            : (fgPolicy.menuDetectionOn
                ? L"Initial FG menu-detection override: On."
                : L"Initial FG menu-detection override: Off."));
        AppendStatusLine(!fgPolicy.overrideRetention
            ? L"Initial FG resource-retention override: disabled."
            : (fgPolicy.retainResourcesWhenOff
                ? L"Initial FG resource-retention override: On (VRAM retained while FG Off)."
                : L"Initial FG resource-retention override: Off."));
    }
    if (probeReflex && overrideEnabled && overrideUs) {
        swprintf_s(line, L"Initial override: %u us (%.3f FPS).", overrideUs,
            1000000.0 / static_cast<double>(overrideUs));
        AppendStatusLine(line);
    } else if (probeReflex && overrideEnabled) {
        AppendStatusLine(L"Initial override: 0 us (no explicit Reflex frame limit).");
    } else if (probeReflex) {
        AppendStatusLine(L"Initial frame-limit override: disabled.");
    }

    if (probeReflex && forceBoostWhenOn)
        AppendStatusLine(L"Initial Force Boost policy: enabled; plain Reflex On requests will be forwarded as On + Boost.");
    else if (probeReflex)
        AppendStatusLine(L"Initial Force Boost policy: disabled; Reflex mode requests pass through unchanged.");

    if (probeReflex)
        AppendStatusLine(countReflexSleepCalls
            ? L"Initial Reflex Sleep call counting: requested; interception availability depends on the detected backend."
            : L"Initial Reflex Sleep call counting: disabled; Reflex Sleep will remain untouched for this target.");

    if (g_app.captureMode == CaptureModeRawDebug)
        AppendStatusLine(L"Capture mode: Raw debug; bounded raw retention starts with this target.");
    else if (g_app.captureMode == CaptureModeBootstrapOnly)
        AppendStatusLine(L"Capture mode: Bootstrap Only; operational status and initialization diagnostics remain active.");
    else
        AppendStatusLine(L"Capture mode: State changes; identical Reflex and per-viewport FG calls are counted.");

    return true;
}

bool ReadTargetAndPolicyForExternalAcquisition(
    wchar_t* gamePath, size_t gamePathCount,
    bool& overrideEnabled, uint32_t& overrideUs, bool& forceBoostWhenOn,
    bool& countReflexSleepCalls, bool& probeReflex, bool& probeDlssFg,
    bool& probePresentation,
    FgPolicy& fgPolicy, wchar_t* error, size_t errorCount)
{
    if (!gamePath || !gamePathCount)
        return false;

    GetWindowTextW(g_app.gamePath, gamePath, static_cast<int>(gamePathCount));
    if (!gamePath[0]) {
        swprintf_s(error, errorCount, L"Choose a game executable first.");
        return false;
    }

    const DWORD attributes = GetFileAttributesW(gamePath);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        swprintf_s(error, errorCount, L"The selected game executable does not exist.");
        return false;
    }

    probeReflex = ReflexProbingSelected();
    probeDlssFg = FgProbingSelected();
    probePresentation = PresentationProbingSelected();
    fgPolicy = ReadFgPolicyFromUi();
    if (!probeReflex && !probeDlssFg && !probePresentation) {
        swprintf_s(error, errorCount, L"Enable at least one probe before acquisition.");
        return false;
    }
    forceBoostWhenOn = Button_GetCheck(g_app.forceBoost) == BST_CHECKED;
    countReflexSleepCalls =
        Button_GetCheck(g_app.countReflexSleep) == BST_CHECKED;
    if (!probeReflex) {
        overrideEnabled = false;
        overrideUs = 0;
        forceBoostWhenOn = false;
        countReflexSleepCalls = false;
        return true;
    }
    return ParseOverrideFromUi(overrideEnabled, overrideUs, error, errorCount);
}

bool ToggleWatchAndInject()
{
    if (g_app.watchArmed) {
        CancelProcessWatch(true);
        return true;
    }

    wchar_t gamePath[ReflexProbeProtocol::kPathChars]{};
    bool overrideEnabled = false;
    uint32_t overrideUs = 0;
    bool forceBoostWhenOn = false;
    bool countReflexSleepCalls = false;
    bool probeReflex = true;
    bool probeDlssFg = false;
    bool probePresentation = false;
    FgPolicy fgPolicy{};
    wchar_t error[512]{};

    if (!ReadTargetAndPolicyForExternalAcquisition(
            gamePath, _countof(gamePath), overrideEnabled, overrideUs, forceBoostWhenOn,
            countReflexSleepCalls, probeReflex, probeDlssFg, probePresentation, fgPolicy, error, _countof(error))) {
        MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    if (!ArmProcessWatch(gamePath, overrideEnabled, overrideUs, forceBoostWhenOn,
            countReflexSleepCalls, probeReflex, probeDlssFg, probePresentation, fgPolicy, error, _countof(error))) {
        MessageBoxW(g_app.window, error, L"ReflexProbe Watch + Inject", MB_ICONERROR);
        return false;
    }

    return true;
}

bool AttachToRunningTarget()
{
    wchar_t gamePath[ReflexProbeProtocol::kPathChars]{};
    bool overrideEnabled = false;
    uint32_t overrideUs = 0;
    bool forceBoostWhenOn = false;
    bool countReflexSleepCalls = false;
    bool probeReflex = true;
    bool probeDlssFg = false;
    bool probePresentation = false;
    FgPolicy fgPolicy{};
    wchar_t error[512]{};

    if (!ReadTargetAndPolicyForExternalAcquisition(
            gamePath, _countof(gamePath), overrideEnabled, overrideUs, forceBoostWhenOn,
            countReflexSleepCalls, probeReflex, probeDlssFg, probePresentation, fgPolicy, error, _countof(error))) {
        MessageBoxW(g_app.window, error, L"ReflexProbe", MB_ICONWARNING);
        return false;
    }

    if (!AttachRunningProcess(gamePath, overrideEnabled, overrideUs, forceBoostWhenOn,
            countReflexSleepCalls, probeReflex, probeDlssFg, probePresentation, fgPolicy, error, _countof(error))) {
        MessageBoxW(g_app.window, error, L"ReflexProbe Attach", MB_ICONERROR);
        return false;
    }

    return true;
}

void BrowseForGame()
{
    wchar_t path[ReflexProbeProtocol::kPathChars]{};
    GetWindowTextW(g_app.gamePath, path, static_cast<int>(_countof(path)));

    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_app.window;
    dialog.lpstrFilter = L"Windows executables (*.exe)\0*.exe\0All files (*.*)\0*.*\0\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(_countof(path));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;

    if (GetOpenFileNameW(&dialog)) {
        SetWindowTextW(g_app.gamePath, path);
        UpdateAcquisitionControls();
    }
}

// A checkbox painted over a group-box caption interrupts its border for the entire
// checkbox rectangle. Size the caption to its actual font/text instead of leaving
// a long blank section of border hidden by a fixed-width checkbox.
int MeasureGroupHeadingWidth(HWND checkbox)
{
    if (!checkbox)
        return 0;

    wchar_t label[128]{};
    GetWindowTextW(checkbox, label, static_cast<int>(_countof(label)));

    HDC dc = GetDC(checkbox);
    if (!dc)
        return 0;

    HFONT font = reinterpret_cast<HFONT>(SendMessageW(checkbox, WM_GETFONT, 0, 0));
    HGDIOBJ previous = nullptr;
    if (font)
        previous = SelectObject(dc, font);

    SIZE extent{};
    const BOOL measured = GetTextExtentPoint32W(
        dc, label, static_cast<int>(wcslen(label)), &extent);

    if (previous)
        SelectObject(dc, previous);
    ReleaseDC(checkbox, dc);

    if (!measured)
        return 0;

    // Checkbox glyph + text gap + a little trailing breathing room.
    return GetSystemMetrics(SM_CXMENUCHECK) + extent.cx + 12;
}

// The radio glyph is already accounted for by MeasureGroupHeadingWidth.
// Its heading-specific extra trailing gap is unnecessary in a packed row.
int MeasureCompactRadioWidth(HWND radio)
{
    const int width = MeasureGroupHeadingWidth(radio);
    return width > 8 ? width - 6 : 40;
}

// Decorative frames are siblings, not radio-button parents. Keep the existing
// WS_GROUP boundaries and native radio behavior unchanged.
int LayoutFramedRadioPair(HWND frame, HWND off, HWND on, int x, int y, int height)
{
    const int horizontalPadding = frame ? 4 : 0;
    const int verticalPadding = 2;
    const int offWidth = off ? MeasureCompactRadioWidth(off) : 0;
    const int onWidth = on ? MeasureCompactRadioWidth(on) : 0;
    const int width = offWidth + onWidth + 2 * horizontalPadding;

    if (frame)
        MoveWindow(frame, x, y - verticalPadding,
            width, height + 2 * verticalPadding, TRUE);
    if (off)
        MoveWindow(off, x + horizontalPadding, y, offWidth, height, TRUE);
    if (on)
        MoveWindow(on, x + horizontalPadding + offWidth, y, onWidth, height, TRUE);

    return width;
}

int MeasureInlineCheckboxWidth(HWND checkbox)
{
    const int width = MeasureGroupHeadingWidth(checkbox);
    return width > 10 ? width - 8 : 40;
}

int MeasurePlainLabelWidth(HWND label, const wchar_t* sample = nullptr)
{
    if (!label)
        return 0;

    wchar_t caption[128]{};
    if (!sample) {
        GetWindowTextW(label, caption, static_cast<int>(_countof(caption)));
        sample = caption;
    }
    HDC dc = GetDC(label);
    if (!dc)
        return 0;
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(label, WM_GETFONT, 0, 0));
    HGDIOBJ previous = font ? SelectObject(dc, font) : nullptr;
    SIZE extent{};
    const BOOL measured = GetTextExtentPoint32W(
        dc, sample, static_cast<int>(wcslen(sample)), &extent);
    if (previous)
        SelectObject(dc, previous);
    ReleaseDC(label, dc);
    return measured ? extent.cx + 2 : 80;
}

int StatusZoomWidth()
{
    const int measured = MeasurePlainLabelWidth(g_app.statusZoom, L"200%") +
        GetSystemMetrics(SM_CXVSCROLL) + 12;
    return measured > kMinStatusZoomWidth ? measured : kMinStatusZoomWidth;
}

int CaptureModeChoiceWidth()
{
    const int state = MeasurePlainLabelWidth(g_app.captureModeChoice, L"State Changes");
    const int bootstrap = MeasurePlainLabelWidth(g_app.captureModeChoice, L"Bootstrap Only");
    return (state > bootstrap ? state : bootstrap) + GetSystemMetrics(SM_CXVSCROLL) + 12;
}

int MinimumStatusHeaderWidth()
{
    if (!g_app.statusZoom || !g_app.wordWrap)
        return 0;
    return 2 * kMargin + MeasurePlainLabelWidth(g_app.statusLabel) +
        kPolicyGap + kInventoryWidth + kCaptureGap + StatusZoomWidth() +
        kCaptureGap + MeasurePlainLabelWidth(g_app.captureModeLabel) + 2 +
        CaptureModeChoiceWidth() + kCaptureGap +
        kClearWidth + kCaptureGap + MeasureInlineCheckboxWidth(g_app.wordWrap);
}

constexpr int kTopInputGap = 10;
#ifdef REFLEXPROBE_REMOTE
int RemoteStatusWidth()
{
    const int stopped = MeasurePlainLabelWidth(g_app.remoteStatus, L"Not listening");
    const int active = MeasurePlainLabelWidth(g_app.remoteStatus, L"Listening (8+4)");
    return stopped > active ? stopped : active;
}
int RemoteActionWidth()
{
    const int measured = MeasurePlainLabelWidth(g_app.remoteAction) + 18;
    return measured > kRemoteActionWidth ? measured : kRemoteActionWidth;
}
#endif
int TopArgumentsMinimumWidth()
{
    int width = MeasurePlainLabelWidth(g_app.argumentsLabel);
#ifdef REFLEXPROBE_REMOTE
    if (g_app.remoteAction) width += 3 * kTopInputGap + 2 + RemoteStatusWidth() + RemoteActionWidth();
#endif
    return width;
}
int MinimumTopHeaderWidth()
{
    return 2 * kMargin + kBrowseWidth + 2 * kTopInputGap +
        MeasurePlainLabelWidth(g_app.gameLabel) + TopArgumentsMinimumWidth();
}

void LayoutControls(int clientWidth, int clientHeight)
{
    if (clientWidth <= 0 || clientHeight <= 0)
        return;

    const int usableWidth = clientWidth - (kMargin * 2);

    // Reduce the former 35% arguments allocation by 15%, transferring the
    // saved width to the executable. At narrow widths reserve both captions.
    constexpr int inputGap = kTopInputGap;
    const int availableEditWidth = usableWidth - kBrowseWidth - 2 * inputGap;
    const int editWidth = availableEditWidth > 100 ? availableEditWidth : 100;
    const int argumentsLabelWidth = MeasurePlainLabelWidth(g_app.argumentsLabel);
    const int minimumArgumentsWidth = TopArgumentsMinimumWidth();
    int argumentsWidth = editWidth * 35 / 100;
    argumentsWidth = argumentsWidth * 85 / 100;
    if (argumentsWidth < minimumArgumentsWidth)
        argumentsWidth = minimumArgumentsWidth;
    const int gameCaptionWidth = MeasurePlainLabelWidth(g_app.gameLabel);
    const int minimumGameWidth = gameCaptionWidth > 50 ? gameCaptionWidth : 50;
    if (argumentsWidth > editWidth - minimumGameWidth)
        argumentsWidth = editWidth - minimumGameWidth;
    const int gameWidth = editWidth - argumentsWidth;
    const int browseX = kMargin + gameWidth + inputGap;
    const int argumentsX = browseX + kBrowseWidth + inputGap;
    const int gameLabelWidth = MeasurePlainLabelWidth(g_app.gameLabel);
    if (g_app.gameLabel)
        MoveWindow(g_app.gameLabel, kMargin, 12, gameLabelWidth, 20, TRUE);
    if (g_app.gamePath)
        MoveWindow(g_app.gamePath, kMargin, 34, gameWidth, 24, TRUE);
    if (g_app.browse)
        MoveWindow(g_app.browse, browseX, 33, kBrowseWidth, 26, TRUE);
    if (g_app.argumentsLabel)
        MoveWindow(g_app.argumentsLabel, argumentsX, 12, argumentsLabelWidth, 20, TRUE);
#ifdef REFLEXPROBE_REMOTE
    if (g_app.remoteAction) {
        const int actionWidth = RemoteActionWidth();
        const int statusWidth = RemoteStatusWidth();
        const int statusX = clientWidth - kMargin - statusWidth;
        const int actionX = statusX - inputGap - actionWidth;
        // Native pushbutton text sits three pixels below the adjacent
        // static captions at the original top-row position.
        MoveWindow(g_app.remoteAction, actionX, 7, actionWidth, 24, TRUE);
        MoveWindow(g_app.remoteStatus, statusX, 12, statusWidth, 20, TRUE);
        MoveWindow(g_app.remoteDivider, actionX - inputGap - 2, 12, 2, 18, TRUE);
    }
#endif
    if (g_app.arguments)
        MoveWindow(g_app.arguments, argumentsX, 34, argumentsWidth, 24, TRUE);

    // Pack the Reflex row using the same measured captions as the FG rows.
    // If a larger font leaves insufficient room, wrap the two policy checkboxes
    // rather than clipping them or increasing the established minimum width.
    const int reflexStartX = kMargin + 18;
    const int overrideWidth = MeasureInlineCheckboxWidth(g_app.overrideEnable);
    const int fpsLabelWidth = MeasurePlainLabelWidth(g_app.fpsLabel);
    const int boostWidth = MeasureInlineCheckboxWidth(g_app.forceBoost);
    const int sleepWidth = MeasureInlineCheckboxWidth(g_app.countReflexSleep);
    const int reflexRowWidth = overrideWidth + kOverrideRefreshWidth +
        kOverrideFpsWidth + fpsLabelWidth + boostWidth + sleepWidth +
        3 * kInlineGap + 2 * kPolicyGap;
    const bool wrapReflexPolicies =
        reflexStartX + reflexRowWidth > clientWidth - kMargin - 10;
    const int reflexExtraHeight = wrapReflexPolicies ? 28 : 0;

    if (g_app.reflexGroup)
        MoveWindow(g_app.reflexGroup, kMargin, kReflexGroupTop,
            usableWidth, kReflexGroupHeight + reflexExtraHeight, TRUE);
    if (g_app.reflexProbing)
        MoveWindow(g_app.reflexProbing, kMargin + 14, kReflexGroupTop - 9,
            MeasureGroupHeadingWidth(g_app.reflexProbing), 22, TRUE);

    int reflexX = reflexStartX;
    if (g_app.overrideEnable) {
        MoveWindow(g_app.overrideEnable, reflexX, kReflexGroupTop + 22, overrideWidth, 22, TRUE);
        reflexX += overrideWidth + kInlineGap;
    }
    if (g_app.overrideRefreshChoice) {
        MoveWindow(g_app.overrideRefreshChoice, reflexX, kReflexGroupTop + 20,
            kOverrideRefreshWidth, 220, TRUE);
        reflexX += kOverrideRefreshWidth + kInlineGap;
    }
    if (g_app.overrideFps) {
        MoveWindow(g_app.overrideFps, reflexX, kReflexGroupTop + 21, kOverrideFpsWidth, 24, TRUE);
        reflexX += kOverrideFpsWidth + kInlineGap;
    }
    if (g_app.fpsLabel) {
        MoveWindow(g_app.fpsLabel, reflexX, kReflexGroupTop + 24, fpsLabelWidth, 20, TRUE);
        reflexX += fpsLabelWidth + kPolicyGap;
    }
    const int reflexPolicyY = kReflexGroupTop + 22 + reflexExtraHeight;
    if (wrapReflexPolicies)
        reflexX = reflexStartX;
    if (g_app.forceBoost) {
        MoveWindow(g_app.forceBoost, reflexX, reflexPolicyY, boostWidth, 22, TRUE);
        reflexX += boostWidth + kPolicyGap;
    }
    if (g_app.countReflexSleep)
        MoveWindow(g_app.countReflexSleep, reflexX, reflexPolicyY, sleepWidth, 22, TRUE);

    if (g_app.fgGroup)
        MoveWindow(g_app.fgGroup, kMargin, kFgGroupTop + reflexExtraHeight,
            usableWidth, kFgGroupHeight, TRUE);
    if (g_app.fgProbing)
        MoveWindow(g_app.fgProbing, kMargin + 14, kFgGroupTop + reflexExtraHeight - 9,
            MeasureGroupHeadingWidth(g_app.fgProbing), 22, TRUE);

    // Compact one-line FG override layout, including both independent Off/On
    // radio groups. Text-derived widths reclaim the blank areas of fixed slots
    // at the minimum window size while still using the actual UI font.
    int fgX = kMargin + 18;
    const int fgRowY = kFgGroupTop + 22 + reflexExtraHeight;
    const int fgControlHeight = 22;
    const int fgGroupGap = 5;
    const int fgRadioGap = 1;
    if (g_app.fgForceAutoOn) {
        const int width = MeasureGroupHeadingWidth(g_app.fgForceAutoOn);
        MoveWindow(g_app.fgForceAutoOn, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgGroupGap;
    }
    if (g_app.fgMenuOverride) {
        const int width = MeasureGroupHeadingWidth(g_app.fgMenuOverride);
        MoveWindow(g_app.fgMenuOverride, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgRadioGap;
    }
    fgX += LayoutFramedRadioPair(g_app.fgMenuFrame, g_app.fgMenuOff,
        g_app.fgMenuOn, fgX, fgRowY, fgControlHeight) + fgGroupGap;
    if (g_app.fgRetentionOverride) {
        const int width = MeasureGroupHeadingWidth(g_app.fgRetentionOverride);
        MoveWindow(g_app.fgRetentionOverride, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgRadioGap;
    }
    LayoutFramedRadioPair(g_app.fgRetentionFrame, g_app.fgRetentionOff,
        g_app.fgRetentionOn, fgX, fgRowY, fgControlHeight);
    // Pack the second FG row by actual caption widths, just like the first.
    // The multiplier combo only contains 2X-6X; do not reserve room for
    // longer placeholder labels or stretch the row to align with the one above.
    int fgLowerX = kMargin + 18;
    const int fgLowerY = kFgGroupTop + 52 + reflexExtraHeight;
    const int fgMultiplierComboWidth = 56;
    const int fgOffModeComboWidth = 112;
    const int fgLowerGap = 3;
    if (g_app.fgMultiplierOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.fgMultiplierOverride);
        MoveWindow(g_app.fgMultiplierOverride, fgLowerX, fgLowerY,
            width, fgControlHeight, TRUE);
        fgLowerX += width + fgGroupGap;
    }
    if (g_app.fgMultiplierChoice) {
        MoveWindow(g_app.fgMultiplierChoice, fgLowerX, fgLowerY - 2,
            fgMultiplierComboWidth, 112, TRUE);
        fgLowerX += fgMultiplierComboWidth + fgLowerGap;
    }
    if (g_app.fgOverrideOffAfterOn) {
        const int width = MeasureInlineCheckboxWidth(g_app.fgOverrideOffAfterOn);
        MoveWindow(g_app.fgOverrideOffAfterOn, fgLowerX, fgLowerY,
            width, fgControlHeight, TRUE);
        fgLowerX += width + fgGroupGap;
    }
    if (g_app.fgOffModeChoice) {
        MoveWindow(g_app.fgOffModeChoice, fgLowerX, fgLowerY - 2,
            fgOffModeComboWidth, 90, TRUE);
        fgLowerX += fgOffModeComboWidth + fgLowerGap;
    }
    if (g_app.fgSyntheticInputs)
        MoveWindow(g_app.fgSyntheticInputs, fgLowerX, fgLowerY,
            MeasureInlineCheckboxWidth(g_app.fgSyntheticInputs), fgControlHeight, TRUE);

    // Keep intervention on the upper rows and observation on the third row.
    int fgThirdX = kMargin + 18;
    const int fgThirdY = kFgGroupTop + 82 + reflexExtraHeight;
    const HWND thirdRow[] = {g_app.fgGetState, g_app.fgInputTrace,
        g_app.fgDetailedDiagnosticsControl};
    for (HWND control : thirdRow) {
        if (!control) continue;
        const int width = MeasureInlineCheckboxWidth(control);
        MoveWindow(control, fgThirdX, fgThirdY, width, fgControlHeight, TRUE);
        fgThirdX += width + kPolicyGap;
    }

    if (g_app.presentationGroup)
        MoveWindow(g_app.presentationGroup, kMargin, kPresentationGroupTop + reflexExtraHeight,
            usableWidth, kPresentationGroupHeight, TRUE);
    if (g_app.presentationProbing)
        MoveWindow(g_app.presentationProbing, kMargin + 14, kPresentationGroupTop + reflexExtraHeight - 9,
            MeasureGroupHeadingWidth(g_app.presentationProbing), 22, TRUE);

    // Match the FG multiplier checkbox/dropdown and the gap before FG Off.
    int presentationX = kMargin + 18;
    const int presentationY = kPresentationGroupTop + reflexExtraHeight + 20;
    if (g_app.presentationSyncOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.presentationSyncOverride);
        MoveWindow(g_app.presentationSyncOverride, presentationX, presentationY, width, 22, TRUE);
        presentationX += width + fgGroupGap;
    }
    if (g_app.presentationSyncChoice) {
        MoveWindow(g_app.presentationSyncChoice, presentationX, presentationY - 2, 56, 124, TRUE);
        presentationX += 56 + fgLowerGap;
    }
    if (g_app.presentationTearingOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.presentationTearingOverride);
        MoveWindow(g_app.presentationTearingOverride, presentationX, presentationY, width, 22, TRUE);
        presentationX += width + fgRadioGap;
    }
    LayoutFramedRadioPair(g_app.presentationTearingFrame, g_app.presentationTearingOff,
        g_app.presentationTearingOn, presentationX, presentationY, 22);

    // Keep the acquisition area aligned with the capture controls below.
    const int wrapWidth = MeasureInlineCheckboxWidth(g_app.wordWrap);
    const int wrapX = clientWidth - kMargin - wrapWidth;
    const int clearX = wrapX - kCaptureGap - kClearWidth;
    const int captureWidth = CaptureModeChoiceWidth();
    const int labelWidth = MeasurePlainLabelWidth(g_app.captureModeLabel);
    const int captureX = clearX - kCaptureGap - captureWidth;
    const int captureLabelX = captureX - 2 - labelWidth;
    const int minAcquisitionWidth = 2 * kAcquisitionButtonWidth + kAcquisitionGap;
    const int rightColumnWidth = clientWidth - kMargin - captureLabelX;
    const int acquisitionWidth = rightColumnWidth >= minAcquisitionWidth
        ? rightColumnWidth : minAcquisitionWidth;
    const int leftButtonWidth = (acquisitionWidth - kAcquisitionGap) / 2;
    const int launchX = clientWidth - kMargin - acquisitionWidth + leftButtonWidth + kAcquisitionGap;
    const int buttonWidth = clientWidth - kMargin - launchX;
    const int runtimeY = kRuntimeTop + reflexExtraHeight;
    const int secondButtonY = runtimeY + kAcquisitionButtonHeight + kAcquisitionGap;
    if (g_app.launch)
        MoveWindow(g_app.launch, launchX, runtimeY, buttonWidth, kAcquisitionButtonHeight, TRUE);
    if (g_app.watch)
        MoveWindow(g_app.watch, launchX, secondButtonY, buttonWidth, kAcquisitionButtonHeight, TRUE);

    // Measure representative active captions; narrow windows use four rows.
    const int stateWidth = launchX - kMargin - kAcquisitionStatusGap;
    const int reflexWidth = MeasurePlainLabelWidth(g_app.currentState,
        L"Reflex: On + Boost | Limit: 1000000.000 FPS");
    const int fgWidth = MeasurePlainLabelWidth(g_app.fgState,
        L"DLSS FG: Dynamic | 6X | Menu detection: Off");
    const int presentWidth = MeasurePlainLabelWidth(g_app.presentState,
        L"Present: SyncInterval 4 | Allow Tearing: Off");
    const int syntheticWidth = MeasurePlainLabelWidth(g_app.syntheticState,
        L"Synthetic FG Inputs: Incompatible");
    const int leftMin = reflexWidth > fgWidth ? reflexWidth : fgWidth;
    const int rightMin = presentWidth > syntheticWidth ? presentWidth : syntheticWidth;
    constexpr int dividerGap = kPolicyGap;
    constexpr int dividerWidth = 2;
    const bool twoColumns = stateWidth >= leftMin + rightMin + 2 * dividerGap + dividerWidth;
    if (twoColumns) {
        // Keep related status fields together; spare width belongs between
        // the status block and the acquisition controls, not inside the block.
        const int leftWidth = leftMin;
        const int rightX = kMargin + leftWidth + 2 * dividerGap + dividerWidth;
        const int rightWidth = rightMin;
        constexpr int statusRowHeight = 16;
        const int firstY = runtimeY + (kAcquisitionButtonHeight - statusRowHeight) / 2;
        const int secondY = firstY + statusRowHeight;
        MoveWindow(g_app.currentState, kMargin, firstY, leftWidth, 16, TRUE);
        MoveWindow(g_app.fgState, kMargin, secondY, leftWidth, 16, TRUE);
        MoveWindow(g_app.presentState, rightX, firstY, rightWidth, 16, TRUE);
        MoveWindow(g_app.syntheticState, rightX, secondY, rightWidth, 16, TRUE);
        MoveWindow(g_app.stateDivider, kMargin + leftWidth + dividerGap,
            firstY, dividerWidth, 2 * statusRowHeight, TRUE);
        ShowWindow(g_app.stateDivider, SW_SHOWNA);
    } else {
        MoveWindow(g_app.currentState, kMargin, runtimeY, stateWidth, 16, TRUE);
        MoveWindow(g_app.fgState, kMargin, runtimeY + 16, stateWidth, 16, TRUE);
        MoveWindow(g_app.syntheticState, kMargin, runtimeY + 32, stateWidth, 16, TRUE);
        MoveWindow(g_app.presentState, kMargin, runtimeY + 48, stateWidth, 16, TRUE);
        ShowWindow(g_app.stateDivider, SW_HIDE);
    }

    // Reserve room for the longest count caption, independent of resize or
    // count changes. Keep the static heading and button visually separate.
    const int headingY = kStatusHeadingTop + reflexExtraHeight;
    const int headingWidth = MeasurePlainLabelWidth(g_app.statusLabel);
    const int inventoryX = kMargin + headingWidth + kPolicyGap;
    const int inventoryWidth = kInventoryWidth;
    const int zoomWidth = StatusZoomWidth();
    const int zoomX = inventoryX + inventoryWidth + kCaptureGap;
    if (g_app.statusLabel)
        MoveWindow(g_app.statusLabel, kMargin, headingY - 3, headingWidth, 24, TRUE);
    if (g_app.wrappedInventory)
        MoveWindow(g_app.wrappedInventory, inventoryX, headingY - 3,
            inventoryWidth, 24, TRUE);
    if (g_app.statusZoom) {
        const LRESULT rowHeight = SendMessageW(g_app.statusZoom, CB_GETITEMHEIGHT, 0, 0);
        const LRESULT selectionHeight = SendMessageW(g_app.statusZoom, CB_GETITEMHEIGHT,
            static_cast<WPARAM>(-1), 0);
        // Request all fourteen rows; the native list can scroll if screen
        // space is insufficient.
        const int dropHeight = rowHeight > 0 && selectionHeight > 0
            ? static_cast<int>(rowHeight * kStatusZoomCount + selectionHeight) + 12
            : 320;
        MoveWindow(g_app.statusZoom, zoomX, headingY - 3, zoomWidth, dropHeight, TRUE);
    }
    if (g_app.captureModeLabel)
        MoveWindow(g_app.captureModeLabel, captureLabelX, kStatusHeadingTop + reflexExtraHeight, labelWidth, 20, TRUE);
    if (g_app.captureModeChoice)
        MoveWindow(g_app.captureModeChoice, captureX, kStatusHeadingTop + reflexExtraHeight - 3, captureWidth, 120, TRUE);
    if (g_app.clearHistory)
        MoveWindow(g_app.clearHistory, clearX, kStatusHeadingTop + reflexExtraHeight - 3, kClearWidth, 24, TRUE);
    if (g_app.wordWrap)
        MoveWindow(g_app.wordWrap, wrapX, kStatusHeadingTop + reflexExtraHeight - 2, wrapWidth, 22, TRUE);

    if (g_app.status) {
        int statusHeight = clientHeight - kStatusTop - reflexExtraHeight - kMargin;
        if (statusHeight < 80)
            statusHeight = 80;
        MoveWindow(g_app.status, kMargin, kStatusTop + reflexExtraHeight, usableWidth > 50 ? usableWidth : 50, statusHeight, TRUE);
    }
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_CREATE: {
        HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        g_app.window = window;

        g_app.gameLabel = CreateWindowExW(0, L"STATIC", L"Game Executable",
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.gameLabel, font);

        g_app.gamePath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_GAME_PATH), g_app.instance, nullptr);
        SetChildFont(g_app.gamePath, font);
        g_app.gamePathOriginalProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(g_app.gamePath, GWLP_WNDPROC,
                reinterpret_cast<LONG_PTR>(&GamePathEditProc)));

        g_app.browse = CreateWindowExW(0, L"BUTTON", L"Browse...",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_BROWSE), g_app.instance, nullptr);
        SetChildFont(g_app.browse, font);

        g_app.argumentsLabel = CreateWindowExW(0, L"STATIC", L"Arguments",
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.argumentsLabel, font);

        g_app.arguments = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_ARGUMENTS), g_app.instance, nullptr);
        SetChildFont(g_app.arguments, font);

        // Independent acquisition-time feature switches in stacked native group boxes.
        // The checkbox sits over the upper border; the groups are created first for z-order.
        g_app.reflexGroup = CreateWindowExW(0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.reflexGroup, font);

        g_app.reflexProbing = CreateWindowExW(0, L"BUTTON", Ui::ReflexProbing.wide,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_REFLEX_PROBING),
            g_app.instance, nullptr);
        SetChildFont(g_app.reflexProbing, font);
        Button_SetCheck(g_app.reflexProbing, BST_CHECKED);

        g_app.fgGroup = CreateWindowExW(0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.fgGroup, font);

        g_app.fgProbing = CreateWindowExW(0, L"BUTTON", Ui::FgProbing.wide,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_PROBING),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgProbing, font);
        g_app.fgInputTrace = CreateWindowExW(0, L"BUTTON", Ui::InputTrace.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_INPUT_TRACE), g_app.instance, nullptr);
        SetChildFont(g_app.fgInputTrace, font);
        g_app.fgSyntheticInputs = CreateWindowExW(0, L"BUTTON", Ui::Synthetic.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_SYNTHETIC_INPUTS),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgSyntheticInputs, font);

        g_app.presentationGroup = CreateWindowExW(0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.presentationGroup, font);
        g_app.presentationProbing = CreateWindowExW(0, L"BUTTON",
            Ui::PresentationProbing.wide,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_PROBING),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationProbing, font);

        g_app.presentationSyncOverride = CreateWindowExW(0, L"BUTTON", Ui::SyncOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_SYNC_OVERRIDE),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationSyncOverride, font);
        g_app.presentationSyncChoice = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_SYNC_CHOICE),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationSyncChoice, font);
        for (const auto& caption : Ui::SyncIntervals)
            SendMessageW(g_app.presentationSyncChoice, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(caption.wide));
        SendMessageW(g_app.presentationSyncChoice, CB_SETCURSEL, 0, 0);

        g_app.presentationTearingOverride = CreateWindowExW(0, L"BUTTON",
            Ui::TearingOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_TEARING_OVERRIDE),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationTearingOverride, font);
        g_app.presentationTearingOff = CreateWindowExW(0, L"BUTTON", Ui::Off.wide,
            WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_TEARING_OFF),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationTearingOff, font);
        Button_SetCheck(g_app.presentationTearingOff, BST_CHECKED);
        g_app.presentationTearingOn = CreateWindowExW(0, L"BUTTON", Ui::On.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_PRESENTATION_TEARING_ON),
            g_app.instance, nullptr);
        SetChildFont(g_app.presentationTearingOn, font);

        g_app.fgForceAutoOn = CreateWindowExW(0, L"BUTTON",
            Ui::ForceAuto.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_FORCE_AUTO_ON),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgForceAutoOn, font);
        Button_SetCheck(g_app.fgForceAutoOn, BST_CHECKED);

        g_app.fgMultiplierOverride = CreateWindowExW(0, L"BUTTON",
            Ui::MultiplierOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_MULTIPLIER_OVERRIDE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgMultiplierOverride, font);

        g_app.fgMultiplierChoice = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_MULTIPLIER_CHOICE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgMultiplierChoice, font);
        for (const auto& caption : Ui::Multipliers)
            SendMessageW(g_app.fgMultiplierChoice, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(caption.wide));
        SendMessageW(g_app.fgMultiplierChoice, CB_SETCURSEL, 0, 0);

        g_app.fgOverrideOffAfterOn = CreateWindowExW(0, L"BUTTON",
            Ui::FgOffOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_OVERRIDE_OFF_AFTER_ON),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgOverrideOffAfterOn, font);
        Button_SetCheck(g_app.fgOverrideOffAfterOn, BST_CHECKED);

        g_app.fgOffModeChoice = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_OFF_MODE_CHOICE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgOffModeChoice, font);
        for (const auto& caption : Ui::FgOffModes)
            SendMessageW(g_app.fgOffModeChoice, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(caption.wide));
        SendMessageW(g_app.fgOffModeChoice, CB_SETCURSEL, 0, 0);

        g_app.fgMenuOverride = CreateWindowExW(0, L"BUTTON",
            Ui::MenuOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_MENU_OVERRIDE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgMenuOverride, font);
        Button_SetCheck(g_app.fgMenuOverride, BST_CHECKED);

        g_app.fgMenuOff = CreateWindowExW(0, L"BUTTON", Ui::Off.wide,
            WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_MENU_OFF),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgMenuOff, font);
        Button_SetCheck(g_app.fgMenuOff, BST_CHECKED);

        g_app.fgMenuOn = CreateWindowExW(0, L"BUTTON", Ui::On.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_MENU_ON),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgMenuOn, font);

        g_app.fgRetentionOverride = CreateWindowExW(0, L"BUTTON",
            Ui::RetentionOverride.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_RETENTION_OVERRIDE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgRetentionOverride, font);
        Button_SetCheck(g_app.fgRetentionOverride, BST_CHECKED);

        // Independent radio group: On is the default selection.
        // The override applies only when FG probing is enabled.
        g_app.fgRetentionOff = CreateWindowExW(0, L"BUTTON", Ui::Off.wide,
            WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_RETENTION_OFF),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgRetentionOff, font);

        g_app.fgRetentionOn = CreateWindowExW(0, L"BUTTON", Ui::On.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_RETENTION_ON),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgRetentionOn, font);
        Button_SetCheck(g_app.fgRetentionOn, BST_CHECKED);

        g_app.fgGetState = CreateWindowExW(0, L"BUTTON",
            Ui::GetState.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_GROUP,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FG_WRAP_GET_STATE),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgGetState, font);

        g_app.fgDetailedDiagnosticsControl = CreateWindowExW(0, L"BUTTON",
            Ui::Diagnostics.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window,
            reinterpret_cast<HMENU>(IDC_FG_DETAILED_DIAGNOSTICS),
            g_app.instance, nullptr);
        SetChildFont(g_app.fgDetailedDiagnosticsControl, font);

        g_app.overrideEnable = CreateWindowExW(0, L"BUTTON", Ui::ReflexLimit.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_OVERRIDE_ENABLE), g_app.instance, nullptr);
        SetChildFont(g_app.overrideEnable, font);
        Button_SetCheck(g_app.overrideEnable, BST_CHECKED);

        g_app.overrideRefreshChoice = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_OVERRIDE_REFRESH_CHOICE),
            g_app.instance, nullptr);
        SetChildFont(g_app.overrideRefreshChoice, font);

        g_app.overrideFps = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"158",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_OVERRIDE_FPS), g_app.instance, nullptr);
        SetChildFont(g_app.overrideFps, font);
        EnableWindow(g_app.overrideFps, FALSE);

        g_app.fpsLabel = CreateWindowExW(0, L"STATIC", Ui::Fps.wide,
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.fpsLabel, font);

        g_app.forceBoost = CreateWindowExW(0, L"BUTTON", Ui::ForceBoost.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_FORCE_BOOST), g_app.instance, nullptr);
        SetChildFont(g_app.forceBoost, font);
        Button_SetCheck(g_app.forceBoost, BST_CHECKED);

        g_app.countReflexSleep = CreateWindowExW(0, L"BUTTON", Ui::CountSleep.wide,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_COUNT_REFLEX_SLEEP), g_app.instance, nullptr);
        SetChildFont(g_app.countReflexSleep, font);

        g_app.launch = CreateWindowExW(0, L"BUTTON", L"Launch + Inject",
            WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_LAUNCH), g_app.instance, nullptr);
        SetChildFont(g_app.launch, font);

        g_app.watch = CreateWindowExW(0, L"BUTTON", L"Watch + Inject",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_WATCH), g_app.instance, nullptr);
        SetChildFont(g_app.watch, font);

        // Retain the implementation and protocol field, but make hotkeys
        // unavailable until a future configuration UI restores the feature.
        g_app.enableHotkeys = CreateWindowExW(0, L"BUTTON", Ui::Hotkeys.wide,
            WS_CHILD | WS_DISABLED | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_ENABLE_HOTKEYS),
            g_app.instance, nullptr);
        SetChildFont(g_app.enableHotkeys, font);
        Button_SetCheck(g_app.enableHotkeys, BST_UNCHECKED);

#ifdef REFLEXPROBE_REMOTE
        g_app.remoteDivider = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_ETCHEDVERT,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        g_app.remoteStatus = CreateWindowExW(0, L"STATIC", L"Not listening",
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.remoteStatus, font);
        g_app.remoteAction = CreateWindowExW(0, L"BUTTON", L"Remote Management",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_REMOTE_ACTION), g_app.instance, nullptr);
        SetChildFont(g_app.remoteAction, font);
        RefreshRemoteControls();
#endif

        g_app.currentState = CreateWindowExW(0, L"STATIC",
            L"Reflex: Unknown | Limit: Unknown",
            WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.currentState, font);

        g_app.fgState = CreateWindowExW(0, L"STATIC",
            L"DLSS FG: Probing disabled",
            WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.fgState, font);

        g_app.syntheticState = CreateWindowExW(0, L"STATIC", L"Synthetic FG Inputs: Disabled",
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.syntheticState, font);


        g_app.presentState = CreateWindowExW(0, L"STATIC",
            L"Present: Probing disabled",
            WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.presentState, font);

        g_app.stateDivider = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | SS_ETCHEDVERT, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);

        g_app.statusLabel = CreateWindowExW(0, L"STATIC", L"Status / API Requests",
            WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.statusLabel, font);

        g_app.wrappedInventory = CreateWindowExW(0, L"BUTTON", L"0 Functions Wrapped \x25BE",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_WRAPPED_INVENTORY), g_app.instance, nullptr);
        SetChildFont(g_app.wrappedInventory, font);

        g_app.statusZoom = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_STATUS_ZOOM), g_app.instance, nullptr);
        SetChildFont(g_app.statusZoom, font);
        for (int percent = kMinStatusZoom; percent <= kMaxStatusZoom; percent += kStatusZoomStep) {
            wchar_t caption[16]{};
            swprintf_s(caption, L"%d%%", percent);
            SendMessageW(g_app.statusZoom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(caption));
        }
        SendMessageW(g_app.statusZoom, CB_SETCURSEL,
            (g_app.statusZoomPercent - kMinStatusZoom) / kStatusZoomStep, 0);

        g_app.captureModeLabel = CreateWindowExW(0, L"STATIC", Ui::CaptureMode.wide,
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        SetChildFont(g_app.captureModeLabel, font);

        g_app.captureModeChoice = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_CAPTURE_MODE), g_app.instance, nullptr);
        SetChildFont(g_app.captureModeChoice, font);
        for (const auto& caption : Ui::CaptureModes)
            SendMessageW(g_app.captureModeChoice, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(caption.wide));
        SetCaptureSelection(CaptureModeStateChanges);

        g_app.clearHistory = CreateWindowExW(0, L"BUTTON", L"Clear",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_CLEAR_HISTORY), g_app.instance, nullptr);
        SetChildFont(g_app.clearHistory, font);

        g_app.wordWrap = CreateWindowExW(0, L"BUTTON", L"Word Wrap",
            WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTOCHECKBOX,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(IDC_WORD_WRAP), g_app.instance, nullptr);
        SetChildFont(g_app.wordWrap, font);
        Button_SetCheck(g_app.wordWrap, BST_CHECKED);

        // Native etched frames are created after the interactive controls so
        // they sit behind the radio buttons in sibling Z order. They are
        // disabled, have no control IDs or group/tab-stop styles, and draw
        // only a decorative border without accepting input.
        g_app.fgMenuFrame = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | SS_ETCHEDFRAME,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        g_app.fgRetentionFrame = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | SS_ETCHEDFRAME,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);
        g_app.presentationTearingFrame = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | SS_ETCHEDFRAME,
            0, 0, 0, 0, window, nullptr, g_app.instance, nullptr);

        InitializeStatusFont();
        if (HMENU menu = GetSystemMenu(window, FALSE)) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, IDM_STATUS_FONT_LICENSE, L"Go Mono license...");
        }
        RecreateStatusControl(true);
        ResetCurrentEffectiveState();

        RECT client{};
        GetClientRect(window, &client);
        LayoutControls(client.right - client.left, client.bottom - client.top);
        UpdateAcquisitionControls();

        g_app.capturingStartupDiagnostics = true;
        AppendStatusLine(L"ReflexProbe v" REFLEXPROBE_VERSION_WIDE
            L" bootstrap: Launch or Watch selected API probes.");
        AppendStatusLine(L"State values: game request -> forwarded value. State-change markers: + new state; - repeated calls for the preceding state.");
        AppendStatusLine(L"Reflex probing is ON by default; DLSS FG and Presentation probing are OFF. Presentation DXGI overrides are opt-in.");
        AppendStatusLine(L"Capture mode defaults to State changes. Raw debug retains at most 131072 calls in RAM. Bootstrap Only retains initialization and termination diagnostics, without runtime capture. ReflexProbe never writes capture data to disk.");
        LogBinaryIdentity();
        g_app.capturingStartupDiagnostics = false;
        // No idle 20 Hz wakeups; the timer starts on successful injection.
        return 0;
    }

    case WM_SIZE:
        LayoutControls(static_cast<int>(LOWORD(lParam)), static_cast<int>(HIWORD(lParam)));
        return 0;

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize.x = MinimumWindowTrackWidth(window);
        info->ptMinTrackSize.y = kMinimumWindowHeight;
        return 0;
    }

    case WM_COMMAND:
#ifdef REFLEXPROBE_REMOTE
        // Track presentation-only dropdown browsing without changing the
        // existing selection notifications or policy application paths.
        TrackControllerViewChoice(reinterpret_cast<HWND>(lParam), HIWORD(wParam));
#endif
        switch (LOWORD(wParam)) {
        case IDC_STATUS:
            if (HIWORD(wParam) == EN_MAXTEXT &&
                !g_app.statusLimitWarningShown) {
                // Normally the log rolls well before this happens. Report
                // the exceptional case without a modal dialog over the game.
                g_app.statusLimitWarningShown = true;
                UpdateWrappedInventoryLabel();
                OutputDebugStringW(
                    L"ReflexProbe: WARNING: status EDIT display limit reached; one or more lines may be truncated.\n");
            }
            return 0;
        case IDC_BROWSE:
            BrowseForGame();
            return 0;
        case IDC_GAME_PATH:
            if (HIWORD(wParam) == EN_KILLFOCUS)
                UpdateAcquisitionControls();
            return 0;
        case IDC_REFLEX_PROBING:
        case IDC_FG_PROBING:
        case IDC_PRESENTATION_PROBING:
            if (HIWORD(wParam) == BN_CLICKED)
                CommitProbeSelectionUiChange();
            return 0;
        case IDC_OVERRIDE_ENABLE:
            if (HIWORD(wParam) == BN_CLICKED)
                CommitReflexLimitUiChange(false, true);
            return 0;
        case IDC_OVERRIDE_REFRESH_CHOICE:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                CommitReflexLimitUiChange(true, true);
            return 0;
        case IDC_OVERRIDE_FPS:
            if (HIWORD(wParam) == EN_KILLFOCUS && !g_app.overrideRefreshHz &&
                Button_GetCheck(g_app.overrideEnable) == BST_CHECKED) {
                CommitReflexLimitUiChange(false, false);
            }
            return 0;
        case IDC_FORCE_BOOST:
            if (HIWORD(wParam) == BN_CLICKED)
                ApplyPolicyToShared(false, true);
            return 0;
        case IDC_COUNT_REFLEX_SLEEP:
        case IDC_FG_WRAP_GET_STATE:
        case IDC_FG_INPUT_TRACE:
            return 0;
        case IDC_FG_SYNTHETIC_INPUTS:
            if (HIWORD(wParam) == BN_CLICKED) {
                UpdateAcquisitionControls();
                UpdateSyntheticStatusLabel();
            }
            return 0;
        case IDC_WRAPPED_INVENTORY:
            if (HIWORD(wParam) == BN_CLICKED) {
                using namespace ReflexProbeProtocol;
                // Snapshot the same mask used by the heading. Popup is
                // read-only; disabled entries cannot invoke an API.
                HMENU menu = CreatePopupMenu();
                if (!menu) return 0;
                const LONG bits = g_app.wrappedFunctionBits;
                if (!bits)
                    AppendMenuW(menu, MF_STRING | MF_GRAYED, 1, L"No Functions Wrapped");
                for (uint32_t n = 0; n < WrappedFunctionCount; ++n) {
                    if (bits & WrappedFunctionBit(static_cast<WrappedFunction>(n)))
                        AppendMenuW(menu, MF_STRING | MF_GRAYED, n + 1, kWrappedFunctionNames[n]);
                }
                RECT bounds{};
                GetWindowRect(g_app.wrappedInventory, &bounds);
                TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON |
                    TPM_NONOTIFY | TPM_RETURNCMD, bounds.left, bounds.bottom, 0, window, nullptr);
                DestroyMenu(menu);
            }
            return 0;
        case IDC_FG_DETAILED_DIAGNOSTICS:
            if (HIWORD(wParam) == BN_CLICKED)
                SetFgDetailedDiagnostics(
                    Button_GetCheck(g_app.fgDetailedDiagnosticsControl) == BST_CHECKED);
            return 0;
        case IDC_PRESENTATION_SYNC_CHOICE:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                CommitPresentationUiChange(false);
            return 0;
        case IDC_PRESENTATION_SYNC_OVERRIDE:
        case IDC_PRESENTATION_TEARING_OVERRIDE:
        case IDC_PRESENTATION_TEARING_OFF:
        case IDC_PRESENTATION_TEARING_ON:
            if (HIWORD(wParam) == BN_CLICKED)
                CommitPresentationUiChange(true);
            return 0;
        case IDC_FG_MULTIPLIER_CHOICE:
        case IDC_FG_OFF_MODE_CHOICE:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                CommitFgUiChange(false);
            return 0;
        case IDC_FG_MULTIPLIER_OVERRIDE:
        case IDC_FG_OVERRIDE_OFF_AFTER_ON:
        case IDC_FG_FORCE_AUTO_ON:
        case IDC_FG_MENU_OVERRIDE:
        case IDC_FG_MENU_OFF:
        case IDC_FG_MENU_ON:
        case IDC_FG_RETENTION_OVERRIDE:
        case IDC_FG_RETENTION_OFF:
        case IDC_FG_RETENTION_ON:
            if (HIWORD(wParam) == BN_CLICKED)
                CommitFgUiChange(true);
            return 0;
        case IDC_LAUNCH:
            LaunchAndInject();
            return 0;
        case IDC_WATCH:
            ToggleWatchAndInject();
            return 0;
        case IDC_ENABLE_HOTKEYS:
            if (HIWORD(wParam) == BN_CLICKED && IsWindowEnabled(g_app.enableHotkeys))
                SetFgHotkeysEnabled(window, Button_GetCheck(g_app.enableHotkeys) == BST_CHECKED);
            return 0;
#ifdef REFLEXPROBE_REMOTE
        case IDC_REMOTE_ACTION:
            if (HIWORD(wParam) == BN_CLICKED)
                HandleRemoteAction(window);
            return 0;
#endif
        case IDC_CAPTURE_MODE:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                const LRESULT selected = SendMessageW(g_app.captureModeChoice, CB_GETCURSEL, 0, 0);
                if (selected >= CaptureModeStateChanges && selected <= CaptureModeBootstrapOnly)
                    SetCaptureMode(static_cast<CaptureMode>(selected));
            }
            return 0;
        case IDC_CLEAR_HISTORY:
            if (HIWORD(wParam) == BN_CLICKED)
                ClearCaptureHistory();
            return 0;
        case IDC_STATUS_ZOOM:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                ApplyStatusZoomSelection();
            return 0;
        case IDC_WORD_WRAP:
            if (HIWORD(wParam) == BN_CLICKED) {
                const bool wordWrap = Button_GetCheck(g_app.wordWrap) == BST_CHECKED;
                RecreateStatusControl(wordWrap);
            }
            return 0;
        }
        break;

    case WM_HOTKEY:
        if (wParam > kFgHotkeyBase && wParam <= kFgHotkeyBase + kFgHotkeyCount) {
            ApplyFgMultiplierHotkey(static_cast<int>(wParam - kFgHotkeyBase));
            return 0;
        }
        break;

    case WM_TIMER:
        if (wParam == kPollTimer) {
            PollSharedState();
#ifdef REFLEXPROBE_REMOTE
            if (RemoteListening()) {
                int error = 0;
                if (!PumpRemoteListener(error)) {
                    StopListeningMode();
                    wchar_t line[128]{};
                    swprintf_s(line, L"Listening Mode stopped: Winsock error %d.", error);
                    AppendStatusLine(line);
                }
                RefreshRemoteControls();
            }
#endif
            return 0;
        }
        if (wParam == kWatchTimer) {
            PollProcessWatch();
            return 0;
        }
        break;

    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0u) == IDM_STATUS_FONT_LICENSE) {
            ShowStatusFontLicense();
            return 0;
        }
        break;

    case WM_CLOSE: {
        // The modal dialog pumps messages; ignore nested close requests.
        static bool confirmingClose = false;
        if (confirmingClose)
            return 0;

        // A signaled process has already exited, even if the next poll
        // has not yet cleared the controller's handle.
        if (g_app.process && WaitForSingleObject(g_app.process, 0) != WAIT_OBJECT_0) {
            confirmingClose = true;
            const int answer = MessageBoxW(window,
                L"ReflexProbe is still attached to a running process. "
                L"Closing ReflexProbe may leave the target in an unstable state.\n\n"
                L"Close anyway?",
                L"ReflexProbe", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
            confirmingClose = false;
            if (answer != IDYES)
                return 0;
        }

        DestroyWindow(window);
        return 0;
    }

    case WM_DESTROY:
#ifdef REFLEXPROBE_REMOTE
        if (peerDialog) DestroyWindow(peerDialog);
        StopListeningMode();
#endif
        UnregisterFgHotkeys(window);
        KillTimer(window, kPollTimer);
        KillTimer(window, kWatchTimer);
        if (g_app.gamePath && g_app.gamePathOriginalProc) {
            SetWindowLongPtrW(g_app.gamePath, GWLP_WNDPROC,
                reinterpret_cast<LONG_PTR>(g_app.gamePathOriginalProc));
            g_app.gamePathOriginalProc = nullptr;
        }
        CleanupTarget();
        FreeRawDebugBuffer();
        FreeTextBuffer(g_app.startupDiagnostics);
        FreeTextBuffer(g_app.displayScratch);
        PostQuitMessage(0);
        return 0;

    case WM_NCDESTROY:
        // The child EDIT has been destroyed; it no longer references this font.
        ReleaseStatusFont();
        break;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

// Escape is a local controller shortcut, not a global hotkey. Defer to
// controls and native UI interactions which may need to consume Escape.
bool HandleControllerNavigation(HWND window, const MSG& message)
{
    if (message.message != WM_KEYDOWN ||
        (message.wParam != VK_TAB && message.wParam != VK_LEFT &&
         message.wParam != VK_RIGHT && message.wParam != VK_UP &&
         message.wParam != VK_DOWN) ||
        GetForegroundWindow() != window || !IsWindowEnabled(window) ||
        (GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000))
        return false;
    GUITHREADINFO gui{};
    gui.cbSize = sizeof(gui);
    if (!GetGUIThreadInfo(GetCurrentThreadId(), &gui) ||
        gui.hwndActive != window || gui.hwndCapture ||
        (gui.flags & (GUI_INMENUMODE | GUI_SYSTEMMENUMODE |
                      GUI_POPUPMENUMODE | GUI_INMOVESIZE)))
        return false;
    const HWND focus = gui.hwndFocus;
    if (!focus || message.hwnd != focus ||
        (focus != window && !IsChild(window, focus)))
        return false;

    const HWND radioPairs[][2] = {
        {g_app.fgMenuOff, g_app.fgMenuOn},
        {g_app.fgRetentionOff, g_app.fgRetentionOn},
        {g_app.presentationTearingOff, g_app.presentationTearingOn}
    };
    auto isRadio = [&](HWND child) {
        for (const auto& pair : radioPairs)
            if (child == pair[0] || child == pair[1]) return true;
        return false;
    };
    auto focusWithoutRadioClick = [&](HWND child) {
        // BS_AUTORADIOBUTTON may generate a click merely on receiving
        // focus. Tab navigation must not apply a policy change.
        if (isRadio(child))
            SendMessageW(child, BM_SETDONTCLICK, TRUE, 0);
        SetFocus(child);
        if (isRadio(child))
            SendMessageW(child, BM_SETDONTCLICK, FALSE, 0);
    };

    if (message.wParam != VK_TAB) {
        if (GetKeyState(VK_SHIFT) & 0x8000)
            return false;
        for (const auto& pair : radioPairs) {
            if (focus != pair[0] && focus != pair[1])
                continue;
            // A two-member radio group wraps in either direction.
            const HWND target = focus == pair[0] ? pair[1] : pair[0];
            if (target && IsWindowVisible(target) && IsWindowEnabled(target)) {
                focusWithoutRadioClick(target);
                if (Button_GetCheck(target) != BST_CHECKED)
                    SendMessageW(target, BM_CLICK, 0, 0);
            }
            return true;
        }
        return false;
    }

    // Preserve native navigation of an open dropdown.
    const HWND combos[] = {g_app.overrideRefreshChoice, g_app.fgMultiplierChoice,
        g_app.fgOffModeChoice, g_app.presentationSyncChoice,
        g_app.captureModeChoice, g_app.statusZoom};
    for (HWND combo : combos)
        if (combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0))
            return false;

    HWND stops[Ui::FieldCount + 16]{};
    size_t count = 0;
    auto add = [&](HWND child) { if (child) stops[count++] = child; };
    add(g_app.gamePath);
    add(g_app.browse);
    add(g_app.arguments);
#ifdef REFLEXPROBE_REMOTE
    add(g_app.remoteAction);
#endif
    // The native controller is stacked; the client is column-major.
    // Within each group both use exactly the same explicit field order.
    const size_t nativeGroups[] = {0, 3, 1};
    for (size_t index : nativeGroups) {
        const auto& group = Ui::Groups[index];
        for (size_t i = 0; i < group.count; ++i)
            add(GetDlgItem(window, kSettingControlIds[Ui::Index(group.fields[i])]));
    }
    add(g_app.launch);
    add(g_app.watch);
    add(g_app.wrappedInventory);
    add(g_app.statusZoom);
    add(g_app.captureModeChoice);
    add(g_app.clearHistory);
    add(g_app.wordWrap);
    add(g_app.status);
    if (!count) return false;
    size_t current = count;
    for (size_t i = 0; i < count; ++i) {
        if (stops[i] == focus || IsChild(stops[i], focus)) {
            current = i;
            break;
        }
    }
    const bool reverse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    size_t next = current == count ? (reverse ? 0 : count - 1) : current;
    for (size_t i = 0; i < count; ++i) {
        next = reverse ? (next + count - 1) % count : (next + 1) % count;
        const HWND child = stops[next];
        if (IsWindowVisible(child) && IsWindowEnabled(child) &&
            (!isRadio(child) || Button_GetCheck(child) == BST_CHECKED)) {
            focusWithoutRadioClick(child);
            return true;
        }
    }
    return false;
}

bool ShouldCloseOnEscape(HWND window, const MSG& message)
{
    if (message.message != WM_KEYDOWN || message.wParam != VK_ESCAPE ||
        (message.lParam & (1L << 30)) != 0) // Ignore auto-repeat.
        return false;
    if (GetForegroundWindow() != window || !IsWindowEnabled(window) ||
        (GetKeyState(VK_CONTROL) & 0x8000) ||
        (GetKeyState(VK_SHIFT) & 0x8000) ||
        (GetKeyState(VK_MENU) & 0x8000))
        return false;

    GUITHREADINFO gui{};
    gui.cbSize = sizeof(gui);
    if (!GetGUIThreadInfo(GetCurrentThreadId(), &gui) ||
        gui.hwndActive != window || gui.hwndCapture ||
        (gui.flags & (GUI_INMENUMODE | GUI_SYSTEMMENUMODE |
                      GUI_POPUPMENUMODE | GUI_INMOVESIZE)))
        return false;

    const HWND focus = gui.hwndFocus;
    if (!focus || message.hwnd != focus)
        return false;
    if (focus == window)
        return true;
    if (!IsChild(window, focus))
        return false;

    wchar_t className[64]{};
    if (!GetClassNameW(focus, className, static_cast<int>(_countof(className))))
        return false;
    const LONG_PTR style = GetWindowLongPtrW(focus, GWL_STYLE);
    if (_wcsicmp(className, L"EDIT") == 0)
        return (style & ES_READONLY) != 0; // Log only; never close during editing.
    if (_wcsicmp(className, L"COMBOBOX") == 0)
        return (style & CBS_DROPDOWNLIST) == CBS_DROPDOWNLIST &&
            !SendMessageW(focus, CB_GETDROPPEDSTATE, 0, 0);
    // Current non-editing controls. Unknown future controls keep Escape.
    return _wcsicmp(className, L"BUTTON") == 0 ||
           _wcsicmp(className, L"STATIC") == 0;
}

void CenterWindowOnChosenMonitor(HWND window)
{
    RECT windowRect{};
    if (!GetWindowRect(window, &windowRect))
        return;

    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!monitor)
        return;

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo))
        return;

    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int workWidth = monitorInfo.rcWork.right - monitorInfo.rcWork.left;
    const int workHeight = monitorInfo.rcWork.bottom - monitorInfo.rcWork.top;

    int x = monitorInfo.rcWork.left + (workWidth - width) / 2;
    int y = monitorInfo.rcWork.top + (workHeight - height) / 2;
    if (x < monitorInfo.rcWork.left)
        x = monitorInfo.rcWork.left;
    if (y < monitorInfo.rcWork.top)
        y = monitorInfo.rcWork.top;

    SetWindowPos(window, nullptr, x, y, 0, 0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

} // namespace ReflexProbeController

using namespace ReflexProbeController;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    g_app.instance = instance;

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = kWindowClass;
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    windowClass.hIcon = LoadIcon(nullptr, IDI_APPLICATION);

    if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return 1;

    HWND window = CreateWindowExW(0, kWindowClass, L"ReflexProbe - v" REFLEXPROBE_VERSION_WIDE,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1100, 750,
        nullptr, nullptr, instance, nullptr);
    if (!window)
        return 1;

    CenterWindowOnChosenMonitor(window);
    InitializeReflexLimitChoice(window);
    ShowWindow(window, showCommand);
    UpdateWindow(window);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
#ifdef REFLEXPROBE_REMOTE
        if (HandleRemotePeerNavigation(message)) continue;
#endif
        if (message.message == WM_MOUSEWHEEL &&
            HandleStatusZoomWheel(message.wParam, message.lParam))
            continue;
        if (HandleControllerNavigation(window, message))
            continue;
        if (ShouldCloseOnEscape(window, message)) {
            SendMessageW(window, WM_CLOSE, 0, 0);
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    return static_cast<int>(message.wParam);
}
