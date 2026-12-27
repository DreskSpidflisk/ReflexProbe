#pragma once

#include "../Common/RemoteProtocol.h"
#include "../Common/RemoteSettings.h"
#include "../Common/FgInputStatusWire.h"
#include <array>
#include <string>

namespace Rpr {

using ReflexProbeRemoteProtocol::Availability;
struct Check { bool checked = false; Availability availability = Availability::Unavailable; };
struct Choice { int index = -1; Availability availability = Availability::Unavailable; };
struct Snapshot {
    unsigned acquisition = 0;
    std::array<Check, ReflexProbeUi::CheckCount> checks{};
    std::array<Choice, ReflexProbeUi::ChoiceCount> choices{};
    uint32_t refreshHz = 0;
    std::array<uint32_t, 11> refreshChoices{};
    size_t refreshCount = 0;
    Availability fpsAvailability = Availability::Unavailable;
    std::array<std::string, 6> texts{};
    uint32_t wrappedFunctionBits = 0;
    bool forceApplyReflexAvailable = false;
    bool forceApplyFgAvailable = false;
    uint32_t fgMultiplierMax = 6; // Controller-provided per-item maximum
    ReflexProbeRemoteProtocol::Access access = ReflexProbeRemoteProtocol::Access::Pending;
};

// Bounded stream assembly; accepts split/coalesced TCP frames. A complete
// snapshot replaces the output only after all fields have been validated.
class Stream {
public:
    uint8_t* WritePtr() { return bytes_.data() + used_; }
    size_t Space() const { return bytes_.size() - used_; }
    size_t Pending() const { return used_; }
    void Reset() { used_ = 0; }
    bool Commit(size_t count, Snapshot& latest, bool& updated,
        ReflexProbeRemoteProtocol::SettingResult* result = nullptr,
        bool* snapshotBeforeResult = nullptr,
        uint32_t* ping = nullptr, bool established = false,
        std::string* liveLog = nullptr,
        ReflexProbeFgInputStatus::Report* fgStatus = nullptr, bool* fgUpdated = nullptr);
private:
    std::array<uint8_t, ReflexProbeRemoteProtocol::kMaxFrame> bytes_{};
    size_t used_ = 0;
};

} // namespace Rpr
