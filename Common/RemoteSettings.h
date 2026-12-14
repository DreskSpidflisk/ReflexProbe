#pragma once

#include "RemoteProtocol.h"
#include "ControlDescriptions.h"
#include <array>
#include <string_view>

namespace ReflexProbeRemoteProtocol {
namespace Ui = ReflexProbeUi;

// A closed, typed configuration schema. No native handles, generic
// commands, or target acquisition operations are represented here.
constexpr size_t kMaxFpsText = 63;
constexpr size_t kSettingPrefix = 5; // u32 request ID, u8 field
constexpr size_t kMaxSettingFrame = kHeaderBytes + kSettingPrefix + kMaxFpsText;

struct SettingRequest {
    uint32_t id = 0;
    Ui::Field field = Ui::Field::Count;
    uint32_t value = 0;
    std::string_view fps{}; // borrowed text, valid while source frame lives
};

enum class SettingOutcome : uint8_t {
    Accepted = 0, Unchanged = 1, Denied = 2, Unavailable = 3,
    Locked = 4, InvalidValue = 5, Failed = 6
};
struct SettingResult {
    uint32_t id = 0;
    SettingOutcome outcome = SettingOutcome::Failed;
};
struct SettingFrame {
    std::array<uint8_t, kMaxSettingFrame> bytes{};
    size_t size = 0;
};

constexpr bool DecimalDigit(char c) { return c >= '0' && c <= '9'; }

// Wire syntax only. The controller must additionally validate the finite
// numeric value and apply the existing native FPS policy.
constexpr bool ValidFpsText(std::string_view text)
{
    if (text.empty() || text.size() > kMaxFpsText) return false;
    size_t i = 0, digits = 0;
    if (text[i] == '+') ++i;
    while (i < text.size() && DecimalDigit(text[i])) { ++i; ++digits; }
    if (i < text.size() && text[i] == '.') {
        ++i;
        while (i < text.size() && DecimalDigit(text[i])) { ++i; ++digits; }
    }
    if (!digits) return false;
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        ++i;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
        const size_t start = i;
        while (i < text.size() && DecimalDigit(text[i])) ++i;
        if (i == start) return false;
    }
    return i == text.size();
}

constexpr bool ValidScalar(Ui::Field field, uint32_t value)
{
    const auto kind = Ui::Kind(field);
    if (kind == Ui::ControlKind::Checkbox || kind == Ui::ControlKind::Radio)
        return value <= 1;
    switch (field) {
    case Ui::Field::Refresh: return true; // actual Hz; membership checked by controller
    case Ui::Field::Multiplier: return value >= 2 && value <= 6;
    case Ui::Field::FgOffMode: return value < 2;
    case Ui::Field::SyncInterval: return value <= 4;
    case Ui::Field::CaptureMode: return value < 3;
    default: return false;
    }
}

constexpr bool ValidSettingRequest(const SettingRequest& request)
{
    if (!request.id) return false;
    if (request.field == Ui::Field::Fps)
        return request.value == 0 && ValidFpsText(request.fps);
    return request.fps.empty() && ValidScalar(request.field, request.value);
}
constexpr bool ValidSettingResult(const SettingResult& result)
{
    return result.id != 0 && static_cast<uint8_t>(result.outcome) <=
        static_cast<uint8_t>(SettingOutcome::Failed);
}

