#pragma once

#include <stdint.h>
#include <stddef.h>
#include <type_traits>

// Scalar diagnostic observations only. No resource pointers, resource ownership,
// capture-ring entries, or claim that DLSS-G actually consumed an input.
namespace ReflexProbeFgInputStatus {

constexpr size_t kResourceCount = 15;
constexpr size_t kMaxViewports = 8;
constexpr size_t kConstantFrameSlots = 8;
constexpr uint32_t kResourceMask = (1u << kResourceCount) - 1;
constexpr uint32_t kStaleAfterMs = 1000;
inline constexpr const char* kResourceNames[kResourceCount] = {
    "Depth", "Motion vectors", "HUD-less color", "UI color and alpha",
    "Linear depth", "High-resolution depth", "Backbuffer tag", "UI alpha",
    "Albedo", "Specular albedo", "Normal / roughness", "Color before transparency",
    "Specular hit distance", "Subsurface scattering guide", "Responsivity mask"
};

enum class State : uint8_t {
    Unknown, Game, ExplicitNull, Synthetic, TagOnly
};
enum class Lifetime : uint8_t { Unknown, OnlyNow, UntilEvaluate, UntilPresent };
enum class Activity : uint8_t { Disabled, Waiting, Observed };

// Diagnostic-only extension of the historical observer mask. Raw ID 68
// changed meaning in SL 2.12; the verified UI alpha ID distinguishes it.
constexpr uint32_t kUiAlphaBit = 1u << 7;
constexpr uint32_t DiagnosticExtraTagBit(uint32_t id, uint32_t uiAlphaId = 0)
{
    switch (id) {
    case 7: return 1u << 8;
    case 8: return 1u << 9;
    case 14: return 1u << 10;
    case 40: return 1u << 11;
    case 42: return 1u << 12;
    case 58: return 1u << 13;
    case 68: return uiAlphaId == 68 ? kUiAlphaBit : uiAlphaId == 69 ? 1u << 14 : 0;
    case 69: return uiAlphaId == 69 ? kUiAlphaBit : 0;
    default: return 0;
    }
}

// Separate scalar masks for reinterpreted UI alpha and additional RR tags.
// Apply only to a diagnostic copy, never to Synthetic's original evidence.
struct DiagnosticTagProjection {
    uint32_t originalCount = 0, resolvedCount = 0;
    uint32_t tagMask = 0, nonNullMask = 0, nullMask = 0;
    uint32_t nowMask = 0, evaluateMask = 0, presentMask = 0;

    constexpr void Record(uint32_t bit, bool nonNull, Lifetime lifetime)
    {
        ++resolvedCount;
        tagMask |= bit;
        (nonNull ? nonNullMask : nullMask) |= bit;
        switch (lifetime) {
        case Lifetime::OnlyNow: nowMask |= bit; break;
        case Lifetime::UntilEvaluate: evaluateMask |= bit; break;
        case Lifetime::UntilPresent: presentMask |= bit; break;
        default: break;
        }
    }

    template<class Data> constexpr void Apply(Data& d) const
    {
        d.tagMask = (d.tagMask & ~kUiAlphaBit) | tagMask;
        d.nonNullMask = (d.nonNullMask & ~kUiAlphaBit) | nonNullMask;
        d.nullMask = (d.nullMask & ~kUiAlphaBit) | nullMask;
        d.nowMask = (d.nowMask & ~kUiAlphaBit) | nowMask;
        d.evaluateMask = (d.evaluateMask & ~kUiAlphaBit) | evaluateMask;
        d.presentMask = (d.presentMask & ~kUiAlphaBit) | presentMask;
        d.uninspected = d.uninspected + originalCount - resolvedCount;
    }
};


// Stale is a separate flag; retain the last observed source for context.
struct Value {
    State state = State::Unknown;
    Lifetime lifetime = Lifetime::Unknown;
    uint8_t stale = 0;
};
struct Pair {
    Value game{}, effective{};
};
struct Viewport {
    uint32_t id = 0;
    uint8_t fgOptionsSeen = 0; // associated by successful FG SetOptions, not proof of FG output
    uint8_t frameKnown = 0;    // constants and frame tags below refer to the same explicit token
    uint8_t frameTagsSeen = 0;
    uint8_t legacyTagsSeen = 0; // latest accepted legacy submissions, not frame-correlated
    Pair constants{};
    Pair frameTags[kResourceCount]{};
    Pair legacyTags[kResourceCount]{};
};
struct Report {
    Activity activity = Activity::Disabled;
    uint8_t observationGap = 0; // collision or incomplete observation since last reset
    uint8_t viewportOverflow = 0;
    uint8_t count = 0;
    Pair frameToken{}; // process-wide latest acquisition, not tied to a viewport
    Viewport viewports[kMaxViewports]{};
};

} // namespace ReflexProbeFgInputStatus

