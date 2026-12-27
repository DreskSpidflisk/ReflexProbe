#include "../Common/RemoteSettings.h"
#include <cstdlib>
#include <iostream>

namespace W = ReflexProbeRemoteProtocol;
namespace Ui = ReflexProbeUi;
using F = Ui::Field;
using O = W::SettingOutcome;
void Require(bool result)
{
    if (!result) { std::cerr << "RPR settings test failed\n"; std::exit(1); }
}

int main()
{
    W::SettingFrame frame{};
    W::SettingRequest out{};
    for (size_t i = 0; i < Ui::FieldCount; ++i) {
        const auto field = static_cast<F>(i);
        const auto kind = Ui::Kind(field);
        if (kind == Ui::ControlKind::Numeric) continue;
        const uint32_t value = field == F::Multiplier ? 4u : field == F::Refresh ? 240u : 1u;
        const bool valid = Ui::IsDisplayedField(field);
        Require(W::EncodeSettingRequest({0x12345678u, field, value, {}}, frame) == valid);
        if (!valid) { Require(frame.size == 0); continue; }
        Require(frame.size == 21 && frame.bytes[4] == W::kVersion && frame.bytes[6] == 2 &&
            frame.bytes[8] == 9 && frame.bytes[12] == 0x78 && frame.bytes[15] == 0x12);
        Require(W::DecodeSettingRequest(frame.bytes.data(), frame.size, out));
        Require(out.id == 0x12345678u && out.field == field && out.value == value && out.fps.empty());
    }
    for (const auto text : {"0", "225.023", ".5", "5.", "+1e-3", "1E+4"}) {
        Require(W::EncodeSettingRequest({9, F::Fps, 0, text}, frame));
        Require(W::DecodeSettingRequest(frame.bytes.data(), frame.size, out));
        Require(out.id == 9 && out.field == F::Fps && out.fps == text);
    }
    for (const auto text : {"", ".", "+", "-1", "nan", "inf", "1x", "1e", "1e+", " 1", "1 ", "1,2"})
        Require(!W::EncodeSettingRequest({9, F::Fps, 0, text}, frame));
    std::array<char, 64> digits{}; digits.fill('1');
    Require(W::EncodeSettingRequest({9, F::Fps, 0, {digits.data(), 63}}, frame));
    Require(frame.size == W::kMaxSettingFrame);
    Require(!W::EncodeSettingRequest({9, F::Fps, 0, {digits.data(), 64}}, frame));
    Require(!W::EncodeSettingRequest({9, F::Fps, 0, std::string_view("1\0", 2)}, frame));
    Require(!W::EncodeSettingRequest({0, F::ReflexLimit, 1, {}}, frame));
    Require(!W::EncodeSettingRequest({1, F::ReflexLimit, 2, {}}, frame));
    Require(Ui::Index(F::ForceApplyReflex) == 31);
    Require(Ui::Index(F::SuppressSleep) == 32);
    Require(Ui::Index(F::ForceApplyFg) == 33);
    Require(Ui::CheckIndex(F::SuppressSleep) == 25);
    Require(W::EncodeSettingRequest({1, F::SuppressSleep, 0, {}}, frame));
    Require(W::DecodeSettingRequest(frame.bytes.data(), frame.size, out) && out.field == F::SuppressSleep && out.value == 0);
    Require(!W::EncodeSettingRequest({1, F::SuppressSleep, 2, {}}, frame));
    for (auto field : {F::ForceApplyReflex, F::ForceApplyFg}) {
        Require(W::EncodeSettingRequest({1, field, 1, {}}, frame));
        Require(frame.bytes[16] == Ui::Index(field));
        for (uint8_t invalid : {uint8_t(0), uint8_t(2)}) {
            auto malformed = frame; malformed.bytes[17] = invalid;
            Require(!W::DecodeSettingRequest(malformed.bytes.data(), malformed.size, out));
        }
        Require(!W::EncodeSettingRequest({1, field, 0, {}}, frame));
        Require(!W::EncodeSettingRequest({1, field, 2, {}}, frame));
    }
    Require(!W::EncodeSettingRequest({1, F::Hotkeys, 1, {}}, frame));
    Require(!W::EncodeSettingRequest({1, F::MenuOn, 1, {}}, frame));
    Require(!W::EncodeSettingRequest({1, F::Multiplier, 1, {}}, frame));
    Require(!W::EncodeSettingRequest({1, F::Multiplier, 7, {}}, frame));
    Require(!W::EncodeSettingRequest({1, F::CaptureMode, 3, {}}, frame));
    Require(W::EncodeSettingRequest({1, F::FgOffMode, Ui::FgModeOffChoice, {}}, frame));
    Require(W::DecodeSettingRequest(frame.bytes.data(), frame.size, out) &&
        out.field == F::FgOffMode && out.value == Ui::FgModeOffChoice);
    Require(!W::EncodeSettingRequest({1, F::FgOffMode, 3, {}}, frame));
    W::SettingFrame malformedMode{};
    // Encode a valid frame before modifying its index.
    Require(W::EncodeSettingRequest({1, F::FgOffMode, Ui::FgModeOffChoice, {}}, malformedMode));
    malformedMode.bytes[17] = 3;
    Require(!W::DecodeSettingRequest(malformedMode.bytes.data(), malformedMode.size, out));
    Require(!W::EncodeSettingRequest({1, F::SyncInterval, 5, {}}, frame));
    Require(W::EncodeSettingRequest({1, F::Refresh, 0, {}}, frame));
    Require(W::EncodeSettingRequest({1, F::MenuOff, 1, {}}, frame));
    const auto good = frame;
    size_t length = 0;
    Require(W::RequestFrameLength(good.bytes.data(), good.size, length) && length == good.size);
    for (size_t n = 0; n < W::kHeaderBytes; ++n)
        Require(!W::RequestFrameLength(good.bytes.data(), n, length));
    auto badHeader = good; badHeader.bytes[8] = 255;
    Require(!W::RequestFrameLength(badHeader.bytes.data(), badHeader.size, length));
    for (size_t n = 0; n < good.size; ++n)
        Require(!W::DecodeSettingRequest(good.bytes.data(), n, out));
    Require(!W::DecodeSettingRequest(nullptr, good.size, out));
    Require(!W::DecodeSettingRequest(good.bytes.data(), good.size + 1, out));
    for (size_t i : {size_t(0), size_t(4), size_t(6), size_t(8), size_t(16), size_t(17)}) {
        auto bad = good; bad.bytes[i] = 255;
        Require(!W::DecodeSettingRequest(bad.bytes.data(), bad.size, out));
    }
    auto zero = good; zero.bytes[12] = 0;
    Require(!W::DecodeSettingRequest(zero.bytes.data(), zero.size, out));
    for (unsigned i = 0; i <= static_cast<unsigned>(O::Failed); ++i) {
        W::SettingResult result{};
        Require(W::EncodeSettingResult({42, static_cast<O>(i)}, frame));
        Require(frame.size == 17 && frame.bytes[6] == 3 && frame.bytes[8] == 5);
        Require(W::DecodeSettingResult(frame.bytes.data(), frame.size, result));
        Require(result.id == 42 && result.outcome == static_cast<O>(i));
        Require(!W::DecodeSettingRequest(frame.bytes.data(), frame.size, out));
        for (size_t n = 0; n < frame.size; ++n)
            Require(!W::DecodeSettingResult(frame.bytes.data(), n, result));
        auto bad = frame; bad.bytes[16] = 255;
        Require(!W::DecodeSettingResult(bad.bytes.data(), bad.size, result));
        Require(result.id == 42 && result.outcome == static_cast<O>(i));
    }
    Require(!W::EncodeSettingResult({0, O::Accepted}, frame));
    Require(!W::EncodeSettingResult({1, static_cast<O>(255)}, frame));
    std::cout << "RPR settings codec tests passed\n";
}
