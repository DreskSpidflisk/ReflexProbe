#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ReflexProbeRemoteProtocol {

// Independent of the controller/DLL shared-memory protocol.
constexpr uint16_t kVersion = 4;
constexpr uint16_t kSnapshot = 1;
constexpr uint16_t kSettingRequest = 2;
constexpr uint16_t kSettingResult = 3;
constexpr uint16_t kPort = 52191;
constexpr size_t kHeaderBytes = 12;
constexpr size_t kMaxPayload = 4096;
constexpr size_t kMaxFrame = kHeaderBytes + kMaxPayload;
constexpr size_t kMaxPeers = 8;
constexpr size_t kMaxPendingPeers = 4;
constexpr uint32_t kApprovalSeconds = 120;
constexpr uint32_t kInitialSnapshotSeconds = kApprovalSeconds + 5;

// Pending is local admission state only; snapshots carry ReadOnly or ReadWrite.
enum class Access : uint8_t { Pending = 0, ReadOnly = 1, ReadWrite = 2 };
constexpr bool Approved(Access a) { return a == Access::ReadOnly || a == Access::ReadWrite; }

// Seven bits are reserved for availability reason codes. Unknown
// reasons are non-editable and do not require a framing revision.
enum class Availability : uint8_t { Available = 0, Unavailable = 1, Locked = 2 };
constexpr Availability ResolveAvailability(bool prerequisites, bool lifecycleLocked)
{
    return !prerequisites ? Availability::Unavailable :
        lifecycleLocked ? Availability::Locked : Availability::Available;
}
constexpr bool IsAvailable(Availability reason) { return reason == Availability::Available; }
constexpr uint8_t ReasonCode(Availability reason) { return static_cast<uint8_t>(reason); }
constexpr Availability CombineAvailability(Availability a, Availability b)
{
    if (a == b) return a;
    if (IsAvailable(a)) return b;
    if (IsAvailable(b)) return a;
    return Availability::Unavailable;
}
constexpr const char* AvailabilitySuffix(Availability reason)
{
    switch (reason) {
    case Availability::Available: return "";
    case Availability::Locked: return "  [locked]";
    default: return "  [unavailable]";
    }
}

} // namespace ReflexProbeRemoteProtocol
