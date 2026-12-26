#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ReflexProbeRemoteProtocol {

// Independent of the controller/DLL shared-memory protocol.
constexpr uint16_t kVersion = 10;
constexpr uint16_t kSnapshot = 1;
constexpr uint16_t kSettingRequest = 2;
constexpr uint16_t kSettingResult = 3;
constexpr uint16_t kPing = 4;
constexpr uint16_t kPong = 5;
constexpr uint16_t kLogSubscribe = 6;
constexpr uint16_t kLiveLog = 7;
constexpr uint16_t kFgStatusSubscribe = 8;
constexpr uint16_t kFgStatus = 9;
constexpr uint16_t kPort = 52191;
constexpr size_t kHeaderBytes = 12;
constexpr size_t kMaxPayload = 4096;
constexpr size_t kMaxFrame = kHeaderBytes + kMaxPayload;
constexpr size_t kMaxPeers = 8;
constexpr size_t kMaxPendingPeers = 4;
constexpr uint32_t kApprovalSeconds = 120;
constexpr uint32_t kInitialSnapshotSeconds = kApprovalSeconds + 5;
constexpr uint32_t kHeartbeatIntervalSeconds = 5;
constexpr uint32_t kHeartbeatDeadlineSeconds = 15;
constexpr uint32_t kHeartbeatReceiveSeconds = kHeartbeatIntervalSeconds + kHeartbeatDeadlineSeconds;
constexpr size_t kHeartbeatPayload = 4;
constexpr size_t kControlFrameBytes = kHeaderBytes + kHeartbeatPayload;
constexpr size_t kLogFramesPerPoll = 8;

// Explicit wire encoding shared by both endpoints; no native struct layout.
inline void PutLittle(uint8_t* p, uint32_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
inline uint32_t GetLittle(const uint8_t* p, size_t bytes)
{
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value |= static_cast<uint32_t>(p[i]) << (8 * i);
    return value;
}
inline void WriteHeader(uint8_t* p, uint16_t type, size_t payload)
{
    p[0] = 'R'; p[1] = 'P'; p[2] = 'R'; p[3] = '1';
    PutLittle(p + 4, kVersion, 2);
    PutLittle(p + 6, type, 2);
    PutLittle(p + 8, static_cast<uint32_t>(payload), 4);
}
struct FrameHeader {
    uint16_t type = 0;
    size_t payload = 0;
    size_t Size() const { return kHeaderBytes + payload; }
};
inline bool ReadHeader(const uint8_t* p, size_t available, FrameHeader& out)
{
    if (!p || available < kHeaderBytes || p[0] != 'R' || p[1] != 'P' ||
        p[2] != 'R' || p[3] != '1' || GetLittle(p + 4, 2) != kVersion)
        return false;
    const auto length = GetLittle(p + 8, 4);
    if (!length || length > kMaxPayload) return false;
    out = {static_cast<uint16_t>(GetLittle(p + 6, 2)), length};
    return true;
}
inline void WriteHeartbeat(uint8_t* p, uint16_t type, uint32_t id)
{
    WriteHeader(p, type, kHeartbeatPayload);
    PutLittle(p + kHeaderBytes, id, kHeartbeatPayload);
}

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
