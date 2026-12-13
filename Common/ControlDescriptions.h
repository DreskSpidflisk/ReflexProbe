#pragma once

#include <cstddef>
#include <string_view>

namespace ReflexProbeUi {

// One ASCII source for Win32 wide and FLTK narrow captions. No OS dependency.
struct Caption { const char* text; const wchar_t* wide; };
#define RPR_CAPTION(value) Caption{value, L##value}
inline constexpr auto ReflexProbing = RPR_CAPTION("Enable Reflex Probing");
inline constexpr auto ReflexLimit = RPR_CAPTION("Override Reflex Frame Limit");
inline constexpr auto ForceBoost = RPR_CAPTION("Force Boost When Reflex On");
inline constexpr auto CountSleep = RPR_CAPTION("Count Reflex Sleep Calls");
inline constexpr auto FgProbing = RPR_CAPTION("Enable DLSS Frame Generation Probing");
inline constexpr auto ForceAuto = RPR_CAPTION("Force Auto to On");
inline constexpr auto MultiplierOverride = RPR_CAPTION("Override FG Multiplier");
inline constexpr auto FgOffOverride = RPR_CAPTION("Override FG Off");
inline constexpr auto MenuOverride = RPR_CAPTION("Override Menu Detection");
inline constexpr auto RetentionOverride = RPR_CAPTION("Override FG Resource Retention");
inline constexpr auto GetState = RPR_CAPTION("Intercept FG GetState Calls");
inline constexpr auto InputTrace = RPR_CAPTION("FG Input Tracing");
inline constexpr auto Synthetic = RPR_CAPTION("Synthetic FG Inputs");
inline constexpr auto Diagnostics = RPR_CAPTION("Detailed FG Diagnostics");
inline constexpr auto PresentationProbing = RPR_CAPTION("Enable Presentation Probing (DXGI)");
inline constexpr auto SyncOverride = RPR_CAPTION("Override SyncInterval");
inline constexpr auto TearingOverride = RPR_CAPTION("Override ALLOW_TEARING");
inline constexpr auto Hotkeys = RPR_CAPTION("Enable Hotkeys");
inline constexpr auto Refresh = RPR_CAPTION("Refresh preset");
inline constexpr auto Multiplier = RPR_CAPTION("FG multiplier");
inline constexpr auto FgOffMode = RPR_CAPTION("FG Off mode");
inline constexpr auto SyncInterval = RPR_CAPTION("SyncInterval");
inline constexpr auto CaptureMode = RPR_CAPTION("Capture Mode:");
inline constexpr auto Fps = RPR_CAPTION("FPS");
inline constexpr auto Off = RPR_CAPTION("Off");
inline constexpr auto On = RPR_CAPTION("On");
inline constexpr auto Custom = RPR_CAPTION("Custom");
inline constexpr Caption Multipliers[] = { RPR_CAPTION("2X"), RPR_CAPTION("3X"), RPR_CAPTION("4X"), RPR_CAPTION("5X"), RPR_CAPTION("6X") };
inline constexpr Caption FgOffModes[] = { RPR_CAPTION("After Success"), RPR_CAPTION("Always") };
inline constexpr Caption SyncIntervals[] = { RPR_CAPTION("0"), RPR_CAPTION("1"), RPR_CAPTION("2"), RPR_CAPTION("3"), RPR_CAPTION("4") };
inline constexpr Caption CaptureModes[] = { RPR_CAPTION("State Changes"), RPR_CAPTION("Raw Debug"), RPR_CAPTION("Bootstrap Only") };
#undef RPR_CAPTION

// Stable presentation identity: first 24 = v1 checks, next 5 = choices,
// last = FPS edit. These identities do not determine visual order.
enum class Field : std::size_t {
    ReflexProbing = 0,
    ReflexLimit = 1,
    ForceBoost = 2,
    CountSleep = 3,
    FgProbing = 4,
    ForceAuto = 5,
    MultiplierOverride = 6,
    FgOffOverride = 7,
    MenuOverride = 8,
    MenuOff = 9,
    MenuOn = 10,
    RetentionOverride = 11,
    RetentionOff = 12,
    RetentionOn = 13,
    GetState = 14,
    InputTrace = 15,
    Synthetic = 16,
    Diagnostics = 17,
    PresentationProbing = 18,
    SyncOverride = 19,
    TearingOverride = 20,
    TearingOff = 21,
    TearingOn = 22,
    Hotkeys = 23,
    Refresh = 24,
    Multiplier = 25,
    FgOffMode = 26,
    SyncInterval = 27,
    CaptureMode = 28,
    Fps = 29,
    Count = 30
};
inline constexpr std::size_t CheckCount = 24, ChoiceCount = 5;
inline constexpr std::size_t FieldCount = static_cast<std::size_t>(Field::Count);
constexpr std::size_t Index(Field field) { return static_cast<std::size_t>(field); }

struct Description { Caption caption; bool radio; bool indent; };
inline constexpr Description Descriptions[] = {
    { ReflexProbing, false, false },
    { ReflexLimit, false, false },
    { ForceBoost, false, false },
    { CountSleep, false, false },
    { FgProbing, false, false },
    { ForceAuto, false, false },
    { MultiplierOverride, false, false },
    { FgOffOverride, false, false },
    { MenuOverride, false, false },
    { Off, true, true },
    { On, true, true },
    { RetentionOverride, false, false },
    { Off, true, true },
    { On, true, true },
    { GetState, false, false },
    { InputTrace, false, false },
    { Synthetic, false, false },
    { Diagnostics, false, false },
    { PresentationProbing, false, false },
    { SyncOverride, false, false },
    { TearingOverride, false, false },
    { Off, true, true },
    { On, true, true },
    { Hotkeys, false, false },
    { Refresh, false, true },
    { Multiplier, false, true },
    { FgOffMode, false, true },
    { SyncInterval, false, true },
    { CaptureMode, false, false },
    { Fps, false, true },
};
constexpr const Description& Describe(Field field) { return Descriptions[Index(field)]; }

inline constexpr Field ReflexFields[] = {
    Field::ReflexProbing, Field::ReflexLimit, Field::Refresh, Field::Fps, Field::ForceBoost, Field::CountSleep
};

inline constexpr Field PresentationFields[] = {
    Field::PresentationProbing, Field::SyncOverride, Field::SyncInterval, Field::TearingOverride, Field::TearingOff, Field::TearingOn
};

inline constexpr Field ControllerFields[] = {
    Field::CaptureMode, Field::Hotkeys
};

inline constexpr Field FrameGenerationFields[] = {
    Field::FgProbing, Field::ForceAuto, Field::MenuOverride, Field::MenuOff, Field::MenuOn, Field::RetentionOverride, Field::RetentionOff, Field::RetentionOn, Field::MultiplierOverride, Field::Multiplier, Field::FgOffOverride, Field::FgOffMode, Field::Synthetic, Field::GetState, Field::InputTrace, Field::Diagnostics
};
struct Group { const char* title; const Field* fields; std::size_t count; };
template <std::size_t N>
constexpr Group MakeGroup(const char* title, const Field (&fields)[N])
{
    return {title, fields, N};
}
// Client tab/creation order: down the left column, then down the right.
inline constexpr Group Groups[] = {
    MakeGroup("NVIDIA Reflex", ReflexFields),
    MakeGroup("DXGI Presentation", PresentationFields),
    MakeGroup("Controller (server)", ControllerFields),
    MakeGroup("DLSS Frame Generation", FrameGenerationFields),
};
inline constexpr std::size_t GroupCount = sizeof(Groups) / sizeof(Groups[0]);

constexpr bool ValidPresentation()
{
    bool seen[FieldCount]{};
    for (const auto& group : Groups) {
        for (std::size_t i = 0; i < group.count; ++i) {
            const auto id = Index(group.fields[i]);
            if (id >= FieldCount || seen[id]) return false;
            seen[id] = true;
        }
    }
    for (bool value : seen) if (!value) return false;
    return true;
}
constexpr std::size_t NameColumns()
{
    std::size_t longest = 0;
    for (const auto& description : Descriptions) {
        const auto length = std::string_view(description.caption.text).size() + (description.indent ? 4u : 0u);
        if (length > longest) longest = length;
    }
    return longest + 2;
}
static_assert(sizeof(Descriptions) / sizeof(Descriptions[0]) == FieldCount);
static_assert(ValidPresentation(), "Every field must appear in exactly one panel");

} // namespace ReflexProbeUi
