#include "../../Common/FgPolicy.h"

#include <stdio.h>

using namespace ReflexProbeProtocol;

// Independent copy of the pre-Force-Apply forwarding rules. Compare the
// refactored pure policy over many combinations, not just the usual 2X/3X.
FgPolicyValues PreviousPolicy(uint32_t version, FgPolicyValues requested,
    uint32_t policy, FgVerifiedValue history)
{
    auto value = requested;
    if (version >= 1 && version <= 5) {
        if ((policy & FgOverrideOff) && requested.mode == 0) {
            if (history.found) {
                value.mode = history.mode;
                value.frames = history.frames;
            } else if (policy & FgOffAlways) {
                value.mode = 1;
            }
        }
        if ((policy & FgForceAuto) && value.mode == 2)
            value.mode = 1;
        if ((policy & FgOverrideMultiplier) && requested.mode <= 2) {
            const uint32_t count = (policy >> kFgMultiplierShift) & kFgMultiplierMask;
            if (count >= 1 && count <= 5)
                value.frames = count;
        }
        if (policy & FgOverrideMenu)
            value.flags = (policy & FgMenuOn) ? value.flags | 0x10u : value.flags & ~0x10u;
        if (policy & FgOverrideRetention)
            value.flags = (policy & FgRetentionOn) ? value.flags | 0x08u : value.flags & ~0x08u;
    }
    return value;
}

bool TestPolicy()
{
    constexpr uint32_t versions[] = {0, 1, 2, 3, 4, 5, 6};
    constexpr uint32_t flags[] = {0, 0x08, 0x10, 0x1f, 0x80000002u};
    constexpr FgVerifiedValue histories[] = {{0, 0, 0}, {1, 1, 0}, {1, 2, 3}};
    for (uint32_t version : versions)
        for (uint32_t policy = 0; policy < (1u << 12); ++policy)
            for (uint32_t mode = 0; mode <= 4; ++mode)
                for (uint32_t frames = 0; frames <= 6; ++frames)
                    for (uint32_t f : flags)
                        for (FgVerifiedValue h : histories) {
                            const FgPolicyValues req{mode, frames, f};
                            const auto previous = PreviousPolicy(version, req, policy, h);
                            if (!FgSameValues(previous, ApplyFgPolicy(version, req, policy, h, FgMultiplierCompatibility::Extended))) {
                                fprintf(stderr, "Policy mismatch: v%u mode %u frames %u bits %u\n",
                                    version, mode, frames, policy);
                                return false;
                            }
                            // Force Off preserves the native count and independent
                            // flag overrides, even with conflicting policy bits.
                            auto expectedOff = req;
                            if (version >= 1 && version <= 5) {
                                if (mode <= kFgModeDynamic) expectedOff.mode = kFgModeOff;
                                expectedOff.flags = previous.flags;
                            }
                            if (!FgSameValues(expectedOff,
                                    ApplyFgPolicy(version, req, policy | FgForceOff, h, FgMultiplierCompatibility::Extended))) {
                                fprintf(stderr, "Force Off mismatch: v%u mode %u frames %u bits %u\n",
                                    version, mode, frames, policy);
                                return false;
                            }
                        }
    return true;
}

