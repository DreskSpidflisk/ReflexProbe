#pragma once

#include <stdint.h>
#include "../Common/ControlDescriptions.h"
#include "../Common/RemoteProtocol.h"
#include "../Common/FgInputStatus.h"

namespace ReflexProbeController {

using ReflexProbeRemoteProtocol::Availability;
void RecordControlAvailability(ReflexProbeUi::Field field, Availability reason);
Availability RecordedControlAvailability(ReflexProbeUi::Field field);

// A local, on-demand view of the controller, not a wire format. Values and
// availability reflect the existing controls, including temporarily forced
// checkbox states. No capture history or acquisition parameters are included.
struct CheckboxView {
    bool checked = false;
    Availability availability = Availability::Unavailable;
};

struct ChoiceView {
    int index = -1;
    Availability availability = Availability::Unavailable;
};

enum class AcquisitionView {
    Idle,
    Watching,
    Active
};

struct ControllerView {
    AcquisitionView acquisition = AcquisitionView::Idle;

    CheckboxView reflexProbing;
    CheckboxView overrideEnable;
    ChoiceView overrideRefreshChoice;
    uint32_t overrideRefreshHz = 0; // zero = Custom
    // Nine presets, one additional monitor refresh rate, and Custom.
    uint32_t refreshChoices[11]{};
    unsigned refreshChoiceCount = 0;
    Availability overrideFpsAvailability = Availability::Unavailable;
    wchar_t overrideFps[64]{}; // visible edit text, not necessarily committed
    CheckboxView forceBoost;
    CheckboxView countReflexSleep;
    CheckboxView suppressReflexSleep;

    CheckboxView fgProbing;
    CheckboxView fgForceAutoOn;
    CheckboxView fgMultiplierOverride;
    ChoiceView fgMultiplierChoice; // index 0 = 2X
    uint32_t fgMultiplierMax = 6; // per-item eligibility, independent of control availability
    CheckboxView fgOverrideOff;
    ChoiceView fgOffModeChoice; // After Success, Always
    CheckboxView fgMenuOverride;
    CheckboxView fgMenuOff;
    CheckboxView fgMenuOn;
    CheckboxView fgRetentionOverride;
    CheckboxView fgRetentionOff;
    CheckboxView fgRetentionOn;
    CheckboxView fgGetState;
    CheckboxView fgInputTrace;
    CheckboxView fgInputStatus;
    CheckboxView fgSyntheticInputs;
    CheckboxView fgDetailedDiagnostics;

    CheckboxView presentationProbing;
    CheckboxView presentationSyncOverride;
    ChoiceView presentationSyncChoice; // index = SyncInterval
    CheckboxView presentationTearingOverride;
    CheckboxView presentationTearingOff;
    CheckboxView presentationTearingOn;

    ChoiceView captureMode; // State Changes, Raw Debug, Bootstrap Only
    CheckboxView enableHotkeys; // local controller preference

    wchar_t reflexLabel[320]{};
    wchar_t fgLabel[320]{};
    wchar_t presentLabel[160]{};
    wchar_t syntheticLabel[160]{};
    wchar_t wrappedLabel[160]{};
    uint32_t wrappedFunctionBits = 0;
    bool forceApplyReflexAvailable = false;
    bool forceApplyFgAvailable = false;
};

// Call only on the controller thread, after the controls are initialized.
// Reading this view does not poll, change policy, or update any controls.
ControllerView ReadControllerView();
// On-demand, bounded read of independent DLL FG input state.
bool TryReadFgInputStatus(ReflexProbeFgInputStatus::Report& out);

} // namespace ReflexProbeController
