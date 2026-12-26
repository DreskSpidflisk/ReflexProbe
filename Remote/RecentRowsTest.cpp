#include "RecentRows.h"
#include "Presentation.h"
#include "../Common/WrappedFunctions.h"
#include <cstdlib>
#include <iostream>

namespace {
void RequireImpl(bool result, const char* expression, int line)
{
    if (!result) {
        std::cerr << "RPR recent-row test failed at line " << line
            << ": " << expression << '\n';
        std::exit(1);
    }
}
}

#define Require(expression) RequireImpl((expression), #expression, __LINE__)

int main()
{
    using namespace std::chrono_literals;
    namespace Ui = ReflexProbeUi;
    Require(Ui::ValidPresentation() && Ui::GroupCount == 4);
    Require(std::string(Ui::Groups[0].title) == "Reflex" &&
        std::string(Ui::Groups[1].title) == "Presentation (DXGI)");
    Require(Ui::Groups[0].count == 7 && Ui::Groups[1].count == 6 &&
        Ui::Groups[2].count == 2 && Ui::Groups[3].count == 18);
    Require(Ui::ReflexFields[1] == Ui::Field::ForceApplyReflex &&
        Ui::ReflexFields[2] == Ui::Field::ReflexLimit &&
        Ui::ReflexFields[3] == Ui::Field::Refresh && Ui::ReflexFields[4] == Ui::Field::Fps);
    Require(Ui::PresentationFields[1] == Ui::Field::SyncOverride &&
        Ui::PresentationFields[2] == Ui::Field::SyncInterval);
    Require(Ui::FrameGenerationFields[1] == Ui::Field::ForceApplyFg &&
        Ui::FrameGenerationFields[9] == Ui::Field::FgOffOverride &&
        Ui::FrameGenerationFields[10] == Ui::Field::FgOffMode &&
        Ui::FrameGenerationFields[11] == Ui::Field::MultiplierOverride &&
        Ui::FrameGenerationFields[12] == Ui::Field::Multiplier);
    Require(std::string(Ui::ForceAuto.text) == "Force Auto to On" &&
        std::wstring(Ui::ForceAuto.wide) == L"Force Auto to On");
    namespace P = Rpr::Presentation;
    Require(P::RowCount(0) == 5 && P::RowCount(1) == 4 &&
        P::RowCount(2) == 1 && P::RowCount(3) == 14);
    Require(P::HeadingField(Ui::Groups[0]) == Ui::Field::ReflexProbing &&
        P::HeadingField(Ui::Groups[1]) == Ui::Field::PresentationProbing &&
        P::HeadingField(Ui::Groups[2]) == Ui::Field::Count &&
        P::HeadingField(Ui::Groups[3]) == Ui::Field::FgProbing);
    size_t displayed = 0;
    for (const auto& group : Ui::Groups) {
        const auto heading = P::HeadingField(group);
        if (heading != Ui::Field::Count) {
            Require(P::DisplayField(heading) && !P::PanelRow(group, heading));
            Require(Ui::Kind(heading) == Ui::ControlKind::Checkbox);
            ++displayed;
        }
        for (size_t i = 0; i < group.count; ++i)
            if (P::PanelRow(group, group.fields[i])) ++displayed;
    }
    Require(displayed == 27); // ordinary rows and headings; actions are separate
    Require(P::DisplayField(Ui::Field::ForceApplyReflex) &&
        !P::PanelRow(Ui::Groups[0], Ui::Field::ForceApplyReflex));
    Require(P::DisplayField(Ui::Field::ForceApplyFg) &&
        !P::PanelRow(Ui::Groups[3], Ui::Field::ForceApplyFg));
    Require(P::HeadingAction(Ui::Groups[0]) == Ui::Field::ForceApplyReflex &&
        P::HeadingAction(Ui::Groups[1]) == Ui::Field::Count &&
        P::HeadingAction(Ui::Groups[2]) == Ui::Field::Count &&
        P::HeadingAction(Ui::Groups[3]) == Ui::Field::ForceApplyFg);
    Require(!P::DisplayField(Ui::Field::Hotkeys));
    Require(Ui::ValidControlKinds());
    using K = Ui::ControlKind;
    std::size_t checks = 0, choices = 0, numeric = 0, radios = 0, continuations = 0, hidden = 0, actions = 0;
    for (std::size_t i = 0; i < Ui::FieldCount; ++i) {
        const auto field = static_cast<Ui::Field>(i);
        switch (Ui::Kind(field)) {
        case K::Checkbox: ++checks; break;
        case K::Choice: ++choices; break;
        case K::Numeric: ++numeric; break;
        case K::Radio: ++radios; break;
        case K::RadioContinuation: ++continuations; break;
        case K::Hidden: ++hidden; break;
        case K::Action: ++actions; break;
        default: Require(false);
        }
        Require(P::DisplayField(field) == Ui::IsDisplayedField(field));
    }
    Require(checks == 18 && choices == 5 && numeric == 1 &&
        radios == 3 && continuations == 3 && hidden == 1 && actions == 2);
    Require(Ui::Kind(Ui::Field::Hotkeys) == K::Hidden);
    Require(Ui::Kind(Ui::Field::CaptureMode) == K::Choice);
    Require(Ui::Kind(Ui::Field::Fps) == K::Numeric);
    Require(Ui::Kind(Ui::Field::Count) == K::Invalid &&
        !P::DisplayField(Ui::Field::Count));
    for (const auto& pair : P::RadioPairs) {
        Require(P::DisplayField(pair.off) && !P::DisplayField(pair.on));
        Require(P::FindRadio(pair.off) == &pair && P::FindRadio(pair.on) == &pair);
    }
    Require(std::string(P::RadioValue(true, false)) == "Off");
    Require(std::string(P::RadioValue(false, true)) == "On");
    Require(std::string(P::RadioValue(false, false)) == "(none)");
    Require(std::string(P::RadioValue(true, true)) == "(invalid)");
    Require(P::NameColumns(0) == P::NameColumns(1) &&
        P::NameColumns(1) == P::NameColumns(2));
    Require(P::FormatRow(3, Ui::Field::MenuOff, "Off", ReflexProbeRemoteProtocol::Availability::Unavailable).find("Menu Detection") != std::string::npos);
    Require(P::FormatRow(3, Ui::Field::MenuOff, "Off", ReflexProbeRemoteProtocol::Availability::Unavailable).find("[unavailable]") != std::string::npos);
    Require(P::MaximumOperationalHeight(650, 30, 480, 100, 180) == 140);
    Require(P::MaximumOperationalHeight(500, 30, 480, 100, 180) == 100);
    Require(P::MaximumOperationalHeight(1000, 30, 480, 100, 180) == 180);
    namespace Wire = ReflexProbeRemoteProtocol;
    using A = Wire::Availability;
    Require(Wire::ResolveAvailability(false, false) == A::Unavailable);
    Require(Wire::ResolveAvailability(false, true) == A::Unavailable);
    Require(Wire::ResolveAvailability(true, true) == A::Locked);
    Require(Wire::ResolveAvailability(true, false) == A::Available);
    Require(Wire::CombineAvailability(A::Locked, A::Locked) == A::Locked);
    Require(Wire::CombineAvailability(A::Locked, A::Unavailable) == A::Unavailable);
    Require(!Wire::IsAvailable(static_cast<A>(127)));
    Require(P::FormatRow(3, Ui::Field::MenuOff, "Off", A::Locked).find("[locked]") != std::string::npos);
    Require(P::FormatRow(3, Ui::Field::MenuOff, "Off", static_cast<A>(127)).find("[unavailable]") != std::string::npos);
    Require(ReflexProbeProtocol::WrappedFunctionCount == 30);
    for (unsigned i = 0; i < ReflexProbeProtocol::WrappedFunctionCount; ++i) {
        const std::string name = ReflexProbeProtocol::kWrappedFunctionNamesUtf8[i];
        Require(std::wstring(name.begin(), name.end()) == ReflexProbeProtocol::kWrappedFunctionNames[i]);
    }
    Rpr::RecentRows rows;
    const auto t = Rpr::RecentRows::Time{} + 10s;
    for (std::size_t i = 0; i < Rpr::RecentRows::Count; ++i) {
        rows.Observe(i, "Off", true, t);
        Require(!rows.Bold(i));
    }
    rows.Observe(0, "On", false, t);
    rows.Observe(1, "Off [unavailable]", false, t + 500ms);
    Require(rows.Bold(0) && rows.Bold(1) && !rows.Bold(2));
    rows.Observe(0, "On", false, t + 1s);
    Require(!rows.Expire(t + 1499ms));
    Require(rows.Expire(t + 1500ms) && !rows.Bold(0) && rows.Bold(1));
    rows.Observe(1, "Off", false, t + 1600ms);
    Require(!rows.Expire(t + 2s) && rows.Bold(1));
    Require(rows.Expire(t + 3100ms) && !rows.Bold(1));
    rows.Observe(2, "On", false, t + 4s);
    rows.Observe(2, "Off", true, t + 4100ms);
    Require(!rows.Bold(2));
    rows.Observe(3, "On", false, t + 5s);
    rows.Clear();
    Require(!rows.Bold(3) && !rows.Expire(t + 10s));
    std::cout << "RPR recent-row tests passed\n";
}
