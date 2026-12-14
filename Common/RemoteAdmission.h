#pragma once
#include "RemoteProtocol.h"

namespace ReflexProbeRemoteProtocol {

struct AdmissionSlot {
    bool occupied = false;
    uint32_t ipv4 = 0;
    Access access = Access::Pending;
    bool automatic = false;
};
enum class Admission { Reject, Pending, AutomaticReadOnly };

// Admission is a bounded examination of the current inventory, not
// historical IP tracking. Approved clients do not count as pending.
constexpr Admission Admit(const AdmissionSlot (&slots)[kMaxPeers],
    uint32_t ipv4, bool loopbackListener)
{
    size_t occupied = 0, pending = 0;
    bool samePending = false, automatic = false;
    for (const auto& slot : slots) {
        if (!slot.occupied) continue;
        ++occupied;
        if (slot.access == Access::Pending) {
            ++pending;
            if (slot.ipv4 == ipv4) samePending = true;
        }
        if (slot.automatic) automatic = true;
    }
    if (occupied == kMaxPeers) return Admission::Reject;
    if (loopbackListener && !automatic && !samePending)
        return Admission::AutomaticReadOnly;
    if (samePending || pending >= kMaxPendingPeers) return Admission::Reject;
    return Admission::Pending;
}

} // namespace ReflexProbeRemoteProtocol
