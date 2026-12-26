#pragma once

#include "../Common/ControlDescriptions.h"
#include "../Common/RemoteProtocol.h"
#include <algorithm>
#include <string>
#include <string_view>

namespace Rpr::Presentation {

namespace Ui = ReflexProbeUi;

// Native identities, logical control types and radio pairs are shared.
using Ui::RadioPair;
using Ui::RadioPairs;
using Ui::FindRadio;

constexpr bool DisplayField(Ui::Field field)
{
    return Ui::IsDisplayedField(field);
}
// Probe enablement is the group heading, not a second row inside it.
constexpr Ui::Field HeadingField(const Ui::Group& group)
{
    if (!group.count) return Ui::Field::Count;
    using F = Ui::Field;
    switch (group.fields[0]) {
    case F::ReflexProbing: case F::PresentationProbing: case F::FgProbing:
        return group.fields[0];
    default: return F::Count;
    }
}
constexpr Ui::Field HeadingAction(const Ui::Group& group)
{
    for (size_t i = 0; i < group.count; ++i)
        if (Ui::Kind(group.fields[i]) == Ui::ControlKind::Action) return group.fields[i];
    return Ui::Field::Count;
}
constexpr bool PanelRow(const Ui::Group& group, Ui::Field field)
{
    return DisplayField(field) && field != HeadingField(group) &&
        Ui::Kind(field) != Ui::ControlKind::Action && field != Ui::Field::SuppressSleep;
}
constexpr size_t RowCount(size_t panel)
{
    size_t count = 0;
    const auto& group = Ui::Groups[panel];
    for (size_t i = 0; i < group.count; ++i)
        if (PanelRow(group, group.fields[i])) ++count;
    return count;
}
inline const char* RadioValue(bool off, bool on)
{
    if (off && on) return "(invalid)";
    if (!off && !on) return "(none)";
    return off ? Ui::Off.text : Ui::On.text;
}
inline std::string RowName(Ui::Field field)
{
    const auto* pair = FindRadio(field);
    const auto& description = Ui::Describe(field);
    return std::string(pair || description.indent ? "    " : "") +
        (pair ? pair->caption : description.caption.text);
}
inline size_t NameColumns(size_t panel)
{
    // Common value alignment within each visual column, not across the
    // unrelated left and right columns.
    const size_t first = panel < 3 ? 0 : 3;
    const size_t end = panel < 3 ? 3 : Ui::GroupCount;
    size_t longest = 0;
    for (size_t g = first; g < end; ++g) {
        const auto& group = Ui::Groups[g];
        for (size_t i = 0; i < group.count; ++i)
            if (DisplayField(group.fields[i]))
                longest = std::max(longest, RowName(group.fields[i]).size());
    }
    return longest + 2;
}
inline std::string FormatRow(size_t panel, Ui::Field field,
    const std::string& value, ReflexProbeRemoteProtocol::Availability availability)
{
    std::string line = RowName(field);
    const auto width = NameColumns(panel);
    if (line.size() < width) line.append(width - line.size(), ' ');
    return line + value + ReflexProbeRemoteProtocol::AvailabilitySuffix(availability);
}

// A splitter may use spare space, but cannot make an otherwise complete
// configuration view scroll. On a genuinely small window, prioritize
// the configuration and allow its normal vertical scrolling fallback.
constexpr int MaximumOperationalHeight(int bodyHeight, int overhead,
    int completeConfigurationHeight, int minimum, int ceiling)
{
    return std::clamp(bodyHeight - overhead - completeConfigurationHeight,
        minimum, ceiling);
}

static_assert(HeadingField(Ui::Groups[0]) == Ui::Field::ReflexProbing &&
    HeadingField(Ui::Groups[1]) == Ui::Field::PresentationProbing &&
    HeadingField(Ui::Groups[2]) == Ui::Field::Count &&
    HeadingField(Ui::Groups[3]) == Ui::Field::FgProbing);
static_assert(RowCount(0) == 5 && RowCount(1) == 4 &&
    RowCount(2) == 1 && RowCount(3) == 14);

} // namespace Rpr::Presentation
