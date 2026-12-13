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
