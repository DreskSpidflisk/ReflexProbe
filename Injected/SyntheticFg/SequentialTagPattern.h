#pragma once

#include <stddef.h>
#include <stdint.h>

// Exact observed sequential frame-tag shapes, isolated from the Windows/SL
// integration so the same matcher can be exercised with captured fixtures.
// This is not a generic RR allowlist: every tag and its nullness must match.
namespace SequentialTagPattern {
inline constexpr uint32_t kNonNull = 0x100u;
inline constexpr uint32_t kNoPair = UINT32_MAX;

inline constexpr uint32_t kOnTags[] = {0x100, 0x101, 0x100, 0x101, 0x103, 0x104, 0x102, 0x145};
inline constexpr uint32_t kOffTags[] = {0, 1, 2, 69, 0x100, 0x101, 0x100, 0x101,
                                 0x103, 0x104, 0, 1, 2, 69};
inline constexpr uint32_t kClearOnlyTags[] = {0, 1, 2, 69, 0, 1, 2, 69};
// Witcher 3, SL 2.14.1: RR adds a prefix and additional SR/RR tags
// around the second full-resolution depth/MV pair. Neither RR resources
// nor the first depth/MV pair are used for private texture preparation.
inline constexpr uint32_t kRrOnTags[] = {
    0x107, 0x12a, 0x10e, 0x100, 0x101, 0x108, 0x10e, 0x100, 0x101,
    0x103, 0x104, 0x107, 0x108, 0x10e, 0x12a, 0x128, 0x13a, 0x144,
    0x102, 0x145
};
inline constexpr uint32_t kRrOffTags[] = {
    0, 1, 2, 69,
    0x107, 0x12a, 0x10e, 0x100, 0x101, 0x108, 0x10e, 0x100, 0x101,
    0x103, 0x104, 0x107, 0x108, 0x10e, 0x12a, 0x128, 0x13a, 0x144,
    0, 1, 2, 69
};

struct Pattern {
    const uint32_t* tags;
    uint32_t length, pair;
};

template<size_t N>
constexpr Pattern MakePattern(const uint32_t (&tags)[N], uint32_t pair)
{
    return {tags, static_cast<uint32_t>(N), pair};
}

inline constexpr Pattern kOn = MakePattern(kOnTags, 2);
inline constexpr Pattern kOff = MakePattern(kOffTags, 6);
inline constexpr Pattern kClearOnly = MakePattern(kClearOnlyTags, kNoPair);
inline constexpr Pattern kRrOn = MakePattern(kRrOnTags, 7);
inline constexpr Pattern kRrOff = MakePattern(kRrOffTags, 11);

struct Cursor {
    const Pattern* pattern = &kOn;
    uint32_t index = 0;

    // Re-select the pattern on each accepted game setter, not once per
    // process. Live RR changes must still revalidate the complete sequence.
    constexpr void Reset(bool nativeOn)
    {
        pattern = nativeOn ? &kOn : &kOff;
        index = 0;
    }

    // Called only after runtime metadata checks; the caller invalidates
    // the current observation on mismatch. Do not advance until the
    // existing frame identity and resource checks have passed.
    constexpr bool Match(uint32_t id, bool nativePresent)
    {
        if (id > 69) return false;
        const uint32_t value = nativePresent ? id | kNonNull : id;
        if (index == 0 && pattern == &kOn && value == (7u | kNonNull))
            pattern = &kRrOn;
        else if (index == 4 && pattern == &kOff) {
            if (value == 0)
                pattern = &kClearOnly;
            else if (value == (7u | kNonNull))
                pattern = &kRrOff;
        }
        return index < pattern->length && pattern->tags[index] == value;
    }

    constexpr bool ClearOnly() const { return pattern == &kClearOnly; }
    constexpr bool Depth() const { return index == pattern->pair; }
    constexpr bool Motion() const { return !ClearOnly() && index == pattern->pair + 1; }
    constexpr bool Advance() { return ++index == pattern->length; }
};
} // namespace SequentialTagPattern
