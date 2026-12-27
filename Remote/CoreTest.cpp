#include "Connection.h"
#include "SettingView.h"
#include "../Common/FgInputStatusPresentation.h"
#include "../Common/RemoteEndpoint.h"
#include "../Common/RemoteAdmission.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

using Bytes = std::vector<uint8_t>;
void Require(bool result) { if (!result) { std::cerr << "RPR core test failed\n"; std::exit(1); } }
void Append(Bytes& b, uint32_t v, size_t n) { for (size_t i = 0; i < n; ++i) b.push_back(static_cast<uint8_t>(v >> (8*i))); }
Bytes Frame()
{
    Bytes b = {'R','P','R','1',static_cast<uint8_t>(ReflexProbeRemoteProtocol::kVersion),0,1,0,0,0,0,0,2};
    b.insert(b.end(), ReflexProbeUi::CheckCount, 1);
    b[14] = 5; // checked, locked
    b[15] = 14; // unchecked, unknown reason 7
    for (int i = 0; i < 5; ++i) { b.push_back(0); b.push_back(i == 1 ? 2 : 0); }
    Append(b, 165, 4); b.push_back(2); Append(b, 165, 4); Append(b, 0, 4); b.push_back(1);
    const char* texts[] = {"157.778", "Reflex: On \xe2\x86\x92 On + Boost", "FG", "Present", "Synthetic", "Wrapped"};
    for (auto t : texts) { const auto n = std::strlen(t); Append(b, static_cast<uint32_t>(n), 2); b.insert(b.end(), t, t+n); }
    Append(b, 0x20000001u, 4); b.push_back(1); b.push_back(0); b.push_back(6); b.push_back(1);
    const auto n = static_cast<uint32_t>(b.size()-12);
    for (size_t i = 0; i < 4; ++i) b[8+i] = static_cast<uint8_t>(n >> (8*i));
    return b;
}
bool Feed(Rpr::Stream& s, const Bytes& b, Rpr::Snapshot& v, bool& updated)
{
    Require(b.size() <= s.Space()); std::memcpy(s.WritePtr(), b.data(), b.size());
    return s.Commit(b.size(), v, updated);
}
// Exercise the actual snapshot stream, not just a manually populated view.
void TestFgModeSnapshot()
{
    namespace Ui = ReflexProbeUi;
    namespace Wire = ReflexProbeRemoteProtocol;
    using F = Ui::Field;
    constexpr size_t checkStart = Wire::kHeaderBytes + 1;
    constexpr size_t choiceStart = checkStart + Ui::CheckCount;
    constexpr auto choiceOffset = [](F field) {
        return choiceStart + 2 * (Ui::Index(field) - Ui::LegacyCheckCount);
    };
    const size_t modeOffset = choiceOffset(F::FgOffMode);
    Rpr::Stream stream;
    Rpr::Snapshot snapshot;
    bool updated = false;
    auto on = Frame();
    on.back() = static_cast<uint8_t>(Wire::Access::ReadWrite);
    on[checkStart + Ui::CheckIndex(F::Synthetic)] = 4; // unchecked, acquisition locked
    on[modeOffset] = 1; // On (Always)
    Require(Feed(stream, on, snapshot, updated) && updated);
    const auto view = [&](F field) {
        return Rpr::ViewSetting(snapshot, field, Rpr::ChoicesFor(snapshot, field));
    };
    Require(view(F::FgOffMode).text == "On (Always)");

    // Controller returned the changed snapshot followed by acceptance of
    // the edit: the exact exchange that previously disconnected Remote.
    auto off = on;
    off[modeOffset] = 2;
    off[checkStart + Ui::CheckIndex(F::ForceAuto)] = 3; // checked, unavailable
    off[checkStart + Ui::CheckIndex(F::MultiplierOverride)] = 3;
    off[choiceOffset(F::Multiplier) + 1] = 1; // unavailable
    Wire::SettingFrame response{};
    Require(Wire::EncodeSettingResult({17, Wire::SettingOutcome::Accepted}, response));
    Bytes combined = off;
    combined.insert(combined.end(), response.bytes.begin(), response.bytes.begin() + response.size);
    std::memcpy(stream.WritePtr(), combined.data(), combined.size());
    Wire::SettingResult result{};
    bool snapshotBeforeResult = false;
    Require(stream.Commit(combined.size(), snapshot, updated, &result, &snapshotBeforeResult));
    Require(updated && snapshotBeforeResult && !stream.Pending() &&
        result.id == 17 && result.outcome == Wire::SettingOutcome::Accepted);
    Require(view(F::FgOffMode).selected == 2 && view(F::FgOffMode).text == "Off");
    Require(Rpr::CanEditSetting(snapshot, view(F::FgOffMode), true, false));
    Require(view(F::ForceAuto).selected == 1 &&
        !Rpr::CanEditSetting(snapshot, view(F::ForceAuto), true, false));
    Require(view(F::MultiplierOverride).selected == 1 &&
        !Rpr::CanEditSetting(snapshot, view(F::MultiplierOverride), true, false));
    Require(!Rpr::CanEditSetting(snapshot, view(F::Multiplier), true, false));

    // Read-only peers must accept the same Off snapshot; switching back
    // to an On choice on the same stream must recover normal controls.
    auto readOnly = off;
    readOnly.back() = static_cast<uint8_t>(Wire::Access::ReadOnly);
    Require(Feed(stream, readOnly, snapshot, updated) && updated &&
        view(F::FgOffMode).text == "Off" &&
        !Rpr::CanEditSetting(snapshot, view(F::FgOffMode), true, false));
    on[modeOffset] = 0;
    Require(Feed(stream, on, snapshot, updated) && updated &&
        view(F::FgOffMode).text == "On (After Success)" &&
        Rpr::CanEditSetting(snapshot, view(F::ForceAuto), true, false));

    // Controller normalized a previously selected 6X to 4X; the snapshot
    // retains all five visible items but marks the two high choices inactive.
    auto high = on;
    high[choiceOffset(F::Multiplier)] = 4;
    high[choiceOffset(F::Multiplier) + 1] = 0;
    Require(Feed(stream, high, snapshot, updated) && updated &&
        view(F::Multiplier).text == "6X");
    auto limited = high;
    limited[choiceOffset(F::Multiplier)] = 2;
    limited[limited.size() - 2] = 4;
    Require(Feed(stream, limited, snapshot, updated) && updated &&
        snapshot.fgMultiplierMax == 4 && view(F::Multiplier).text == "4X");
    const auto restricted = Rpr::ChoicesFor(snapshot, F::Multiplier);
    Require(restricted.size() == 5 && restricted[2].enabled &&
        !restricted[3].enabled && !restricted[4].enabled);
    limited.back() = static_cast<uint8_t>(Wire::Access::ReadOnly);
    Require(Feed(stream, limited, snapshot, updated) && updated &&
        !Rpr::CanEditSetting(snapshot, view(F::Multiplier), true, false));
    auto inconsistent = limited;
    inconsistent[choiceOffset(F::Multiplier)] = 4;
    Require(!Feed(stream, inconsistent, snapshot, updated));
    stream.Reset();
    auto invalidMax = limited;
    invalidMax[invalidMax.size() - 2] = 5;
    Require(!Feed(stream, invalidMax, snapshot, updated));
    stream.Reset();
    // The next target/idle snapshot restores all five options without
    // restoring the previous 6X selection.
    limited[limited.size() - 2] = 6;
    limited[Wire::kHeaderBytes] = 0;
    Require(Feed(stream, limited, snapshot, updated) && updated &&
        view(F::Multiplier).text == "4X" &&
        Rpr::ChoicesFor(snapshot, F::Multiplier).back().enabled);

    // Every fixed-choice index is exercised on the wire, including the
    // no-selection sentinel and the first out-of-range index.
    const struct { F field; int count; } choices[] = {
        {F::Refresh, 2}, {F::Multiplier, 5}, {F::FgOffMode, 3},
        {F::SyncInterval, 5}, {F::CaptureMode, 3}
    };
    for (const auto& choice : choices) {
        const auto offset = choiceOffset(choice.field);
        const auto index = Ui::Index(choice.field) - Ui::LegacyCheckCount;
        for (int n = 0; n < choice.count; ++n) {
            auto valid = on; valid[offset] = static_cast<uint8_t>(n);
            Require(Feed(stream, valid, snapshot, updated) && updated &&
                snapshot.choices[index].index == n);
        }
        auto none = on; none[offset] = 255;
        Require(Feed(stream, none, snapshot, updated) && updated &&
            snapshot.choices[index].index == -1);
        auto invalid = on; invalid[offset] = static_cast<uint8_t>(choice.count);
        Require(!Feed(stream, invalid, snapshot, updated));
        stream.Reset();
    }
}