namespace ReflexProbeFgInputStatus {

// Shared-memory writer model. The controller projects it to Report; frame
// numbers and timestamps are deliberately NOT Remote delta keys.
struct TimedValue {
    State state = State::Unknown;
    Lifetime lifetime = Lifetime::Unknown;
    uint64_t tick = 0;
};
struct TimedPair { TimedValue game{}, effective{}; };
struct ConstantFrame {
    uint32_t used = 0, frame = 0;
    TimedPair values{};
};
struct RawViewport {
    uint32_t id = 0;
    uint32_t used = 0;
    uint32_t fgOptionsSeen = 0;
    uint32_t frameKnown = 0, frame = 0;
    uint32_t frameTagsSeen = 0, legacyTagsSeen = 0;
    ConstantFrame constants[kConstantFrameSlots]{};
    TimedPair frameTags[kResourceCount]{};
    TimedPair legacyTags[kResourceCount]{};
};
struct RawState {
    uint32_t observationGap = 0, viewportOverflow = 0;
    TimedPair frameToken{};
    RawViewport viewports[kMaxViewports]{};
};
static_assert(std::is_trivially_copyable_v<RawState> && std::is_standard_layout_v<RawState>);
// Modular comparison within a half-range. An older render callback must
// not erase the newest tagged frame. Constants can be submitted ahead of
// resource tags by a different thread; correlate by identity, not arrival.
inline bool NewerFrame(uint32_t a, uint32_t b)
{
    return a != b && a - b < 0x80000000u;
}
inline bool SelectTagFrame(RawViewport& viewport, uint32_t frame)
{
    if (viewport.frameKnown && viewport.frame == frame) return true;
    if (viewport.frameKnown && !NewerFrame(frame, viewport.frame)) return false;
    viewport.frameKnown = 1;
    viewport.frame = frame;
    viewport.frameTagsSeen = 0;
    for (auto& pair : viewport.frameTags) pair = {};
    return true;
}
inline ConstantFrame* FindConstantFrame(RawViewport& viewport, uint32_t frame)
{
    ConstantFrame* free = nullptr;
    ConstantFrame* oldest = nullptr;
    for (auto& sample : viewport.constants) {
        if (sample.used && sample.frame == frame) return &sample;
        if (!sample.used) { if (!free) free = &sample; continue; }
        if (!oldest || NewerFrame(oldest->frame, sample.frame)) oldest = &sample;
    }
    if (!free) {
        if (!oldest || !NewerFrame(frame, oldest->frame)) return nullptr;
        free = oldest;
    }
    *free = {};
    free->used = 1;
    free->frame = frame;
    return free;
}
inline const ConstantFrame* MatchingConstants(const RawViewport& viewport)
{
    const ConstantFrame* latest = nullptr;
    for (const auto& sample : viewport.constants) {
        if (!sample.used) continue;
        if (viewport.frameKnown) {
            if (sample.frame == viewport.frame) return &sample;
        } else if (!latest || NewerFrame(sample.frame, latest->frame)) {
            latest = &sample;
        }
    }
    return latest;
}
inline void Assign(TimedPair& pair, State value, Lifetime lifetime, bool synthetic, uint64_t now)
{
    // Only accepted synthetic submissions may describe synthetic effective
    // evidence. Native submissions replace both columns; synthetic updates
    // never fabricate or erase what the game supplied.
    const TimedValue v{value, lifetime, now};
    if (!synthetic) pair.game = v;
    pair.effective = v;
}

inline Value Project(const TimedValue& v, uint64_t now)
{
    return {v.state, v.lifetime, static_cast<uint8_t>(
        v.state != State::Unknown && now - v.tick >= kStaleAfterMs)};
}
inline Pair Project(const TimedPair& p, uint64_t now)
{
    return {Project(p.game, now), Project(p.effective, now)};
}
inline Report Project(const RawState& raw, uint64_t now)
{
    Report out{};
    out.activity = Activity::Waiting;
    out.observationGap = raw.observationGap != 0;
    out.viewportOverflow = raw.viewportOverflow != 0;
    out.frameToken = Project(raw.frameToken, now);
    for (const auto& src : raw.viewports) {
        if (!src.used) continue;
        auto& dst = out.viewports[out.count++];
        dst.id = src.id;
        dst.fgOptionsSeen = src.fgOptionsSeen != 0;
        dst.frameKnown = src.frameKnown != 0;
        dst.frameTagsSeen = src.frameTagsSeen != 0;
        dst.legacyTagsSeen = src.legacyTagsSeen != 0;
        if (const auto* constants = MatchingConstants(src)) {
            dst.frameKnown = 1;
            dst.constants = Project(constants->values, now);
        }
        for (size_t i = 0; i < kResourceCount; ++i) {
            dst.frameTags[i] = Project(src.frameTags[i], now);
            dst.legacyTags[i] = Project(src.legacyTags[i], now);
        }
    }
    if (out.count || out.frameToken.game.state != State::Unknown ||
        out.frameToken.effective.state != State::Unknown)
        out.activity = Activity::Observed;
    return out;
}

} // namespace ReflexProbeFgInputStatus
