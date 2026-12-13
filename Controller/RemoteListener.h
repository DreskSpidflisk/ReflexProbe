#pragma once

#include "../Common/RemoteEndpoint.h"

namespace ReflexProbeController {

// Controller-thread only. No network resources exist before Start.
bool StartRemoteListener(const ReflexProbeRemoteProtocol::Endpoint& endpoint, int& error);
void StopRemoteListener();
bool RemoteListening();
// Bounded nonblocking service. False denotes a listener failure.
bool PumpRemoteListener(int& error);

enum class RemotePeerState { None, Pending, Approved };
struct RemotePeerView {
    RemotePeerState state = RemotePeerState::None;
    uint64_t id = 0;
    wchar_t address[16]{};
};

// The ID identifies a particular accepted socket, not an IP address.
// A stale decision cannot approve a replacement connection.
RemotePeerView ReadRemotePeer();
bool ApproveRemotePeer(uint64_t id);
void DisconnectRemotePeer(uint64_t id);

} // namespace ReflexProbeController