void TestDiagnosticTagProjection()
{
    namespace Model = ReflexProbeFgInputStatus;
    using Model::DiagnosticExtraTagBit;
    using Model::Lifetime;
    constexpr uint32_t ids[] = {7, 8, 14, 40, 42, 58, 68};
    for (size_t i = 0; i < 7; ++i)
        Require(DiagnosticExtraTagBit(ids[i], 69) == (1u << (8 + i)));
    Require(DiagnosticExtraTagBit(68, 68) == 0x80 &&
        DiagnosticExtraTagBit(69, 69) == 0x80 &&
        !DiagnosticExtraTagBit(68) && !DiagnosticExtraTagBit(69) &&
        !DiagnosticExtraTagBit(69, 68) && !DiagnosticExtraTagBit(999, 69));
    struct Masks {
        uint32_t tagMask = 0, nonNullMask = 0, nullMask = 0;
        uint32_t nowMask = 0, evaluateMask = 0, presentMask = 0, uninspected = 0;
    };
    // Modern: depth plus raw 69 (UI alpha), RR 68, and duplicate albedo.
    const Masks original{0x81, 0x81, 0, 0, 0, 0x81, 4};
    auto projected = original;
    Model::DiagnosticTagProjection projection{};
    projection.originalCount = 1;
    projection.Record(DiagnosticExtraTagBit(69, 69), true, Lifetime::UntilPresent);
    projection.Record(DiagnosticExtraTagBit(68, 69), true, Lifetime::UntilEvaluate);
    projection.Record(DiagnosticExtraTagBit(7, 69), true, Lifetime::OnlyNow);
    projection.Record(DiagnosticExtraTagBit(7, 69), false, Lifetime::UntilPresent);
    projection.Apply(projected);
    Require(projected.tagMask == 0x4181 && projected.nonNullMask == 0x4181 &&
        projected.nullMask == 0x100 && projected.nowMask == 0x100 &&
        projected.evaluateMask == 0x4000 && projected.presentMask == 0x181 &&
        projected.uninspected == 1);
    Require(original.tagMask == 0x81 && original.uninspected == 4);
    // Older SDK: 68 is UI alpha, 69 remains uninspected.
    projected = original;
    Model::DiagnosticTagProjection old{};
    old.originalCount = 1;
    old.Record(DiagnosticExtraTagBit(68, 68), false, Lifetime::OnlyNow);
    old.Apply(projected);
    Require(projected.tagMask == 0x81 && projected.nonNullMask == 1 &&
        projected.nullMask == 0x80 && projected.nowMask == 0x80 &&
        projected.presentMask == 1 && projected.uninspected == 4);
    // Unknown version: never infer either meaning from an ambiguous ID.
    projected = original;
    Model::DiagnosticTagProjection unknown{};
    unknown.originalCount = 1;
    unknown.Apply(projected);
    Require(projected.tagMask == 1 && projected.nonNullMask == 1 &&
        projected.presentMask == 1 && projected.uninspected == 5);
}