namespace SettingsDetail {
inline void Put(uint8_t* p, uint32_t value, size_t n)
{
    for (size_t i = 0; i < n; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
inline uint32_t Get(const uint8_t* p, size_t n)
{
    uint32_t value = 0;
    for (size_t i = 0; i < n; ++i) value |= static_cast<uint32_t>(p[i]) << (8 * i);
    return value;
}
inline void Header(SettingFrame& frame, uint16_t type, size_t payload)
{
    auto* p = frame.bytes.data();
    p[0] = 'R'; p[1] = 'P'; p[2] = 'R'; p[3] = '1';
    Put(p + 4, kVersion, 2);
    Put(p + 6, type, 2);
    Put(p + 8, static_cast<uint32_t>(payload), 4);
    frame.size = kHeaderBytes + payload;
}
inline bool HeaderMatches(const uint8_t* p, size_t size, uint16_t type)
{
    return p && size >= kHeaderBytes && size <= kMaxSettingFrame &&
        p[0] == 'R' && p[1] == 'P' && p[2] == 'R' && p[3] == '1' &&
        Get(p + 4, 2) == kVersion && Get(p + 6, 2) == type &&
        Get(p + 8, 4) == size - kHeaderBytes;
}
} // namespace SettingsDetail

// Once the header is available, determine a single bounded request frame.
inline bool RequestFrameLength(const uint8_t* p, size_t available, size_t& length)
{
    if (!p || available < kHeaderBytes || p[0] != 'R' || p[1] != 'P' || p[2] != 'R' || p[3] != '1' ||
        SettingsDetail::Get(p + 4, 2) != kVersion ||
        SettingsDetail::Get(p + 6, 2) != kSettingRequest) return false;
    const auto payload = SettingsDetail::Get(p + 8, 4);
    if (payload <= kSettingPrefix || payload > kSettingPrefix + kMaxFpsText) return false;
    length = kHeaderBytes + payload;
    return true;
}

inline bool EncodeSettingRequest(const SettingRequest& request, SettingFrame& frame)
{
    frame.size = 0;
    if (!ValidSettingRequest(request)) return false;
    const bool fps = request.field == Ui::Field::Fps;
    SettingsDetail::Header(frame, kSettingRequest, kSettingPrefix + (fps ? request.fps.size() : 4));
    auto* p = frame.bytes.data() + kHeaderBytes;
    SettingsDetail::Put(p, request.id, 4);
    p[4] = static_cast<uint8_t>(Ui::Index(request.field));
    if (fps) {
        for (size_t i = 0; i < request.fps.size(); ++i)
            p[kSettingPrefix + i] = static_cast<uint8_t>(request.fps[i]);
    } else {
        SettingsDetail::Put(p + kSettingPrefix, request.value, 4);
    }
    return true;
}

// Decode exactly one complete frame. Stream assembly belongs to the
// transport. On failure the output is unchanged.
inline bool DecodeSettingRequest(const uint8_t* data, size_t size, SettingRequest& out)
{
    if (!SettingsDetail::HeaderMatches(data, size, kSettingRequest) ||
        size < kHeaderBytes + kSettingPrefix) return false;
    const auto* p = data + kHeaderBytes;
    SettingRequest request{};
    request.id = SettingsDetail::Get(p, 4);
    request.field = static_cast<Ui::Field>(p[4]);
    const size_t n = size - kHeaderBytes - kSettingPrefix;
    if (request.field == Ui::Field::Fps)
        request.fps = std::string_view(reinterpret_cast<const char*>(p + kSettingPrefix), n);
    else {
        if (n != 4) return false;
        request.value = SettingsDetail::Get(p + kSettingPrefix, 4);
    }
    if (!ValidSettingRequest(request)) return false;
    out = request;
    return true;
}

inline bool EncodeSettingResult(const SettingResult& result, SettingFrame& frame)
{
    frame.size = 0;
    if (!ValidSettingResult(result)) return false;
    SettingsDetail::Header(frame, kSettingResult, 5);
    auto* p = frame.bytes.data() + kHeaderBytes;
    SettingsDetail::Put(p, result.id, 4);
    p[4] = static_cast<uint8_t>(result.outcome);
    return true;
}
inline bool DecodeSettingResult(const uint8_t* data, size_t size, SettingResult& out)
{
    if (!SettingsDetail::HeaderMatches(data, size, kSettingResult) ||
        size != kHeaderBytes + 5) return false;
    const auto* p = data + kHeaderBytes;
    const SettingResult result{SettingsDetail::Get(p, 4), static_cast<SettingOutcome>(p[4])};
    if (!ValidSettingResult(result)) return false;
    out = result;
    return true;
}
static_assert(Ui::FieldCount <= 256 && kMaxSettingFrame <= kMaxFrame);

} // namespace ReflexProbeRemoteProtocol
