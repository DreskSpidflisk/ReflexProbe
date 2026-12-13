#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ReflexProbeRemoteProtocol {

// Independent of the controller/DLL shared-memory protocol.
constexpr uint16_t kVersion = 1;
constexpr uint16_t kSnapshot = 1;
constexpr uint16_t kPort = 52191;
constexpr size_t kHeaderBytes = 12;
constexpr size_t kMaxPayload = 4096;
constexpr size_t kMaxFrame = kHeaderBytes + kMaxPayload;

} // namespace ReflexProbeRemoteProtocol
