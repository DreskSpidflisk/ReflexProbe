#include "RecentRows.h"
#include <cstdlib>
#include <iostream>

namespace {
void Require(bool result)
{
    if (!result) {
        std::cerr << "RPR recent-row test failed\n";
        std::exit(1);
    }
}
}

int main()
{
    using namespace std::chrono_literals;
    namespace Ui = ReflexProbeUi;
    Require(Ui::ValidPresentation() && Ui::GroupCount == 4);
    Require(Ui::Groups[0].count == 6 && Ui::Groups[1].count == 6 &&
        Ui::Groups[2].count == 2 && Ui::Groups[3].count == 16);
    Require(Ui::ReflexFields[1] == Ui::Field::ReflexLimit &&
        Ui::ReflexFields[2] == Ui::Field::Refresh && Ui::ReflexFields[3] == Ui::Field::Fps);
    Require(Ui::PresentationFields[1] == Ui::Field::SyncOverride &&
        Ui::PresentationFields[2] == Ui::Field::SyncInterval);
    Require(Ui::FrameGenerationFields[8] == Ui::Field::MultiplierOverride &&
        Ui::FrameGenerationFields[9] == Ui::Field::Multiplier &&
        Ui::FrameGenerationFields[10] == Ui::Field::FgOffOverride &&
        Ui::FrameGenerationFields[11] == Ui::Field::FgOffMode);
    Require(std::string(Ui::ForceAuto.text) == "Force Auto to On" &&
        std::wstring(Ui::ForceAuto.wide) == L"Force Auto to On");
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