void TestFgPresentation()
{
    namespace Model = ReflexProbeFgInputStatus;
    ReflexProbeFgInputPresentation::View view;
    Model::Report report{};
    Require(!view.Detailed() && view.ColumnCount() == 3);
    Require(std::string(view.ColumnName(2)) == "Effective");
    const auto checkWidths = [&]() {
        for (int width : {200, 685, 1000}) {
            int total = 0;
            for (size_t i = 0; i < view.ColumnCount(); ++i)
                total += view.ColumnWidth(i, width);
            Require(total == width);
        }
    };
    checkWidths();
    Require(view.SetReport(report) && view.Rows().empty());
    Require(view.Summary() == "FG Input Status Disabled");
    Require(!view.SetReport(report));
    report.activity = Model::Activity::Waiting;
    Require(view.SetReport(report) && view.Rows().empty());
    report.activity = Model::Activity::Observed;
    report.count = 1;
    auto& viewport = report.viewports[0];
    viewport.id = 7;
    viewport.fgOptionsSeen = 1;
    viewport.frameKnown = viewport.frameTagsSeen = viewport.legacyTagsSeen = 1;
    viewport.frameTags[0].game = {Model::State::ExplicitNull, Model::Lifetime::UntilPresent, 0};
    viewport.frameTags[0].effective = {Model::State::Synthetic, Model::Lifetime::UntilPresent, 0};
    Require(view.SetReport(report) && view.Summary().empty());
    Require(view.Rows().size() == 33 && view.Rows()[0].section);
    Require(view.Rows()[0].cells[0] == "Viewport 7 - Frame tags");
    Require(view.Rows()[1].cells[0] == "Common constants");
    Require(view.Rows()[2].cells[1] == "No pointer" && view.Rows()[2].cells[2] == "Synthetic");
    Require(view.Rows()[3].cells[1] == "Unknown");
    Require(view.Rows()[17].cells[0] == "Viewport 7 - Legacy tags (latest)");
    Require(view.Rows()[16].cells[0] == "Responsivity mask" &&
        view.Rows()[16].cells[1] == "Unknown" && view.Rows()[32].cells[0] == "Responsivity mask");
    Require(!view.SetReport(report));
    Require(view.SetDetailed(true) && view.ColumnCount() == 5);
    Require(std::string(view.ColumnName(2)) == "Game lifetime");
    checkWidths();
    Require(view.Rows().size() == 36 && view.Rows()[2].cells[0] == "Viewport 7");
    Require(view.Rows()[2].cells[1] == "FG options seen");
    Require(view.Rows()[5].cells[1] == "No pointer" && view.Rows()[5].cells[3] == "Synthetic");
    Require(view.Rows()[5].cells[2] == "Until present" && view.Rows()[5].cells[4] == "Until present");
    Require(view.Rows()[20].cells[0] == "Legacy tags (latest)");
    Require(!view.SetDetailed(true) && !view.SetReport(report));
    viewport.frameTags[0].effective.stale = 1;
    Require(view.SetReport(report) && view.Rows()[5].cells[3] == "Synthetic (stale)");
    Require(view.SetDetailed(false) && view.Rows()[2].cells[2] == "Synthetic (stale)");
    report.observationGap = report.viewportOverflow = 1;
    Require(view.SetReport(report) && view.Summary() == "Observation gap | Viewport limit reached");
    viewport.frameTagsSeen = 0;
    Require(view.SetReport(report) && view.Rows().size() == 17);
    Require(view.Rows()[0].cells[0] == "Viewport 7 - Legacy tags (latest)");
    Require(view.SetMessage("Disconnected") && view.Rows().empty());
    Require(view.SetDetailed(true) && view.Summary() == "Disconnected" && view.Rows().empty());
    Require(!view.SetMessage("Disconnected") && view.SetReport(report));
    Require(view.Detailed());
}

