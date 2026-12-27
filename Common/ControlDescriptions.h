#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ReflexProbeUi {

// One ASCII source for Win32 wide and FLTK narrow captions. No OS dependency.
struct Caption { const char* text; const wchar_t* wide; };
#define RPR_CAPTION(value) Caption{value, L##value}
inline constexpr auto ReflexProbing = RPR_CAPTION("Enable Reflex Probing");
inline constexpr auto ReflexLimit = RPR_CAPTION("Override Reflex Frame Limit");
inline constexpr auto ForceBoost = RPR_CAPTION("Force Boost When Reflex On");
inline constexpr auto CountSleep = RPR_CAPTION("Count Reflex Sleep Calls");
inline constexpr auto SuppressSleep = RPR_CAPTION("Suppress Reflex Sleep Calls");
inline constexpr auto Count = RPR_CAPTION("Count");
inline constexpr auto Suppress = RPR_CAPTION("Suppress");
inline constexpr auto ReflexSleepCalls = RPR_CAPTION("Reflex Sleep Calls");
inline constexpr auto ForceApply = RPR_CAPTION("Force Apply");
inline constexpr auto FgProbing = RPR_CAPTION("Enable DLSS Frame Generation Probing");
inline constexpr auto ForceAuto = RPR_CAPTION("Force Auto to On");
inline constexpr auto MultiplierOverride = RPR_CAPTION("Override FG Multiplier");
inline constexpr auto FgOffOverride = RPR_CAPTION("Override FG Mode");
inline constexpr auto MenuOverride = RPR_CAPTION("Override Menu Detection");
inline constexpr auto RetentionOverride = RPR_CAPTION("Override FG Resource Retention");
inline constexpr auto GetState = RPR_CAPTION("Probe GetState");
inline constexpr auto InputTrace = RPR_CAPTION("Trace FG Inputs");
inline constexpr auto InputStatus = RPR_CAPTION("FG Input Status");
inline constexpr auto Synthetic = RPR_CAPTION("Synthetic FG Inputs");
inline constexpr auto Diagnostics = RPR_CAPTION("Detailed FG Log");
inline constexpr auto DetailedFgInputs = RPR_CAPTION("Detailed FG Inputs");
inline constexpr auto PresentationProbing = RPR_CAPTION("Enable Presentation Probing (DXGI)");
inline constexpr auto SyncOverride = RPR_CAPTION("Override SyncInterval");
inline constexpr auto TearingOverride = RPR_CAPTION("Override ALLOW_TEARING");
inline constexpr auto Hotkeys = RPR_CAPTION("Enable Hotkeys");
inline constexpr auto Refresh = RPR_CAPTION("Refresh preset");
inline constexpr auto Multiplier = RPR_CAPTION("FG multiplier");
inline constexpr auto FgOffMode = RPR_CAPTION("FG mode");
inline constexpr auto SyncInterval = RPR_CAPTION("SyncInterval");
inline constexpr auto CaptureMode = RPR_CAPTION("Capture Mode:");
inline constexpr auto Fps = RPR_CAPTION("FPS");
inline constexpr auto Off = RPR_CAPTION("Off");
inline constexpr auto On = RPR_CAPTION("On");
// Shared initial/reset operational labels; Remote receives the Controller's text.
inline constexpr auto ReflexProbingDisabled = RPR_CAPTION("Reflex: Probing Disabled");
inline constexpr auto FgProbingDisabled = RPR_CAPTION("DLSS FG: Probing Disabled");
inline constexpr auto PresentationProbingDisabled = RPR_CAPTION("Present: Probing Disabled");
inline constexpr auto Custom = RPR_CAPTION("Custom");
inline constexpr Caption Multipliers[] = { RPR_CAPTION("2X"), RPR_CAPTION("3X"), RPR_CAPTION("4X"), RPR_CAPTION("5X"), RPR_CAPTION("6X") };
inline constexpr Caption FgOffModes[] = { RPR_CAPTION("On (After Success)"), RPR_CAPTION("On (Always)"), RPR_CAPTION("Off") };
enum FgModeChoice : int { FgOnAfterSuccess = 0, FgOnAlways = 1, FgModeOffChoice = 2 };
constexpr bool EffectiveSyntheticFg(bool reflex, bool fg, bool synthetic)
{
    return reflex && fg && synthetic;
}
constexpr bool ValidFgModeChoice(uint32_t choice, bool synthetic)
{
    return choice <= static_cast<uint32_t>(synthetic ? FgOnAlways : FgModeOffChoice);
}

// UI-thread only: normalize the checkbox and selected mode as prerequisites
// change. Preserve the standalone checkbox preference, not a forbidden Off
// selection. Both On choices stay editable during Synthetic FG sessions.
struct FgModeControls {
    bool checked;
    int choice;
    bool syntheticLocked;
    bool savedStandalone;
    bool forceOff;
    bool modeAvailable;
    bool automaticAvailable;
};
constexpr FgModeControls ResolveFgModeControls(bool fg, bool synthetic,
    bool checked, int choice, bool wasSynthetic, bool savedStandalone)
{
    if (synthetic && !wasSynthetic) savedStandalone = checked;
    if (!synthetic && wasSynthetic) checked = savedStandalone;
    if (synthetic) checked = true;
    if (choice < 0 || !ValidFgModeChoice(static_cast<uint32_t>(choice), synthetic))
        choice = FgOnAfterSuccess;
    const bool forceOff = fg && checked && !synthetic && choice == FgModeOffChoice;
    return {checked, choice, synthetic, savedStandalone, forceOff,
        fg && checked, fg && !forceOff};
}
inline constexpr Caption SyncIntervals[] = { RPR_CAPTION("0"), RPR_CAPTION("1"), RPR_CAPTION("2"), RPR_CAPTION("3"), RPR_CAPTION("4") };
inline constexpr Caption CaptureModes[] = { RPR_CAPTION("State Changes"), RPR_CAPTION("Raw Debug"), RPR_CAPTION("Bootstrap Only") };
#undef RPR_CAPTION

