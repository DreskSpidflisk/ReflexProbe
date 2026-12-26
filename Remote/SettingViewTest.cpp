#include "SettingView.h"
#include <cstdlib>
#include <iostream>

namespace W = ReflexProbeRemoteProtocol;
namespace Ui = ReflexProbeUi;
using F = Ui::Field;
void Require(bool result)
{
    if (!result) { std::cerr << "RPR setting view test failed\n"; std::exit(1); }
}

int main()
{
    Rpr::Snapshot snapshot;
    snapshot.access = W::Access::ReadWrite;
    snapshot.refreshCount = 3;
    snapshot.refreshChoices[0] = 144;
    snapshot.refreshChoices[1] = 237;
    snapshot.refreshChoices[2] = 0;
    snapshot.choices[0] = {1, W::Availability::Available};
    const auto rates = Rpr::ChoicesFor(snapshot, F::Refresh);
    auto view = Rpr::ViewSetting(snapshot, F::Refresh, rates);
    Require(rates.size() == 3 && rates[1].value == 237 && rates[2].value == 0);
    Require(view.selected == 1 && view.text == "237 Hz");
    Require(Rpr::CanEditSetting(snapshot, view, true, false));
    Require(!Rpr::CanEditSetting(snapshot, view, false, false));
    Require(!Rpr::CanEditSetting(snapshot, view, true, true));
    snapshot.access = W::Access::ReadOnly;
    Require(!Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.access = W::Access::ReadWrite;
    snapshot.choices[0].index = -1;
    view = Rpr::ViewSetting(snapshot, F::Refresh, rates);
    Require(view.selected == -1 && view.text == "(none)");
    for (const auto& pair : Ui::RadioPairs) {
        auto& off = snapshot.checks[Ui::Index(pair.off)];
        auto& on = snapshot.checks[Ui::Index(pair.on)];
        const auto items = Rpr::ChoicesFor(snapshot, pair.off);
        Require(items.size() == 2 && items[0].value == 0 && items[1].value == 1);
        off = {true, W::Availability::Available};
        on = {false, W::Availability::Locked};
        view = Rpr::ViewSetting(snapshot, pair.off, items);
        Require(view.selected == 0 && view.text == "Off" && !Rpr::CanEditSetting(snapshot, view, true, false));
        off.checked = false; on.checked = true;
        on.availability = W::Availability::Available;
        view = Rpr::ViewSetting(snapshot, pair.off, items);
        Require(view.selected == 1 && Rpr::CanEditSetting(snapshot, view, true, false));
        off.checked = true;
        view = Rpr::ViewSetting(snapshot, pair.off, items);
        Require(view.selected == -1 && view.text == "(invalid)");
        off.checked = on.checked = false;
        Require(Rpr::ViewSetting(snapshot, pair.off, items).text == "(none)");
    }
    const auto multiplier = Rpr::ChoicesFor(snapshot, F::Multiplier);
    Require(multiplier.size() == 5 && multiplier.front().value == 2 && multiplier.back().value == 6);
    Require(Rpr::ChoicesFor(snapshot, F::FgOffMode).size() == 2);
    Require(Rpr::ChoicesFor(snapshot, F::SyncInterval).size() == 5);
    Require(Rpr::ChoicesFor(snapshot, F::CaptureMode).size() == 3);
    snapshot.texts[0] = "157.778";
    snapshot.fpsAvailability = W::Availability::Available;
    view = Rpr::ViewSetting(snapshot, F::Fps, {});
    Require(view.text == "157.778" && Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.checks[0] = {true, static_cast<W::Availability>(7)};
    view = Rpr::ViewSetting(snapshot, F::ReflexProbing, {});
    Require(view.selected == 1 && !Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.checks[Ui::CheckIndex(F::InputStatus)] = {true, W::Availability::Available};
    view = Rpr::ViewSetting(snapshot, F::InputStatus, {});
    Require(view.selected == 1 && Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.checks[Ui::CheckIndex(F::CountSleep)] = {false, W::Availability::Available};
    snapshot.checks[Ui::CheckIndex(F::SuppressSleep)] = {true, W::Availability::Available};
    Require(Rpr::ViewSetting(snapshot, F::CountSleep, {}).selected == 0);
    const auto sleep = Rpr::ViewSetting(snapshot, F::SuppressSleep, {});
    Require(sleep.selected == 1 && Rpr::CanEditSetting(snapshot, sleep, true, false));
    snapshot.access = W::Access::ReadOnly;
    Require(!Rpr::CanEditSetting(snapshot, sleep, true, false));
    snapshot.access = W::Access::ReadWrite;
    view = Rpr::ViewSetting(snapshot, F::ForceApplyReflex, {});
    Require(!Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.forceApplyReflexAvailable = true;
    view = Rpr::ViewSetting(snapshot, F::ForceApplyReflex, {});
    Require(view.text.empty() && view.selected == -1);
    Require(Rpr::SettingCaption(F::ForceApplyReflex, view, true) == "Force Apply");
    Require(Rpr::CanEditSetting(snapshot, view, true, false));
    Require(!Rpr::CanEditSetting(snapshot, view, false, false));
    Require(!Rpr::CanEditSetting(snapshot, view, true, true));
    snapshot.access = W::Access::ReadOnly;
    Require(!Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.access = W::Access::ReadWrite;
    Require(!Rpr::CanEditSetting(snapshot,
        Rpr::ViewSetting(snapshot, F::ForceApplyReflex, {}, false), true, false));
    snapshot.forceApplyReflexAvailable = false;
    view = Rpr::ViewSetting(snapshot, F::ForceApplyReflex, {});
    Require(!Rpr::CanEditSetting(snapshot, view, true, false));
    Require(Rpr::SettingCaption(F::ForceApplyReflex, view, true) == "Force Apply");
    snapshot.forceApplyFgAvailable = true;
    view = Rpr::ViewSetting(snapshot, F::ForceApplyFg, {});
    Require(Rpr::CanEditSetting(snapshot, view, true, false));
    Require(!Rpr::CanEditSetting(snapshot, view, false, false));
    Require(!Rpr::CanEditSetting(snapshot, view, true, true));
    Require(!Rpr::CanEditSetting(snapshot, Rpr::ViewSetting(snapshot, F::ForceApplyReflex, {}), true, false));
    Require(Rpr::SettingCaption(F::ForceApplyFg, view, true) == "Force Apply");
    snapshot.access = W::Access::ReadOnly;
    Require(!Rpr::CanEditSetting(snapshot, view, true, false));
    snapshot.access = W::Access::ReadWrite;
    Require(!Rpr::CanEditSetting(snapshot,
        Rpr::ViewSetting(snapshot, F::ForceApplyFg, {}, false), true, false));
    snapshot.forceApplyFgAvailable = false;
    Require(!Rpr::CanEditSetting(snapshot, Rpr::ViewSetting(snapshot, F::ForceApplyFg, {}), true, false));
    // Startup has no authoritative values or availability reasons, even
    // if the snapshot object contains populated fields. Static choices
    // remain known, whereas refresh choices require a received snapshot.
    for (size_t i = 0; i < Ui::FieldCount; ++i) {
        const auto field = static_cast<F>(i);
        if (!Ui::IsDisplayedField(field)) continue;
        const auto unknown = Rpr::ViewSetting(snapshot, field, Rpr::ChoicesFor(snapshot, field), false);
        Require(unknown.selected == -1 && unknown.text.empty());
        Require(!Rpr::CanEditSetting(snapshot, unknown, false, false));
        Require(Rpr::SettingCaption(field, unknown, false) == Rpr::Presentation::RowName(field));
    }
    const Rpr::Snapshot initial;
    Require(Rpr::ChoicesFor(initial, F::Refresh).empty());
    Require(Rpr::ChoicesFor(initial, F::Multiplier).size() == 5);
    Require(Rpr::SettingCaption(F::ReflexProbing,
        Rpr::ViewSetting(initial, F::ReflexProbing, {}), true).find("[unavailable]") != std::string::npos);
    Require(Rpr::ChoicesFor(snapshot, F::Hotkeys).empty());
    Require(Rpr::ViewSetting(snapshot, F::Hotkeys, {}).availability == W::Availability::Unavailable);
    Require(std::string(Rpr::SettingFailure(W::SettingOutcome::Denied)) == "Permission denied");
    Require(std::string(Rpr::SettingFailure(W::SettingOutcome::Accepted)).empty());
    std::cout << "RPR setting view tests passed\n";
}
