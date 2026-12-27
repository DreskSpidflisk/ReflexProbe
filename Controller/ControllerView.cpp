#include "ControllerInternal.h"
#include "ControllerView.h"

#include <windowsx.h>

namespace ReflexProbeController {
namespace {

#ifdef REFLEXPROBE_REMOTE
// Only one native dropdown can be open at a time. Preserve its last
// accepted selection while CB_GETCURSEL exposes a transient highlight.
HWND openChoice = nullptr;
int openChoiceSelection = -1;
#endif

Availability reasons[ReflexProbeUi::FieldCount]{};

Availability ReadAvailability(HWND control, ReflexProbeUi::Field field)
{
    if (!control) return Availability::Unavailable;
    if (IsWindowEnabled(control)) return Availability::Available;
    const auto recorded = reasons[ReflexProbeUi::Index(field)];
    return ReflexProbeRemoteProtocol::IsAvailable(recorded)
        ? Availability::Unavailable : recorded;
}

CheckboxView ReadCheckbox(HWND control, ReflexProbeUi::Field field)
{
    if (!control)
        return {};
    return { Button_GetCheck(control) == BST_CHECKED,
             ReadAvailability(control, field) };
}

ChoiceView ReadChoice(HWND control, ReflexProbeUi::Field field)
{
    if (!control)
        return {};
#ifdef REFLEXPROBE_REMOTE
    if (control == openChoice)
        return { openChoiceSelection, ReadAvailability(control, field) };
#endif
    return { static_cast<int>(SendMessageW(control, CB_GETCURSEL, 0, 0)),
             ReadAvailability(control, field) };
}

template <size_t N>
void ReadText(HWND control, wchar_t (&text)[N])
{
    if (control)
        GetWindowTextW(control, text, static_cast<int>(N));
}

} // namespace

#ifdef REFLEXPROBE_REMOTE
void RecordControllerViewChoice(HWND control)
{
    // Also used after a successful programmatic selection (FG hotkeys).
    if (control && control == openChoice)
        openChoiceSelection = static_cast<int>(SendMessageW(control, CB_GETCURSEL, 0, 0));
}

void TrackControllerViewChoice(HWND control, UINT notification)
{
    if (!control)
        return;
    if (notification == CBN_DROPDOWN) {
        if (control == g_app.overrideRefreshChoice ||
            control == g_app.fgMultiplierChoice ||
            control == g_app.fgOffModeChoice ||
            control == g_app.presentationSyncChoice ||
            control == g_app.captureModeChoice) {
            openChoice = control;
            RecordControllerViewChoice(control);
        }
    } else if (notification == CBN_CLOSEUP && control == openChoice) {
        openChoice = nullptr;
        openChoiceSelection = -1;
    } else if (notification == CBN_SELCHANGE) {
        RecordControllerViewChoice(control);
    }
}
#endif

void RecordControlAvailability(ReflexProbeUi::Field field, Availability reason)
{
    reasons[ReflexProbeUi::Index(field)] = reason;
}

Availability RecordedControlAvailability(ReflexProbeUi::Field field)
{
    return ReflexProbeUi::Index(field) < ReflexProbeUi::FieldCount
        ? reasons[ReflexProbeUi::Index(field)] : Availability::Unavailable;
}

ControllerView ReadControllerView()
{
    namespace Ui = ReflexProbeUi;
    ControllerView view{};
    view.acquisition = g_app.process ? AcquisitionView::Active
        : g_app.watchArmed ? AcquisitionView::Watching : AcquisitionView::Idle;

    view.reflexProbing = ReadCheckbox(g_app.reflexProbing, Ui::Field::ReflexProbing);
    view.overrideEnable = ReadCheckbox(g_app.overrideEnable, Ui::Field::ReflexLimit);
    view.forceBoost = ReadCheckbox(g_app.forceBoost, Ui::Field::ForceBoost);
    view.countReflexSleep = ReadCheckbox(g_app.countReflexSleep, Ui::Field::CountSleep);
    view.suppressReflexSleep = ReadCheckbox(g_app.suppressReflexSleep, Ui::Field::SuppressSleep);
    view.fgProbing = ReadCheckbox(g_app.fgProbing, Ui::Field::FgProbing);
    view.fgForceAutoOn = ReadCheckbox(g_app.fgForceAutoOn, Ui::Field::ForceAuto);
    view.fgMultiplierOverride = ReadCheckbox(g_app.fgMultiplierOverride, Ui::Field::MultiplierOverride);
    view.fgOverrideOff = ReadCheckbox(g_app.fgOverrideOffAfterOn, Ui::Field::FgOffOverride);
    view.fgMenuOverride = ReadCheckbox(g_app.fgMenuOverride, Ui::Field::MenuOverride);
    view.fgMenuOff = ReadCheckbox(g_app.fgMenuOff, Ui::Field::MenuOff);
    view.fgMenuOn = ReadCheckbox(g_app.fgMenuOn, Ui::Field::MenuOn);
    view.fgRetentionOverride = ReadCheckbox(g_app.fgRetentionOverride, Ui::Field::RetentionOverride);
    view.fgRetentionOff = ReadCheckbox(g_app.fgRetentionOff, Ui::Field::RetentionOff);
    view.fgRetentionOn = ReadCheckbox(g_app.fgRetentionOn, Ui::Field::RetentionOn);
    view.fgGetState = ReadCheckbox(g_app.fgGetState, Ui::Field::GetState);
    view.fgInputTrace = ReadCheckbox(g_app.fgInputTrace, Ui::Field::InputTrace);
    view.fgInputStatus = ReadCheckbox(g_app.fgInputStatus, Ui::Field::InputStatus);
    view.fgSyntheticInputs = ReadCheckbox(g_app.fgSyntheticInputs, Ui::Field::Synthetic);
    view.fgDetailedDiagnostics = ReadCheckbox(g_app.fgDetailedDiagnosticsControl, Ui::Field::Diagnostics);
    view.presentationProbing = ReadCheckbox(g_app.presentationProbing, Ui::Field::PresentationProbing);
    view.presentationSyncOverride = ReadCheckbox(g_app.presentationSyncOverride, Ui::Field::SyncOverride);
    view.presentationTearingOverride = ReadCheckbox(g_app.presentationTearingOverride, Ui::Field::TearingOverride);
    view.presentationTearingOff = ReadCheckbox(g_app.presentationTearingOff, Ui::Field::TearingOff);
    view.presentationTearingOn = ReadCheckbox(g_app.presentationTearingOn, Ui::Field::TearingOn);
    view.enableHotkeys = ReadCheckbox(g_app.enableHotkeys, Ui::Field::Hotkeys);
    view.overrideRefreshChoice = ReadChoice(g_app.overrideRefreshChoice, Ui::Field::Refresh);
    view.fgMultiplierChoice = {g_app.fgMultiplierSelection,
        ReadAvailability(g_app.fgMultiplierChoice, Ui::Field::Multiplier)};
    view.fgMultiplierMax = g_app.fgMultiplierMax;
    view.fgOffModeChoice = ReadChoice(g_app.fgOffModeChoice, Ui::Field::FgOffMode);
    view.presentationSyncChoice = ReadChoice(g_app.presentationSyncChoice, Ui::Field::SyncInterval);
    view.captureMode = ReadChoice(g_app.captureModeChoice, Ui::Field::CaptureMode);
    // Capture mode already has an authoritative committed value, including
    // when a requested mode fails validation or raw-buffer allocation.
    view.captureMode.index = static_cast<int>(g_app.captureMode);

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
    view.overrideFpsAvailability = ReadAvailability(g_app.overrideFps, Ui::Field::Fps);
    ReadText(g_app.overrideFps, view.overrideFps);
    ReadText(g_app.currentState, view.reflexLabel);
    ReadText(g_app.fgState, view.fgLabel);
    ReadText(g_app.presentState, view.presentLabel);
    ReadText(g_app.syntheticState, view.syntheticLabel);
    ReadText(g_app.wrappedInventory, view.wrappedLabel);
    view.wrappedFunctionBits = static_cast<uint32_t>(g_app.wrappedFunctionBits);
    view.forceApplyReflexAvailable = g_app.forceApplyReflex && IsWindowEnabled(g_app.forceApplyReflex);
    view.forceApplyFgAvailable = g_app.forceApplyFg && IsWindowEnabled(g_app.forceApplyFg);
    return view;
}

bool TryReadFgInputStatus(ReflexProbeFgInputStatus::Report& out)
{
    namespace Model = ReflexProbeFgInputStatus;
    Model::Report waiting{};
    if (!g_app.fgProbing || !g_app.fgInputStatus ||
        Button_GetCheck(g_app.fgProbing) != BST_CHECKED ||
        Button_GetCheck(g_app.fgInputStatus) != BST_CHECKED) {
        out = waiting;
        return true;
    }
    waiting.activity = Model::Activity::Waiting;
    if (!g_app.process || !g_app.shared || !g_app.shared->observeFgInputs) {
        out = waiting;
        return true;
    }
    auto* shared = g_app.shared;
    // Never wait for the game writer. A transient in-progress mutation
    // defers publication for this poll; actual dropped evidence invalidates
    // the report instead of presenting old data as current.
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const LONG before = InterlockedCompareExchange(&shared->fgInputStatusSequence, 0, 0);
        if (before & 1) continue;
        const Model::RawState raw = shared->fgInputStatus;
        MemoryBarrier();
        const LONG missed = InterlockedCompareExchange(&shared->fgInputStatusMissed, 0, 0);
        const LONG after = InterlockedCompareExchange(&shared->fgInputStatusSequence, 0, 0);
        if (before == after && !(after & 1) && !missed) {
            out = Model::Project(raw, GetTickCount64());
            return true;
        }
    }
    if (!InterlockedCompareExchange(&shared->fgInputStatusMissed, 0, 0)) return false;
    waiting.observationGap = 1;
    out = waiting;
    return true;
}

} // namespace ReflexProbeController
