#pragma once

#include <stdint.h>
#include <stddef.h>

namespace ReflexProbeProtocol {

// One atomic snapshot for all live FG settings. Acquisition flags remain separate.
enum FgPolicyBits : uint32_t {
    FgForceAuto = 1u << 0,
    FgOverrideOff = 1u << 1,
    FgOffAlways = 1u << 2,
    FgOverrideMultiplier = 1u << 3,
    FgOverrideMenu = 1u << 4,
    FgMenuOn = 1u << 5,
    FgOverrideRetention = 1u << 6,
    FgRetentionOn = 1u << 7,
    // Bits 8-10: multiplier. Keep Reflex On: after a successful native
    // Reflex activation, forward that mode in place of a later Off request.
    FgKeepReflexOn = 1u << 11,
    FgForceOff = 1u << 12
};
constexpr uint32_t kFgMultiplierShift = 8;
constexpr uint32_t kFgMultiplierMask = 7;

// The loaded interposer, not the possibly OTA-updated FG plugin, establishes
// the conservative software eligibility ceiling. This is not GPU detection.
enum class FgMultiplierCompatibility : uint32_t { Pending, Limited, Extended, Unverified };
constexpr FgMultiplierCompatibility ClassifyFgMultiplierVersion(unsigned major,
    unsigned minor, unsigned patch)
{
    if (major != 2) return FgMultiplierCompatibility::Unverified;
    return minor > 11 || (minor == 11 && patch >= 1)
        ? FgMultiplierCompatibility::Extended : FgMultiplierCompatibility::Limited;
}
constexpr uint32_t FgMultiplierUiMax(FgMultiplierCompatibility compatibility)
{
    return compatibility == FgMultiplierCompatibility::Extended ||
        compatibility == FgMultiplierCompatibility::Pending ? 6u : 4u;
}
constexpr bool FgRequestsExtendedMultiplier(uint32_t policy)
{
    const auto selected = (policy >> kFgMultiplierShift) & kFgMultiplierMask;
    return (policy & FgOverrideMultiplier) && selected >= 4 && selected <= 5;
}
constexpr uint32_t FgCompatibleMultiplierCount(uint32_t selected,
    FgMultiplierCompatibility compatibility)
{
    // While discovery is pending keep the UI preference, but never forward
    // our own unverified 5X/6X override. Native counts remain untouched.
    return selected >= 4 && selected <= 5 &&
        compatibility != FgMultiplierCompatibility::Extended ? 3u : selected;
}
constexpr bool ValidFgMultiplierMax(uint32_t max)
{
    return max == 4 || max == 6;
}
constexpr bool ValidFgMultiplierChoice(uint32_t multiplier, uint32_t max)
{
    return ValidFgMultiplierMax(max) && multiplier >= 2 && multiplier <= max;
}
constexpr int NormalizeFgMultiplierIndex(int index, uint32_t max)
{
    if (index < 0 || index > 4) return 0;
    const auto last = static_cast<int>(max) - 2;
    return index > last ? last : index;
}

// The stable numeric values in Streamline 2.x; the injected translation unit
// checks them against the SDK. Keeping this calculation SDK-free lets the
// Controller predict exactly the same forwarded options without a game call.
constexpr uint32_t kFgModeOff = 0, kFgModeOn = 1, kFgModeAuto = 2, kFgModeDynamic = 3;
constexpr bool FgActiveMode(uint32_t mode)
{
    return mode == kFgModeOn || mode == kFgModeAuto;
}

struct FgPolicyValues {
    uint32_t mode, frames, flags;
};
struct FgVerifiedValue {
    uint32_t found, mode, frames;
};
constexpr bool FgSameValues(FgPolicyValues a, FgPolicyValues b)
{
    return a.mode == b.mode && a.frames == b.frames && a.flags == b.flags;
}

inline FgPolicyValues ApplyFgPolicy(uint32_t version, FgPolicyValues requested,
    uint32_t policy, FgVerifiedValue history, FgMultiplierCompatibility compatibility)
{
    FgPolicyValues value = requested;
    if (version < 1 || version > 5)
        return value;
    if (policy & FgForceOff) {
        // Disable generation by mode, never by submitting a zero multiplier.
        if (requested.mode <= kFgModeDynamic)
            value.mode = kFgModeOff;
    } else {
        if ((policy & FgOverrideOff) && requested.mode == kFgModeOff) {
            if (history.found) {
                value.mode = history.mode;
                value.frames = history.frames;
            } else if (policy & FgOffAlways) {
                value.mode = kFgModeOn;
            }
        }
        if ((policy & FgForceAuto) && value.mode == kFgModeAuto)
            value.mode = kFgModeOn;
        if ((policy & FgOverrideMultiplier) &&
            (requested.mode == kFgModeOff || FgActiveMode(requested.mode))) {
            const uint32_t selected = (policy >> kFgMultiplierShift) & kFgMultiplierMask;
            if (selected >= 1 && selected <= 5)
                value.frames = FgCompatibleMultiplierCount(selected, compatibility);
        }
    }
    if (policy & FgOverrideMenu)
        value.flags = (policy & FgMenuOn) ? value.flags | 0x10u : value.flags & ~0x10u;
    if (policy & FgOverrideRetention)
        value.flags = (policy & FgRetentionOn) ? value.flags | 0x08u : value.flags & ~0x08u;
    return value;
}

// The existing bounded FG Off history. The DLL retains its existing locking;
// the Controller owns a separate UI-thread-only mirror reconstructed from the
// successful game events. A Force Apply never alters either table.
constexpr size_t kVerifiedFgViewportCapacity = 64;
struct FgVerifiedHistory {
    struct Entry {
        uint32_t viewport = 0;
        FgVerifiedValue value{};
    };
    Entry entries[kVerifiedFgViewportCapacity]{};

    FgVerifiedValue Find(uint32_t viewport) const
    {
        for (const Entry& entry : entries)
            if (entry.value.found && entry.viewport == viewport)
                return entry.value;
        return {};
    }

    // Call only for successful active output. Native Auto/On refreshes the
    // baseline; a forced Off -> On establishes it only if missing.
    void Remember(uint32_t viewport, uint32_t requestedMode, uint32_t frames)
    {
        const bool native = FgActiveMode(requestedMode);
        Entry* available = nullptr;
        for (Entry& entry : entries) {
            if (entry.value.found && entry.viewport == viewport) {
                if (native)
                    entry.value = {1, requestedMode, frames};
                return;
            }
            if (!entry.value.found && !available)
                available = &entry;
        }
        if (available) {
            available->viewport = viewport;
            available->value = {1, native ? requestedMode : kFgModeOn, frames};
        }
    }
};

} // namespace ReflexProbeProtocol