int main()
{
    TestDiagnosticTagProjection();
    TestFgPresentation();
    TestFgModeSnapshot();
    const auto frame = Frame(); Rpr::Stream s; Rpr::Snapshot v; bool updated = false;
    for (size_t i = 0; i < frame.size(); ++i) {
        Require(Feed(s, {frame[i]}, v, updated)); Require(updated == (i+1 == frame.size()));
    }
    Require(s.Pending() == 0 && v.acquisition == 2 && v.checks[23].checked && v.choices[0].availability == Rpr::Availability::Available && v.refreshCount == 2 && v.refreshChoices[0] == 165 && v.texts[1] == "Reflex: On \xe2\x86\x92 On + Boost");
    Require(v.checks[ReflexProbeUi::CheckIndex(ReflexProbeUi::Field::SuppressSleep)].checked);
    Require(v.checks[1].availability == Rpr::Availability::Locked && v.checks[1].checked);
    Require(static_cast<unsigned>(v.checks[2].availability) == 7 && !v.checks[2].checked);
    Require(v.choices[1].availability == Rpr::Availability::Locked);
    Require(v.fpsAvailability == Rpr::Availability::Unavailable && v.wrappedFunctionBits == 0x20000001u && v.forceApplyReflexAvailable && !v.forceApplyFgAvailable);
    Bytes pair = frame; pair.insert(pair.end(), frame.begin(), frame.end());
    Require(Feed(s, pair, v, updated) && updated && !s.Pending());
    for (size_t index : {size_t(0), size_t(4), size_t(6), size_t(9), size_t(12), size_t(13 + ReflexProbeUi::CheckCount + 1), frame.size()-9, frame.size()-4, frame.size()-3, frame.size()-2}) {
        auto bad = frame; bad[index] = 255; s.Reset(); Require(!Feed(s, bad, v, updated));
    }
    auto v1 = frame; v1[4] = 1; s.Reset(); Require(!Feed(s, v1, v, updated));
    auto v2 = frame; v2[4] = 2; s.Reset(); Require(!Feed(s, v2, v, updated));
    auto v3 = frame; v3[4] = 3; s.Reset(); Require(!Feed(s, v3, v, updated));
    auto v4 = frame; v4[4] = 4; s.Reset(); Require(!Feed(s, v4, v, updated));
    auto v5 = frame; v5[4] = 5; s.Reset(); Require(!Feed(s, v5, v, updated));
    auto v6 = frame; v6[4] = 6; s.Reset(); Require(!Feed(s, v6, v, updated));
    for (uint8_t old : {uint8_t(7), uint8_t(8), uint8_t(9), uint8_t(10), uint8_t(11)}) {
        auto incompatible = frame; incompatible[4] = old; s.Reset();
        Require(!Feed(s, incompatible, v, updated));
    }
    auto fgOnly = frame; fgOnly[fgOnly.size()-4] = 0; fgOnly[fgOnly.size()-3] = 1; s.Reset();
    Require(Feed(s, fgOnly, v, updated) && updated && !v.forceApplyReflexAvailable && v.forceApplyFgAvailable);
    auto both = fgOnly; both[both.size()-4] = 1; s.Reset();
    Require(Feed(s, both, v, updated) && updated && v.forceApplyReflexAvailable && v.forceApplyFgAvailable);
    auto unavailable = fgOnly; unavailable[unavailable.size()-3] = 0; s.Reset();
    Require(Feed(s, unavailable, v, updated) && updated && !v.forceApplyReflexAvailable && !v.forceApplyFgAvailable);
    auto rw = frame; rw.back() = 2; s.Reset();
    Require(Feed(s, rw, v, updated) && updated && v.access == ReflexProbeRemoteProtocol::Access::ReadWrite);
    for (uint8_t access : {uint8_t(0), uint8_t(3), uint8_t(255)}) {
        auto bad = frame; bad.back() = access; s.Reset(); Require(!Feed(s, bad, v, updated));
    }
    s.Reset(); auto shortFrame = frame; shortFrame.pop_back();
    Require(Feed(s, shortFrame, v, updated) && !updated && s.Pending() == shortFrame.size());
    Require(Feed(s, {frame.back()}, v, updated) && updated && !s.Pending());
    using namespace ReflexProbeRemoteProtocol;
    Require(v.access == Access::ReadOnly);
    SettingFrame resultFrame{};
    Require(EncodeSettingResult({7, SettingOutcome::Accepted}, resultFrame));
    SettingResult result{};
    Bytes combined = frame;
    combined.insert(combined.end(), resultFrame.bytes.begin(),
        resultFrame.bytes.begin() + resultFrame.size);
    s.Reset();
    for (size_t i = 0; i < combined.size(); ++i) {
        *s.WritePtr() = combined[i];
        Require(s.Commit(1, v, updated, &result));
        Require(updated == (i + 1 == frame.size()));
        Require(result.id == (i + 1 == combined.size() ? 7u : 0u));
    }
    s.Reset();
    std::memcpy(s.WritePtr(), combined.data(), combined.size());
    bool snapshotBeforeResult = false;
    Require(s.Commit(combined.size(), v, updated, &result, &snapshotBeforeResult) && updated &&
        result.id == 7 && result.outcome == SettingOutcome::Accepted && !s.Pending() && snapshotBeforeResult);
    Bytes reversed(resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size);
    reversed.insert(reversed.end(), frame.begin(), frame.end());
    s.Reset();
    std::memcpy(s.WritePtr(), reversed.data(), reversed.size());
    Require(s.Commit(reversed.size(), v, updated, &result, &snapshotBeforeResult) && updated &&
        result.id == 7 && !snapshotBeforeResult);
    Bytes duplicate = combined;
    duplicate.insert(duplicate.end(), resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size);
    s.Reset();
    std::memcpy(s.WritePtr(), duplicate.data(), duplicate.size());
    Require(!s.Commit(duplicate.size(), v, updated, &result));
    s.Reset();
    Require(!Feed(s, Bytes(resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size), v, updated));
    Require(v.access == Access::ReadOnly);
    // FG status has a separate subscription and update flag; semantic
    // projection excludes changing timestamps and explicit frame numbers.
    namespace Fg = ReflexProbeFgInputStatus;
    Fg::RawState raw{};
    auto& vp = raw.viewports[0];
    vp.used = vp.fgOptionsSeen = vp.frameKnown = vp.frameTagsSeen = 1;
    vp.id = 7;
    vp.frame = 99;
    auto* ahead = Fg::FindConstantFrame(vp, 101);
    Require(ahead != nullptr);
    Fg::Assign(ahead->values, Fg::State::Game, Fg::Lifetime::Unknown, false, 100);
    Require(Fg::Project(raw, 100).viewports[0].constants.game.state == Fg::State::Unknown);
    auto* matching = Fg::FindConstantFrame(vp, 99);
    Require(matching != nullptr);
    Fg::Assign(matching->values, Fg::State::Game, Fg::Lifetime::Unknown, false, 100);
    Require(Fg::Project(raw, 100).viewports[0].constants.game.state == Fg::State::Game);
    Require(Fg::FindConstantFrame(vp, 100) != nullptr);
    Fg::Assign(Fg::FindConstantFrame(vp, 100)->values, Fg::State::Game, Fg::Lifetime::Unknown, false, 200);
    Require(Fg::NewerFrame(0, UINT32_MAX) && !Fg::NewerFrame(99, 100));
    vp.frameTags[0] = {{Fg::State::ExplicitNull, Fg::Lifetime::UntilPresent, 100},
                       {Fg::State::Synthetic, Fg::Lifetime::UntilPresent, 100}};
    static_assert(kFgStatusViewportBytes == 67 && kFgStatusMaxPayload == 541);
    vp.legacyTagsSeen = 1;
    Fg::Assign(vp.frameTags[14], Fg::State::Game, Fg::Lifetime::OnlyNow, false, 100);
    Fg::Assign(vp.legacyTags[8], Fg::State::ExplicitNull, Fg::Lifetime::UntilEvaluate, false, 100);
    FgStatusFrame statusFrame{}, unchanged{};
    Require(EncodeFgStatus(Fg::Project(raw, 101), statusFrame));
    vp.frame = 100;
    vp.frameTags[0].game.tick = vp.frameTags[0].effective.tick = 200;
    vp.frameTags[14].game.tick = vp.frameTags[14].effective.tick = 200;
    vp.legacyTags[8].game.tick = vp.legacyTags[8].effective.tick = 200;
    Require(EncodeFgStatus(Fg::Project(raw, 201), unchanged) &&
        statusFrame.size == unchanged.size && statusFrame.bytes == unchanged.bytes);
    Fg::Report status{};
    Require(DecodeFgStatus(statusFrame.bytes.data(), statusFrame.size, status) &&
        status.count == 1 && status.viewports[0].id == 7 &&
        status.viewports[0].frameTags[0].game.state == Fg::State::ExplicitNull &&
        status.viewports[0].frameTags[0].effective.state == Fg::State::Synthetic &&
        status.viewports[0].legacyTags[0].effective.state == Fg::State::Unknown &&
        status.viewports[0].frameTags[14].game.state == Fg::State::Game &&
        status.viewports[0].frameTags[14].effective.lifetime == Fg::Lifetime::OnlyNow &&
        status.viewports[0].legacyTags[8].game.state == Fg::State::ExplicitNull &&
        status.viewports[0].legacyTags[8].effective.lifetime == Fg::Lifetime::UntilEvaluate);
    auto invalid = status;
    invalid.viewports[0].frameTags[14].game.state = Fg::State::TagOnly;
    FgStatusFrame rejected{};
    Require(!EncodeFgStatus(invalid, rejected));
    // Reject the same invalid high-index value on the incoming wire.
    auto invalidWire = statusFrame;
    invalidWire.bytes[kHeaderBytes + kFgStatusPrefix + 7 + 2 * 14] = 4;
    Require(!DecodeFgStatus(invalidWire.bytes.data(), invalidWire.size, status));
    Require(EncodeFgStatus(Fg::Project(raw, 1200), unchanged) &&
        DecodeFgStatus(unchanged.bytes.data(), unchanged.size, status) &&
        status.viewports[0].frameTags[0].effective.stale);
    auto badStatus = statusFrame;
    badStatus.bytes[kHeaderBytes + 2] = 9;
    Require(!DecodeFgStatus(badStatus.bytes.data(), badStatus.size, status));
    s.Reset();
    bool fgUpdated = false;
    for (size_t i = 0; i < statusFrame.size; ++i) {
        *s.WritePtr() = statusFrame.bytes[i];
        Require(s.Commit(1, v, updated, &result, nullptr, nullptr, true, nullptr,
            &status, &fgUpdated));
        Require(!updated && fgUpdated == (i + 1 == statusFrame.size));
    }
    s.Reset();
    Require(!Feed(s, Bytes(statusFrame.bytes.begin(), statusFrame.bytes.begin() + statusFrame.size), v, updated));
    // Mixed server frames: snapshot/result, heartbeat and log batches
    // share one stream, without a log update looking like config change.
    Bytes pingFrame(kControlFrameBytes);
    WriteHeartbeat(pingFrame.data(), kPing, 42);
    const std::string text = "line one\r\nline two \xe2\x86\x92\r\n";
    Bytes logFrame(kHeaderBytes + text.size());
    WriteHeader(logFrame.data(), kLiveLog, text.size());
    std::memcpy(logFrame.data() + kHeaderBytes, text.data(), text.size());
    auto mixed = combined;
    mixed.insert(mixed.end(), pingFrame.begin(), pingFrame.end());
    mixed.insert(mixed.end(), logFrame.begin(), logFrame.end());
    mixed.insert(mixed.end(), statusFrame.bytes.begin(), statusFrame.bytes.begin() + statusFrame.size);
    mixed.insert(mixed.end(), logFrame.begin(), logFrame.end());
    uint32_t ping = 0;
    std::string log;
    s.Reset();
    std::memcpy(s.WritePtr(), mixed.data(), mixed.size());
    Require(s.Commit(mixed.size(), v, updated, &result, &snapshotBeforeResult,
        &ping, true, &log, &status, &fgUpdated) && updated && fgUpdated && snapshotBeforeResult &&
        result.id == 7 && ping == 42 && log == text + text && !s.Pending());
    s.Reset();
    log.clear();
    for (size_t i = 0; i < logFrame.size(); ++i) {
        *s.WritePtr() = logFrame[i];
        Require(s.Commit(1, v, updated, &result, nullptr, &ping, true, &log));
        Require(!updated && !result.id && !ping);
    }
    Require(log == text && !s.Pending());
    s.Reset();
    for (size_t i = 0; i < pingFrame.size(); ++i) {
        *s.WritePtr() = pingFrame[i];
        Require(s.Commit(1, v, updated, &result, nullptr, &ping, true));
        Require(!updated && ping == (i + 1 == pingFrame.size() ? 42u : 0u));
    }
    // Pre-approval, unsolicited log, wrong direction, zero/duplicate ping,
    // invalid lengths and malformed UTF-8 all fail closed.
    auto checkBad = [&](const Bytes& bytes, bool established, std::string* destination) {
        s.Reset();
        std::memcpy(s.WritePtr(), bytes.data(), bytes.size());
        Require(!s.Commit(bytes.size(), v, updated, &result, nullptr,
            &ping, established, destination));
    };
    checkBad(pingFrame, false, nullptr);
    checkBad(logFrame, false, &log);
    checkBad(logFrame, true, nullptr);
    Bytes pongFrame(kControlFrameBytes);
    WriteHeartbeat(pongFrame.data(), kPong, 42);
    checkBad(pongFrame, true, nullptr);
    auto zeroPing = pingFrame;
    PutLittle(zeroPing.data() + kHeaderBytes, 0, kHeartbeatPayload);
    checkBad(zeroPing, true, nullptr);
    auto duplicatePing = pingFrame;
    duplicatePing.insert(duplicatePing.end(), pingFrame.begin(), pingFrame.end());
    checkBad(duplicatePing, true, nullptr);
    auto shortPing = pingFrame;
    PutLittle(shortPing.data() + 8, 3, 4);
    checkBad(shortPing, true, nullptr);
    auto badLog = logFrame;
    badLog[kHeaderBytes] = 0xff;
    checkBad(badLog, true, &log);
    badLog = logFrame;
    badLog[kHeaderBytes] = 0;
    checkBad(badLog, true, &log);
    s.Reset();
    log.clear();
    Bytes maximum(kMaxFrame, 'x');
    WriteHeader(maximum.data(), kLiveLog, kMaxPayload);
    std::memcpy(s.WritePtr(), maximum.data(), maximum.size());
    Require(s.Commit(maximum.size(), v, updated, &result, nullptr, &ping, true, &log)
        && !updated && log.size() == kMaxPayload && !s.Pending());
    AdmissionSlot slots[kMaxPeers]{};
    Require(Admit(slots, 1, true) == Admission::AutomaticReadOnly);
    slots[0] = {true, 1, Access::ReadOnly, true};
    Require(Admit(slots, 1, true) == Admission::Pending);
    slots[1] = {true, 1, Access::Pending, false};
    Require(Admit(slots, 1, true) == Admission::Reject);
    Require(Admit(slots, 2, false) == Admission::Pending);
    slots[2] = {true, 2, Access::Pending, false};
    slots[3] = {true, 3, Access::Pending, false};
    slots[4] = {true, 4, Access::Pending, false};
    Require(Admit(slots, 5, false) == Admission::Reject);
    slots[1].access = Access::ReadWrite;
    Require(Admit(slots, 1, true) == Admission::Pending);
    for (size_t i = 0; i < kMaxPeers; ++i) slots[i] = {true, 1, Access::ReadOnly, false};
    Require(Admit(slots, 2, false) == Admission::Reject);
    Endpoint endpoint{};
    Require(ParseEndpoint("127.0.0.1", "52191", endpoint) &&
        endpoint.ipv4 == 0x7f000001u && endpoint.port == 52191);
    Require(ParseEndpoint("192.168.0.68", "1", endpoint) &&
        endpoint.ipv4 == 0xc0a80044u && endpoint.port == 1);
    Require(ParseEndpoint("10.255.0.1", "65535", endpoint));
    Require(ParseEndpoint("172.16.0.1", "52191", endpoint));
    Require(ParseEndpoint("172.31.255.254", "52191", endpoint));
    Require(ParseBindEndpoint("0.0.0.0", "52191", endpoint) &&
        endpoint.ipv4 == 0 && endpoint.port == 52191);
    Require(ParseBindEndpoint("127.0.0.1", "1", endpoint));
    Require(ParseBindEndpoint("192.168.1.10", "65535", endpoint));
    Require(ParseBindEndpoint("203.0.113.9", "52191", endpoint) &&
        endpoint.ipv4 == 0xcb007109u);
    Require(!ParseBindEndpoint("0.0.0.0", "0", endpoint));
    Require(!ParseBindEndpoint("0.0.0.00", "52191", endpoint));
    Require(ParseEndpoint("203.0.113.9", "52191", endpoint) &&
        endpoint.ipv4 == 0xcb007109u && endpoint.port == 52191);
    Require(ParseEndpoint("100.64.0.1", "52191", endpoint));
    Require(ParseEndpoint("172.32.0.1", "52191", endpoint));
    AdmissionSlot publicSlots[kMaxPeers]{};
    Require(Admit(publicSlots, 0xcb007109u, false) == Admission::Pending);
    for (const char* host : {"", "localhost", "0.0.0.0",
            "192.168.0.256", "192.168.00.1", "192.168.1", "192.168.0.1 ",
            "192.168.0.1.2", "192.168..1", "::1", "99999999999999999999.0.0.1"})
        Require(!ParseEndpoint(host, "52191", endpoint));
    for (const char* host : {"localhost", "example.com", "game-server.example.com.",
            "host-123", "1-2", "a.b", "xn--bcher-kva.example"})
        Require(IsHostname(host));
    for (const char* host : {"", ".", "example..com", "-host.example",
            "host-.example", "host.example..", "host:52191", "host name",
            "https://example.com", "::1", "127.0.0.1", "192.168.0.256"})
        Require(!IsHostname(host));
    const std::string longLabel(64, 'a');
    Require(!IsHostname(longLabel.c_str()));
    Require(IsHostname(std::string(63, 'a').c_str()));
    for (const char* port : {"", "0", "65536", "-1", "52191 ", "99999999999999999", "abc"})
        Require(!ParseEndpoint("127.0.0.1", port, endpoint));
    Rpr::Connection connection; Require(!connection.Active());
    Require(!connection.Start("0.0.0.0", "52191") && !connection.Active());
    Require(!connection.Start("127.0.0.1", "0") && !connection.Active());
    connection.Stop();
    std::cout << "RPR core tests passed\n";
}
