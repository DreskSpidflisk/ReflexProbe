#include "../../Injected/SyntheticFg/SequentialTagPattern.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <initializer_list>
#include <vector>

using SequentialTagPattern::Cursor;

void Require(bool condition, const char* context)
{
    if (!condition) {
        std::cerr << "Frame tag pattern test failed: " << context << '\n';
        std::exit(1);
    }
}

struct Tag { uint32_t id; bool native; };
using Tags = std::vector<Tag>;

// Express the recorded raw IDs and nullness independently of the matcher.
Tags Live(std::initializer_list<uint32_t> ids)
{
    Tags tags;
    for (uint32_t id : ids) tags.push_back({id, true});
    return tags;
}

const Tags kClear = {{0,false}, {1,false}, {2,false}, {69,false}};

Tags Off(const Tags& rendered)
{
    Tags tags = kClear;
    tags.insert(tags.end(), rendered.begin(), rendered.end());
    tags.insert(tags.end(), kClear.begin(), kClear.end());
    return tags;
}

// A match is only a recognition result, never permission to inject; the
// game-side caller separately checks owner, token, constants and resources.
bool Complete(Cursor& cursor, bool on, const Tags& tags,
              int depthIndex, int motionIndex, bool clearOnly)
{
    cursor.Reset(on);
    bool completed = false;
    for (size_t i = 0; i < tags.size(); ++i) {
        if (completed || !cursor.Match(tags[i].id, tags[i].native)) return false;
        if (depthIndex != -2) {
            Require(cursor.Depth() == (static_cast<int>(i) == depthIndex), "second depth position");
            Require(cursor.Motion() == (static_cast<int>(i) == motionIndex), "second MV position");
        }
        completed = cursor.Advance();
        if (completed && i + 1 == tags.size() && depthIndex != -2)
            Require(cursor.ClearOnly() == clearOnly, "clear-only selection");
    }
    return completed;
}

void Reject(Cursor& cursor, bool on, const Tags& tags)
{
    Require(!Complete(cursor, on, tags, -2, -2, false), "invalid or incomplete sequence");
}

void Mutations(Cursor& cursor, bool on, const Tags& original)
{
    // Reject any missing input, unsupported ID, or changed nullness.
    // Unknown IDs must not be treated as an RR skip-list.
    for (size_t i = 0; i < original.size(); ++i) {
        auto missing = original;
        missing.erase(missing.begin() + i);
        Reject(cursor, on, missing);
        auto unknown = original;
        unknown[i].id = 70;
        Reject(cursor, on, unknown);
        auto changed = original;
        changed[i].native = !changed[i].native;
        Reject(cursor, on, changed);
        if (i + 1 < original.size() && (original[i].id != original[i+1].id ||
                                         original[i].native != original[i+1].native)) {
            auto reordered = original;
            std::swap(reordered[i], reordered[i + 1]);
            Reject(cursor, on, reordered);
        }
    }
}

int main()
{
    const auto ordinary = Live({0,1,0,1,3,4,2,69});
    const auto rr = Live({7,42,14,0,1,8,14,0,1,3,4,7,8,14,42,40,58,68,2,69});
    const auto ordinaryOff = Off(Live({0,1,0,1,3,4}));
    const auto rrOff = Off(Live({7,42,14,0,1,8,14,0,1,3,4,7,8,14,42,40,58,68}));
    const auto clearOnly = Off({});
    Cursor cursor;

    // Start with RR on, then exercise both menu patterns and return.
    Require(Complete(cursor, true, rr, 7, 8, false), "RR startup");
    Require(Complete(cursor, false, rrOff, 11, 12, false), "RR rendering menu");
    Require(Complete(cursor, false, clearOnly, -1, -1, true), "RR clear-only menu");
    Require(Complete(cursor, true, rr, 7, 8, false), "RR native return");

    // One cursor, changing RR in both directions. No cached RR selection
    // across setters; clear-only stays identical regardless of RR state.
    for (int i = 0; i < 10; ++i) {
        Require(Complete(cursor, true, ordinary, 2, 3, false), "ordinary native");
        Require(Complete(cursor, false, ordinaryOff, 6, 7, false), "ordinary rendering menu");
        Require(Complete(cursor, false, clearOnly, -1, -1, true), "ordinary clear-only");
        Require(Complete(cursor, true, rr, 7, 8, false), "live RR enable");
        Require(Complete(cursor, false, rrOff, 11, 12, false), "live RR menu");
        Require(Complete(cursor, false, clearOnly, -1, -1, true), "live RR clear-only");
    }
    Require(Complete(cursor, true, ordinary, 2, 3, false), "live RR disable");

    Mutations(cursor, true, ordinary);
    Mutations(cursor, true, rr);
    Mutations(cursor, false, ordinaryOff);
    Mutations(cursor, false, rrOff);
    Mutations(cursor, false, clearOnly);
    Reject(cursor, true, rrOff);
    Reject(cursor, false, rr);
    // Captured transitional shape: active RR prefix then four clears
    // instead of the native HUD/alpha pair. Never arm from this frame.
    auto transition = rr;
    transition.resize(18);
    transition.insert(transition.end(), kClear.begin(), kClear.end());
    Reject(cursor, true, transition);
    // Incomplete RR followed by an ordinary new setter must not carry
    // a half-matched sequence into the next frame.
    auto partial = rr;
    partial.resize(12);
    Reject(cursor, true, partial);
    Require(Complete(cursor, true, ordinary, 2, 3, false), "reset after rejection");

    std::cout << "Sequential FG tag patterns: ordinary/RR, clear-only, transitions and rejection passed.\n";
}
