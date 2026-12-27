#include "Snapshot.h"
#include "../Common/FgPolicy.h"
#include <cstring>
#include <iterator>
#include <utility>

namespace Rpr {
namespace {
namespace Wire = ReflexProbeRemoteProtocol;

uint32_t Little(const uint8_t* p, size_t count)
{
    return Wire::GetLittle(p, count);
}

bool ValidUtf8(const uint8_t* p, size_t n)
{
    for (size_t i = 0; i < n;) {
        const uint8_t a = p[i++];
        if (a == 0) return false; // UI text must not contain embedded NUL.
        if (a < 0x80) continue;
        size_t extra = 0;
        uint32_t value = 0, minimum = 0;
        if (a >= 0xc2 && a <= 0xdf) { extra = 1; value = a & 31u; minimum = 0x80; }
        else if (a >= 0xe0 && a <= 0xef) { extra = 2; value = a & 15u; minimum = 0x800; }
        else if (a >= 0xf0 && a <= 0xf4) { extra = 3; value = a & 7u; minimum = 0x10000; }
        else return false;
        if (extra > n - i) return false;
        while (extra--) {
            const uint8_t b = p[i++];
            if ((b & 0xc0u) != 0x80u) return false;
            value = (value << 6) | (b & 63u);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
            return false;
    }
    return true;
}

struct Reader {
    const uint8_t* p;
    size_t left;
    bool Number(size_t n, uint32_t& v) {
        if (n > left) return false;
        v = Little(p, n); p += n; left -= n; return true;
    }
    bool Reason(Availability& v) {
        uint32_t n = 0;
        if (!Number(1, n) || n > 127) return false;
        v = static_cast<Availability>(n); return true;
    }
    bool Text(std::string& v) {
        uint32_t n = 0;
        if (!Number(2, n) || n > left || !ValidUtf8(p, n)) return false;
        v.assign(reinterpret_cast<const char*>(p), n);
        p += n; left -= n; return true;
    }
};

bool Decode(const uint8_t* data, size_t size, Snapshot& out)
{
    Reader r{data, size};
    Snapshot v;
    uint32_t n = 0;
    if (!r.Number(1, n) || n > 2) return false;
    v.acquisition = n;
    for (auto& check : v.checks) {
        if (!r.Number(1, n)) return false;
        check = {(n & 1u) != 0, static_cast<Availability>(n >> 1)};
    }
    for (auto& choice : v.choices) {
        if (!r.Number(1, n) || !r.Reason(choice.availability)) return false;
        choice.index = n == 255 ? -1 : static_cast<int>(n);
    }
    if (!r.Number(4, v.refreshHz) || !r.Number(1, n) || n > v.refreshChoices.size())
        return false;
    v.refreshCount = n;
    for (size_t i = 0; i < v.refreshCount; ++i)
        if (!r.Number(4, v.refreshChoices[i])) return false;
    // Fixed-choice bounds come from the same tables as the UI, rather
    // than a second set of counts that can drift as options are added.
    namespace Ui = ReflexProbeUi;
    const int limits[] = {
        static_cast<int>(v.refreshCount),
        static_cast<int>(std::size(Ui::Multipliers)),
        static_cast<int>(std::size(Ui::FgOffModes)),
        static_cast<int>(std::size(Ui::SyncIntervals)),
        static_cast<int>(std::size(Ui::CaptureModes))
    };
    static_assert(std::size(limits) == Ui::ChoiceCount);
    for (size_t i = 0; i < v.choices.size(); ++i)
        if (v.choices[i].index >= limits[i]) return false;
    if (!r.Reason(v.fpsAvailability)) return false;
    for (auto& text : v.texts)
        if (!r.Text(text)) return false;
    if (!r.Number(4, v.wrappedFunctionBits) || !r.Number(1, n) || n > 1) return false;
    v.forceApplyReflexAvailable = n != 0;
    if (!r.Number(1, n) || n > 1) return false;
    v.forceApplyFgAvailable = n != 0;
    if (!r.Number(1, v.fgMultiplierMax) ||
        !ReflexProbeProtocol::ValidFgMultiplierMax(v.fgMultiplierMax))
        return false;
    const auto multiplierIndex = v.choices[Ui::Index(Ui::Field::Multiplier) - Ui::LegacyCheckCount].index;
    if (multiplierIndex >= 0 && !ReflexProbeProtocol::ValidFgMultiplierChoice(
        static_cast<uint32_t>(multiplierIndex + 2), v.fgMultiplierMax))
        return false;
    if (!r.Number(1, n) || r.left != 0) return false;
    v.access = static_cast<Wire::Access>(n);
    if (!Wire::Approved(v.access)) return false;
    out = std::move(v);
    return true;
}
} // namespace

bool Stream::Commit(size_t count, Snapshot& latest, bool& updated,
    Wire::SettingResult* result, bool* snapshotBeforeResult, uint32_t* ping, bool established,
    std::string* liveLog, ReflexProbeFgInputStatus::Report* fgStatus, bool* fgUpdated)
{
    updated = false;
    if (fgUpdated) *fgUpdated = false;
    if (result) *result = {};
    if (ping) *ping = 0;
    if (snapshotBeforeResult) *snapshotBeforeResult = false;
    if (count > Space()) return false;
    used_ += count;
    size_t consumed = 0;
    while (used_ - consumed >= Wire::kHeaderBytes) {
        const uint8_t* p = bytes_.data() + consumed;
        Wire::FrameHeader header{};
        if (!Wire::ReadHeader(p, used_ - consumed, header)) return false;
        const auto type = header.type;
        const auto n = header.payload;
        if (type != Wire::kSnapshot && (type != Wire::kSettingResult || !result || n != 5) &&
            (type != Wire::kPing || !ping || n != Wire::kHeartbeatPayload) &&
            (type != Wire::kLiveLog || !liveLog) &&
            (type != Wire::kFgStatus || !fgStatus || n < Wire::kFgStatusPrefix ||
                n > Wire::kFgStatusMaxPayload))
            return false;
        const size_t frame = header.Size();
        if (frame > used_ - consumed) break;
        if (type == Wire::kSnapshot) {
            if (!Decode(p + Wire::kHeaderBytes, n, latest)) return false;
            updated = true;
        } else if (type == Wire::kPing) {
            if ((!established && !updated) || *ping) return false;
            *ping = Wire::GetLittle(p + Wire::kHeaderBytes, Wire::kHeartbeatPayload);
            if (!*ping) return false;
        } else if (type == Wire::kFgStatus) {
            if ((!established && !updated) || !Wire::DecodeFgStatus(p, frame, *fgStatus))
                return false;
            if (fgUpdated) *fgUpdated = true;
        } else if (type == Wire::kLiveLog) {
            if ((!established && !updated) || !ValidUtf8(p + Wire::kHeaderBytes, n))
                return false;
            liveLog->append(reinterpret_cast<const char*>(p + Wire::kHeaderBytes), n);
        } else {
            if (result->id || !Wire::DecodeSettingResult(p, frame, *result)) return false;
            if (snapshotBeforeResult) *snapshotBeforeResult = updated;
        }
        consumed += frame;
    }
    if (consumed) {
        used_ -= consumed;
        std::memmove(bytes_.data(), bytes_.data() + consumed, used_);
    }
    return true;
}

} // namespace Rpr
