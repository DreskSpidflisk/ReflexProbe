#pragma once

#include "../Common/RemoteEndpoint.h"
#include "../Common/RemoteProtocol.h"
#include "../Common/RemoteSettings.h"

namespace ReflexProbeController {

// Controller-thread only. No network resources exist before Start.
bool StartRemoteListener(const ReflexProbeRemoteProtocol::Endpoint& endpoint, int& error);
void StopRemoteListener();
bool RemoteListening();
bool PumpRemoteListener(int& error);
// Controller-thread only; caller checks current peer permission.
ReflexProbeRemoteProtocol::SettingOutcome ApplyRemoteSetting(
    const ReflexProbeRemoteProtocol::SettingRequest& request);

struct RemotePeerView {
    uint64_t id = 0;
    wchar_t address[16]{};
    uint16_t port = 0;
    ReflexProbeRemoteProtocol::Access access = ReflexProbeRemoteProtocol::Access::Pending;
};
struct RemotePeersView {
    RemotePeerView peers[ReflexProbeRemoteProtocol::kMaxPeers]{};
    size_t count = 0;
};

// IDs identify particular accepted sockets, not IP addresses or array slots.
RemotePeersView ReadRemotePeers();
bool SetRemotePeerAccess(uint64_t id, ReflexProbeRemoteProtocol::Access access);
void DisconnectRemotePeer(uint64_t id);

} // namespace ReflexProbeController
