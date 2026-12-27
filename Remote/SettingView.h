#pragma once

#include "Snapshot.h"
#include "Presentation.h"
#include <vector>

namespace Rpr {
namespace Ui = ReflexProbeUi;
namespace Wire = ReflexProbeRemoteProtocol;

// Projection of authoritative state, not a second policy engine.
struct SettingView {
    Wire::Availability availability = Wire::Availability::Unavailable;
    int selected = -1;
    std::string text;
};
struct SettingItem {
    std::string label;
    uint32_t value;
    bool enabled = true;
    bool operator==(const SettingItem& other) const
    {
        return value == other.value && label == other.label && enabled == other.enabled;
    }
};
using SettingItems = std::vector<SettingItem>;

inline SettingItems ChoicesFor(const Snapshot& snapshot, Ui::Field field)
{
    SettingItems items;
    using F = Ui::Field;
    if (Ui::Kind(field) == Ui::ControlKind::Radio) {
        return {{Ui::Off.text, 0}, {Ui::On.text, 1}};
    }
    const auto append = [&](const auto& captions, uint32_t first) {
        for (const auto& caption : captions)
            items.push_back({caption.text, first++});
    };
    switch (field) {
    case F::Refresh:
        for (size_t i = 0; i < snapshot.refreshCount && i < snapshot.refreshChoices.size(); ++i) {
            const auto hz = snapshot.refreshChoices[i];
            items.push_back({hz ? std::to_string(hz) + " Hz" : Ui::Custom.text, hz});
        }
        break;
    case F::Multiplier:
        append(Ui::Multipliers, 2);
        for (auto& item : items) item.enabled = item.value <= snapshot.fgMultiplierMax;
        break;
    case F::FgOffMode:
        append(Ui::FgOffModes, 0);
        if (Ui::EffectiveSyntheticFg(
                snapshot.checks[Ui::CheckIndex(F::ReflexProbing)].checked,
                snapshot.checks[Ui::CheckIndex(F::FgProbing)].checked,
                snapshot.checks[Ui::CheckIndex(F::Synthetic)].checked))
            items.pop_back();
        break;
    case F::SyncInterval: append(Ui::SyncIntervals, 0); break;
    case F::CaptureMode: append(Ui::CaptureModes, 0); break;
    default: break;
    }
    return items;
}

inline SettingView ViewSetting(const Snapshot& snapshot, Ui::Field field,
    const SettingItems& items, bool haveSnapshot = true)
{
    SettingView view;
    // No confirmed state is not the same as an unavailable setting.
    // Keep all values blank/unchecked until the first snapshot arrives.
    if (!haveSnapshot || !Ui::IsDisplayedField(field)) return view;
    const auto index = Ui::Index(field);
    if (Ui::Kind(field) == Ui::ControlKind::Action) {
        const bool available = field == Ui::Field::ForceApplyReflex
            ? snapshot.forceApplyReflexAvailable : snapshot.forceApplyFgAvailable;
        view.availability = available
            ? Wire::Availability::Available : Wire::Availability::Unavailable;
    } else if (const auto* pair = Ui::FindRadio(field)) {
        const auto& off = snapshot.checks[Ui::Index(pair->off)];
        const auto& on = snapshot.checks[Ui::Index(pair->on)];
        view.availability = Wire::CombineAvailability(off.availability, on.availability);
        if (off.checked != on.checked) view.selected = on.checked ? 1 : 0;
        view.text = Presentation::RadioValue(off.checked, on.checked);
    } else if (Ui::Kind(field) == Ui::ControlKind::Checkbox) {
        const auto& check = snapshot.checks[Ui::CheckIndex(field)];
        view.availability = check.availability;
        view.selected = check.checked ? 1 : 0;
        view.text = check.checked ? Ui::On.text : Ui::Off.text;
    } else if (field == Ui::Field::Fps) {
        view.availability = snapshot.fpsAvailability;
        view.text = snapshot.texts[0];
    } else {
        const auto& choice = snapshot.choices[index - Ui::LegacyCheckCount];
        view.availability = choice.availability;
        if (choice.index >= 0 && static_cast<size_t>(choice.index) < items.size()) {
            view.selected = choice.index;
            view.text = items[static_cast<size_t>(view.selected)].label;
        } else {
            view.text = "(none)";
        }
    }
    return view;
}
inline std::string SettingCaption(Ui::Field field, const SettingView& view, bool haveSnapshot)
{
    return Presentation::RowName(field) +
        (haveSnapshot && Ui::Kind(field) != Ui::ControlKind::Action ? Wire::AvailabilitySuffix(view.availability) : "");
}
inline bool CanEditSetting(const Snapshot& snapshot, const SettingView& view,
    bool connected, bool pending)
{
    return connected && !pending && snapshot.access == Wire::Access::ReadWrite &&
        Wire::IsAvailable(view.availability);
}
inline const char* SettingFailure(Wire::SettingOutcome outcome)
{
    using O = Wire::SettingOutcome;
    switch (outcome) {
    case O::Accepted: case O::Unchanged: return "";
    case O::Denied: return "Permission denied";
    case O::Unavailable: return "Setting unavailable";
    case O::Locked: return "Setting locked";
    case O::InvalidValue: return "Invalid value";
    default: return "Change failed";
    }
}

} // namespace Rpr
