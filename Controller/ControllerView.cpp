#include "ControllerInternal.h"
#include "ControllerView.h"

#include <windowsx.h>

namespace ReflexProbeController {
namespace {

CheckboxView ReadCheckbox(HWND control)
{
    if (!control)
        return {};
    return { Button_GetCheck(control) == BST_CHECKED,
             IsWindowEnabled(control) != FALSE };
}

ChoiceView ReadChoice(HWND control)
{
    if (!control)
        return {};
    return { static_cast<int>(SendMessageW(control, CB_GETCURSEL, 0, 0)),
             IsWindowEnabled(control) != FALSE };
}

template <size_t N>
void ReadText(HWND control, wchar_t (&text)[N])
{
    if (control)
        GetWindowTextW(control, text, static_cast<int>(N));
}

} // namespace

ControllerView ReadControllerView()
{
    ControllerView view{};
    view.acquisition = g_app.process ? AcquisitionView::Active
        : g_app.watchArmed ? AcquisitionView::Watching : AcquisitionView::Idle;

    view.reflexProbing = ReadCheckbox(g_app.reflexProbing);
    view.overrideEnable = ReadCheckbox(g_app.overrideEnable);
    view.forceBoost = ReadCheckbox(g_app.forceBoost);
    view.countReflexSleep = ReadCheckbox(g_app.countReflexSleep);
    view.fgProbing = ReadCheckbox(g_app.fgProbing);
    view.fgForceAutoOn = ReadCheckbox(g_app.fgForceAutoOn);
    view.fgMultiplierOverride = ReadCheckbox(g_app.fgMultiplierOverride);
    view.fgOverrideOff = ReadCheckbox(g_app.fgOverrideOffAfterOn);
    view.fgMenuOverride = ReadCheckbox(g_app.fgMenuOverride);
    view.fgMenuOff = ReadCheckbox(g_app.fgMenuOff);
    view.fgMenuOn = ReadCheckbox(g_app.fgMenuOn);
    view.fgRetentionOverride = ReadCheckbox(g_app.fgRetentionOverride);
    view.fgRetentionOff = ReadCheckbox(g_app.fgRetentionOff);
    view.fgRetentionOn = ReadCheckbox(g_app.fgRetentionOn);
    view.fgGetState = ReadCheckbox(g_app.fgGetState);
    view.fgInputTrace = ReadCheckbox(g_app.fgInputTrace);
    view.fgSyntheticInputs = ReadCheckbox(g_app.fgSyntheticInputs);
    view.fgDetailedDiagnostics = ReadCheckbox(g_app.fgDetailedDiagnosticsControl);
    view.presentationProbing = ReadCheckbox(g_app.presentationProbing);
    view.presentationSyncOverride = ReadCheckbox(g_app.presentationSyncOverride);
    view.presentationTearingOverride = ReadCheckbox(g_app.presentationTearingOverride);
    view.presentationTearingOff = ReadCheckbox(g_app.presentationTearingOff);
    view.presentationTearingOn = ReadCheckbox(g_app.presentationTearingOn);
    view.enableHotkeys = ReadCheckbox(g_app.enableHotkeys);
    view.overrideRefreshChoice = ReadChoice(g_app.overrideRefreshChoice);
    view.fgMultiplierChoice = ReadChoice(g_app.fgMultiplierChoice);
    view.fgOffModeChoice = ReadChoice(g_app.fgOffModeChoice);
    view.presentationSyncChoice = ReadChoice(g_app.presentationSyncChoice);
    view.captureMode = ReadChoice(g_app.captureModeChoice);

    view.overrideRefreshHz = g_app.overrideRefreshHz;
    if (g_app.overrideRefreshChoice) {
        const LRESULT count = SendMessageW(g_app.overrideRefreshChoice, CB_GETCOUNT, 0, 0);
        for (LRESULT i = 0; i < count &&
                view.refreshChoiceCount < _countof(view.refreshChoices); ++i) {
            const LRESULT data = SendMessageW(g_app.overrideRefreshChoice, CB_GETITEMDATA, i, 0);
            if (data == CB_ERR)
                break;
            view.refreshChoices[view.refreshChoiceCount++] = static_cast<uint32_t>(data);
        }
    }
    view.overrideFpsAvailable = g_app.overrideFps && IsWindowEnabled(g_app.overrideFps);
    ReadText(g_app.overrideFps, view.overrideFps);
    ReadText(g_app.currentState, view.reflexLabel);
    ReadText(g_app.fgState, view.fgLabel);
    ReadText(g_app.presentState, view.presentLabel);
    ReadText(g_app.syntheticState, view.syntheticLabel);
    ReadText(g_app.wrappedInventory, view.wrappedLabel);
    return view;
}

} // namespace ReflexProbeController