bool TestMultiplierCompatibility()
{
    using C = FgMultiplierCompatibility;
    static_assert(ClassifyFgMultiplierVersion(2, 7, 30) == C::Limited);
    static_assert(ClassifyFgMultiplierVersion(2, 10, 3) == C::Limited);
    static_assert(ClassifyFgMultiplierVersion(2, 11, 0) == C::Limited);
    static_assert(ClassifyFgMultiplierVersion(2, 11, 1) == C::Extended);
    static_assert(ClassifyFgMultiplierVersion(2, 14, 16) == C::Extended);
    static_assert(ClassifyFgMultiplierVersion(0, 0, 0) == C::Unverified);
    static_assert(ClassifyFgMultiplierVersion(3, 0, 0) == C::Unverified);
    static_assert(FgMultiplierUiMax(C::Pending) == 6);
    static_assert(FgMultiplierUiMax(C::Limited) == 4);
    static_assert(FgMultiplierUiMax(C::Extended) == 6);
    static_assert(FgMultiplierUiMax(C::Unverified) == 4);
    static_assert(NormalizeFgMultiplierIndex(4, 4) == 2);
    static_assert(NormalizeFgMultiplierIndex(3, 4) == 2);
    static_assert(NormalizeFgMultiplierIndex(4, 6) == 4);
    static_assert(NormalizeFgMultiplierIndex(1, 4) == 1);
    static_assert(!ValidFgMultiplierChoice(5, 4));
    static_assert(ValidFgMultiplierChoice(4, 4));
    static_assert(ValidFgMultiplierChoice(6, 6));
    constexpr C compatibilities[] = {C::Pending, C::Limited, C::Extended, C::Unverified};
    for (auto c : compatibilities)
        for (uint32_t version = 0; version <= 6; ++version)
            for (uint32_t mode = 0; mode <= 4; ++mode)
                for (uint32_t native = 0; native <= 6; ++native)
                    for (uint32_t selected = 0; selected <= 7; ++selected) {
                        const FgPolicyValues request{mode, native, 0};
                        const uint32_t bits = selected << kFgMultiplierShift;
                        // Never alter native count when override is off, nor
                        // reinterpret Dynamic or unknown option versions.
                        if (!FgSameValues(ApplyFgPolicy(version, request, bits, {}, c), request))
                            return false;
                        const uint32_t policy = bits | FgOverrideMultiplier;
                        const auto output = ApplyFgPolicy(version, request, policy, {}, c);
                        const bool applies = version >= 1 && version <= 5 && mode <= 2 &&
                            selected >= 1 && selected <= 5;
                        const auto expected = applies ?
                            (c != C::Extended && selected > 3 ? 3u : selected) : native;
                        if (output.frames != expected || output.mode != mode ||
                            output.flags != request.flags)
                            return false;
                        // Force Off still forwards native frame count.
                        const auto off = ApplyFgPolicy(version, request, policy | FgForceOff, {}, c);
                        if (off.frames != native) return false;
                    }
    // Forced On from Off + verified history respects our capped multiplier;
    // independent mode/flag policy remains unchanged.
    const auto forced = ApplyFgPolicy(5, {kFgModeOff, 1, 0},
        FgOverrideOff | FgOverrideMultiplier | FgOverrideMenu | FgMenuOn |
        (5u << kFgMultiplierShift), {1, kFgModeOn, 2}, C::Limited);
    return forced.mode == kFgModeOn && forced.frames == 3 && forced.flags == 0x10;
}

bool TestHistory()
{
    FgVerifiedHistory history{};
    if (history.Find(1).found) return false;
    history.Remember(1, kFgModeAuto, 0);
    history.Remember(2, kFgModeOn, 2);
    history.Remember(1, kFgModeOff, 5);
    if (history.Find(1).mode != kFgModeAuto || history.Find(1).frames != 0 ||
        history.Find(2).mode != kFgModeOn || history.Find(2).frames != 2) return false;
    history.Remember(1, kFgModeOn, 4);
    if (history.Find(1).mode != kFgModeOn || history.Find(1).frames != 4) return false;

    FgVerifiedHistory bootstrap{};
    bootstrap.Remember(19, kFgModeOff, 0);
    if (!bootstrap.Find(19).found || bootstrap.Find(19).mode != kFgModeOn ||
        bootstrap.Find(19).frames != 0) return false;
    for (uint32_t i = 0; i < kVerifiedFgViewportCapacity; ++i)
        bootstrap.Remember(100 + i, kFgModeAuto, i);
    if (bootstrap.Find(100 + static_cast<uint32_t>(kVerifiedFgViewportCapacity) - 1).found)
        return false;
    bootstrap.Remember(19, kFgModeAuto, 3);
    return bootstrap.Find(19).mode == kFgModeAuto && bootstrap.Find(19).frames == 3;
}

int main()
{
    if (!TestPolicy() || !TestHistory() || !TestMultiplierCompatibility()) {
        fprintf(stderr, "FG policy/history test failed\n");
        return 1;
    }
    puts("FG policy equivalence, Force Off, viewport history and multiplier eligibility tests passed.");
    return 0;
}
