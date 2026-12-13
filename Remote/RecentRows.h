#pragma once

#include "../Common/ControlDescriptions.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <string>

namespace Rpr {

// Presentation-only state: one independent deadline per displayed row.
class RecentRows {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static constexpr std::size_t Count = ReflexProbeUi::FieldCount;
    static constexpr auto Duration = std::chrono::milliseconds(1500);

    void Observe(std::size_t index, const std::string& line, bool baseline, Time now)
    {
        if (baseline) {
            deadlines_[index] = {};
        } else if (lines_[index] != line) {
            deadlines_[index] = now + Duration;
        }
        lines_[index] = line;
    }

    bool Bold(std::size_t index) const { return deadlines_[index] != Time{}; }

    bool Expire(Time now)
    {
        bool changed = false;
        for (auto& deadline : deadlines_) {
            if (deadline != Time{} && now >= deadline) {
                deadline = {};
                changed = true;
            }
        }
        return changed;
    }

    void Clear() { deadlines_.fill(Time{}); }

private:
    std::array<std::string, Count> lines_{};
    std::array<Time, Count> deadlines_{};
};

} // namespace Rpr