// Stable presentation identity: first 24 = v1 checks, next 5 = choices,
// then FPS edit; new fields append to preserve identities. Wire order is separate.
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
    InputStatus = 30,
    ForceApplyReflex = 31,
    SuppressSleep = 32,
    ForceApplyFg = 33,
    Count = 34
};
inline constexpr std::size_t LegacyCheckCount = 24, CheckCount = 26, ChoiceCount = 5;
inline constexpr std::size_t FieldCount = static_cast<std::size_t>(Field::Count);
constexpr std::size_t Index(Field field) { return static_cast<std::size_t>(field); }
constexpr std::size_t CheckIndex(Field field) { return field == Field::InputStatus ? LegacyCheckCount : field == Field::SuppressSleep ? LegacyCheckCount + 1 : Index(field); }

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
    { InputStatus, false, false },
    { ForceApply, false, false },
    { SuppressSleep, false, false },
    { ForceApply, false, false },
};
constexpr const Description& Describe(Field field) { return Descriptions[Index(field)]; }

// Logical presentation controls; field identities and wire order remain
// independent of the number and type of widgets shown by either UI.
struct RadioPair {
    Field off, on;
    const char* caption;
};
inline constexpr RadioPair RadioPairs[] = {
    {Field::MenuOff, Field::MenuOn, "Menu Detection"},
    {Field::RetentionOff, Field::RetentionOn, "FG Resource Retention"},
    {Field::TearingOff, Field::TearingOn, "ALLOW_TEARING"}
};

constexpr const RadioPair* FindRadio(Field field)
{
    for (const auto& pair : RadioPairs)
        if (field == pair.off || field == pair.on) return &pair;
    return nullptr;
}

enum class ControlKind { Invalid, Hidden, Checkbox, Choice, Numeric, Radio, RadioContinuation, Action };

constexpr ControlKind Kind(Field field)
{
    if (Index(field) >= FieldCount) return ControlKind::Invalid;
    if (field == Field::Hotkeys) return ControlKind::Hidden;
    if (const auto* pair = FindRadio(field))
        return field == pair->off ? ControlKind::Radio : ControlKind::RadioContinuation;
    if (field == Field::Fps) return ControlKind::Numeric;
    if (field == Field::ForceApplyReflex || field == Field::ForceApplyFg) return ControlKind::Action;
    return Index(field) < LegacyCheckCount || field == Field::InputStatus || field == Field::SuppressSleep
        ? ControlKind::Checkbox : ControlKind::Choice;
}

constexpr bool IsDisplayedField(Field field)
{
    const auto kind = Kind(field);
    return kind != ControlKind::Invalid && kind != ControlKind::Hidden &&
        kind != ControlKind::RadioContinuation;
}

// This checks presentation consistency, not permissions or availability.
constexpr bool ValidControlKinds()
{
    for (std::size_t i = 0; i < FieldCount; ++i) {
        const auto field = static_cast<Field>(i);
        const auto kind = Kind(field);
        const bool radio = kind == ControlKind::Radio || kind == ControlKind::RadioContinuation;
        if (Describe(field).radio != radio) return false;
        if (kind == ControlKind::Invalid) return false;
    }
    for (const auto& pair : RadioPairs) {
        if (Index(pair.off) >= LegacyCheckCount || Index(pair.on) >= LegacyCheckCount ||
            pair.off == pair.on || FindRadio(pair.off) != &pair ||
            FindRadio(pair.on) != &pair || Kind(pair.off) != ControlKind::Radio ||
            Kind(pair.on) != ControlKind::RadioContinuation) return false;
    }
    return true;
}
static_assert(ValidControlKinds(), "Logical controls must match stable field descriptions");

inline constexpr Field ReflexFields[] = {
    Field::ReflexProbing, Field::ForceApplyReflex, Field::ReflexLimit, Field::Refresh, Field::Fps, Field::ForceBoost, Field::CountSleep, Field::SuppressSleep
};

inline constexpr Field PresentationFields[] = {
    Field::PresentationProbing, Field::SyncOverride, Field::SyncInterval, Field::TearingOverride, Field::TearingOff, Field::TearingOn
};

inline constexpr Field ControllerFields[] = {
    Field::CaptureMode, Field::Hotkeys
};

inline constexpr Field FrameGenerationFields[] = {
    Field::FgProbing, Field::ForceApplyFg, Field::ForceAuto, Field::MenuOverride, Field::MenuOff, Field::MenuOn, Field::RetentionOverride, Field::RetentionOff, Field::RetentionOn, Field::FgOffOverride, Field::FgOffMode, Field::MultiplierOverride, Field::Multiplier, Field::GetState, Field::Diagnostics, Field::Synthetic, Field::InputTrace, Field::InputStatus
};
struct Group { const char* title; const Field* fields; std::size_t count; };
template <std::size_t N>
constexpr Group MakeGroup(const char* title, const Field (&fields)[N])
{
    return {title, fields, N};
}
// Client tab/creation order: down the left column, then down the right.
inline constexpr Group Groups[] = {
    MakeGroup("Reflex", ReflexFields),
    MakeGroup("Presentation (DXGI)", PresentationFields),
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
