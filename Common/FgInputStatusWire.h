#pragma once

#include "FgInputStatus.h"
#include "RemoteProtocol.h"
#include <array>

namespace ReflexProbeRemoteProtocol {
namespace FgStatus = ReflexProbeFgInputStatus;

// Fixed-width scalar fields, not a serialized native object. No timestamps
// or frame counters on the wire: an unchanged semantic report is a delta hit.
constexpr size_t kFgStatusPrefix = 5;
constexpr size_t kFgStatusViewportBytes = 5 + 2 + 4 * FgStatus::kResourceCount;
constexpr size_t kFgStatusMaxPayload =
    kFgStatusPrefix + FgStatus::kMaxViewports * kFgStatusViewportBytes;
struct FgStatusFrame {
    std::array<uint8_t, kHeaderBytes + kFgStatusMaxPayload> bytes{};
    size_t size = 0;
};
static_assert(kFgStatusMaxPayload <= kMaxPayload);

namespace FgStatusDetail {
inline bool ValidValue(const FgStatus::Value& v, bool game, bool resource, bool backbuffer)
{
    using namespace FgStatus;
    if (static_cast<unsigned>(v.state) > static_cast<unsigned>(State::TagOnly) ||
        static_cast<unsigned>(v.lifetime) > static_cast<unsigned>(Lifetime::UntilPresent) ||
        v.stale > 1 || (game && v.state == State::Synthetic) ||
        (v.state == State::TagOnly && !backbuffer) ||
        (!resource && v.lifetime != Lifetime::Unknown)) return false;
    return v.state != State::Unknown || (v.lifetime == Lifetime::Unknown && !v.stale);
}
inline bool Empty(const FgStatus::Pair& p)
{
    return p.game.state == FgStatus::State::Unknown &&
        p.effective.state == FgStatus::State::Unknown;
}
inline uint8_t Pack(const FgStatus::Value& v)
{
    return static_cast<uint8_t>(static_cast<unsigned>(v.state) |
        (static_cast<unsigned>(v.lifetime) << 3) | (v.stale << 5));
}
inline bool Unpack(uint8_t b, FgStatus::Value& v)
{
    if (b & 0xc0) return false;
    v = {static_cast<FgStatus::State>(b & 7), static_cast<FgStatus::Lifetime>((b >> 3) & 3),
        static_cast<uint8_t>((b >> 5) & 1)};
    return true;
}
inline bool ValidPair(const FgStatus::Pair& p, bool resource = false, bool backbuffer = false)
{
    return ValidValue(p.game, true, resource, backbuffer) &&
        ValidValue(p.effective, false, resource, backbuffer);
}
inline bool Valid(const FgStatus::Report& report)
{
    using namespace FgStatus;
    if (static_cast<unsigned>(report.activity) > static_cast<unsigned>(Activity::Observed) ||
        report.observationGap > 1 || report.viewportOverflow > 1 ||
        report.count > kMaxViewports || !ValidPair(report.frameToken)) return false;
    if (report.activity != Activity::Observed &&
        (report.count || !Empty(report.frameToken))) return false;
    if (report.activity == Activity::Disabled && (report.observationGap || report.viewportOverflow))
        return false;
    for (size_t i = 0; i < report.count; ++i) {
        const auto& v = report.viewports[i];
        if (v.fgOptionsSeen > 1 || v.frameKnown > 1 ||
            v.frameTagsSeen > 1 || v.legacyTagsSeen > 1 ||
            !ValidPair(v.constants) || (!v.frameKnown && (!Empty(v.constants) || v.frameTagsSeen)))
            return false;
        for (size_t j = 0; j < i; ++j)
            if (report.viewports[j].id == v.id) return false;
        for (size_t j = 0; j < kResourceCount; ++j) {
            if (!ValidPair(v.frameTags[j], true, j == 6) ||
                !ValidPair(v.legacyTags[j], true, j == 6) ||
                (!v.frameTagsSeen && !Empty(v.frameTags[j])) ||
                (!v.legacyTagsSeen && !Empty(v.legacyTags[j]))) return false;
        }
    }
    return true;
}
} // namespace FgStatusDetail

inline bool EncodeFgStatus(const FgStatus::Report& report, FgStatusFrame& frame)
{
    using namespace FgStatusDetail;
    frame.size = 0;
    if (!Valid(report)) return false;
    const size_t payload = kFgStatusPrefix + report.count * kFgStatusViewportBytes;
    WriteHeader(frame.bytes.data(), kFgStatus, payload);
    auto* p = frame.bytes.data() + kHeaderBytes;
    const auto pair = [&](const FgStatus::Pair& v) { *p++ = Pack(v.game); *p++ = Pack(v.effective); };
    *p++ = static_cast<uint8_t>(report.activity);
    *p++ = static_cast<uint8_t>(report.observationGap | (report.viewportOverflow << 1));
    *p++ = report.count;
    pair(report.frameToken);
    for (size_t i = 0; i < report.count; ++i) {
        const auto& v = report.viewports[i];
        PutLittle(p, v.id, 4); p += 4;
        *p++ = static_cast<uint8_t>(v.fgOptionsSeen | (v.frameKnown << 1) |
            (v.frameTagsSeen << 2) | (v.legacyTagsSeen << 3));
        pair(v.constants);
        for (const auto& x : v.frameTags) pair(x);
        for (const auto& x : v.legacyTags) pair(x);
    }
    frame.size = kHeaderBytes + payload;
    return true;
}

inline bool DecodeFgStatus(const uint8_t* data, size_t size, FgStatus::Report& out)
{
    using namespace FgStatusDetail;
    FrameHeader header{};
    if (!ReadHeader(data, size, header) || header.type != kFgStatus ||
        size != header.Size() || header.payload < kFgStatusPrefix ||
        header.payload > kFgStatusMaxPayload) return false;
    const auto* p = data + kHeaderBytes;
    FgStatus::Report report{};
    report.activity = static_cast<FgStatus::Activity>(*p++);
    const uint8_t flags = *p++;
    if (flags & ~3u) return false;
    report.observationGap = flags & 1u;
    report.viewportOverflow = (flags >> 1) & 1u;
    report.count = *p++;
    if (report.count > FgStatus::kMaxViewports ||
        header.payload != kFgStatusPrefix + report.count * kFgStatusViewportBytes) return false;
    const auto pair = [&](FgStatus::Pair& v) {
        const uint8_t game = *p++, effective = *p++;
        return Unpack(game, v.game) && Unpack(effective, v.effective);
    };
    if (!pair(report.frameToken)) return false;
    for (size_t i = 0; i < report.count; ++i) {
        auto& v = report.viewports[i];
        v.id = GetLittle(p, 4); p += 4;
        const uint8_t state = *p++;
        if (state & ~15u) return false;
        v.fgOptionsSeen = state & 1u;
        v.frameKnown = (state >> 1) & 1u;
        v.frameTagsSeen = (state >> 2) & 1u;
        v.legacyTagsSeen = (state >> 3) & 1u;
        if (!pair(v.constants)) return false;
        for (auto& x : v.frameTags) if (!pair(x)) return false;
        for (auto& x : v.legacyTags) if (!pair(x)) return false;
    }
    if (!Valid(report)) return false;
    out = report;
    return true;
}
} // namespace ReflexProbeRemoteProtocol
