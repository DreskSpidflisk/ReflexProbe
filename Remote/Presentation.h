#pragma once

#include "../Common/ControlDescriptions.h"
#include "../Common/RemoteProtocol.h"
#include <algorithm>
#include <string>
#include <string_view>

namespace Rpr::Presentation {

namespace Ui = ReflexProbeUi;

// Keep native control identities and group order intact. The remote
// presentation coalesces each exclusive pair into a single logical row.
struct RadioPair {
    Ui::Field off, on;
    const char* caption;
};
inline constexpr RadioPair RadioPairs[] = {
    {Ui::Field::MenuOff, Ui::Field::MenuOn, "Menu Detection"},
    {Ui::Field::RetentionOff, Ui::Field::RetentionOn, "FG Resource Retention"},
    {Ui::Field::TearingOff, Ui::Field::TearingOn, "ALLOW_TEARING"}
};

constexpr const RadioPair* FindRadio(Ui::Field field)
{
    for (const auto& pair : RadioPairs)
        if (field == pair.off || field == pair.on) return &pair;
    return nullptr;
}
constexpr bool DisplayField(Ui::Field field)
{
    if (field == Ui::Field::Hotkeys) return false; // reserved wire slot; no current UI
    const auto* pair = FindRadio(field);
    return !pair || field == pair->off;
}
constexpr size_t RowCount(size_t panel)
{
    size_t count = 0;
    const auto& group = Ui::Groups[panel];
    for (size_t i = 0; i < group.count; ++i)
        if (DisplayField(group.fields[i])) ++count;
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

static_assert(RowCount(0) == 6 && RowCount(1) == 5 &&
    RowCount(2) == 1 && RowCount(3) == 14);

} // namespace Rpr::Presentation
