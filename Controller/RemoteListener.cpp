#include <winsock2.h>
#include <ws2tcpip.h>

#include "ControllerInternal.h"
#include "ControllerView.h"
#include "RemoteListener.h"
#include "../Common/RemoteProtocol.h"
#include "../Common/RemoteAdmission.h"

#include <cstring>
#include <cwchar>
#include <new>

namespace ReflexProbeController {
namespace {

namespace Wire = ReflexProbeRemoteProtocol;

struct Packet {
    unsigned char data[Wire::kMaxFrame]{};
    size_t size = 0;

    bool Byte(uint8_t v)
    {
        if (size == sizeof(data))
            return false;
        data[size++] = v;
        return true;
    }

    bool U16(uint16_t v)
    {
        return Byte(static_cast<uint8_t>(v)) &&
            Byte(static_cast<uint8_t>(v >> 8));
    }

    bool U32(uint32_t v)
    {
        return U16(static_cast<uint16_t>(v)) &&
            U16(static_cast<uint16_t>(v >> 16));
    }

    bool Check(const CheckboxView& v)
    {
        return Byte(static_cast<uint8_t>((v.checked ? 1 : 0) |
            (Wire::ReasonCode(v.availability) << 1)));
    }

    bool Choice(const ChoiceView& v)
    {
        if (v.index < -1 || v.index > 254)
            return false;
        return Byte(static_cast<uint8_t>(v.index)) &&
            Byte(Wire::ReasonCode(v.availability));
    }

    bool Text(const wchar_t* text)
    {
        const int chars = static_cast<int>(std::wcslen(text));
        if (!chars)
            return U16(0);
        const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            text, chars, nullptr, 0, nullptr, nullptr);
        if (bytes <= 0 || bytes > 65535 ||
            !U16(static_cast<uint16_t>(bytes)) ||
            static_cast<size_t>(bytes) > sizeof(data) - size)
            return false;
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, chars,
                reinterpret_cast<char*>(data + size), bytes, nullptr, nullptr) != bytes)
            return false;
        size += static_cast<size_t>(bytes);
        return true;
    }
};

bool EncodeSnapshot(const ControllerView& v, Packet& p)
{
    if (!p.Byte('R') || !p.Byte('P') || !p.Byte('R') || !p.Byte('1') ||
        !p.U16(Wire::kVersion) || !p.U16(Wire::kSnapshot) || !p.U32(0) ||
        !p.Byte(static_cast<uint8_t>(v.acquisition)))
        return false;

    // Field order is the documented remote protocol, not native struct layout.
    const CheckboxView checks[] = {
        v.reflexProbing, v.overrideEnable, v.forceBoost, v.countReflexSleep,
        v.fgProbing, v.fgForceAutoOn, v.fgMultiplierOverride, v.fgOverrideOff,
        v.fgMenuOverride, v.fgMenuOff, v.fgMenuOn, v.fgRetentionOverride,
        v.fgRetentionOff, v.fgRetentionOn, v.fgGetState, v.fgInputTrace,
        v.fgSyntheticInputs, v.fgDetailedDiagnostics, v.presentationProbing,
        v.presentationSyncOverride, v.presentationTearingOverride,
        v.presentationTearingOff, v.presentationTearingOn, v.enableHotkeys
    };
    for (const auto& check : checks) {
        if (!p.Check(check))
            return false;
    }
    const ChoiceView choices[] = {
        v.overrideRefreshChoice, v.fgMultiplierChoice, v.fgOffModeChoice,
        v.presentationSyncChoice, v.captureMode
    };
    for (const auto& choice : choices) {
        if (!p.Choice(choice))
            return false;
    }
    if (v.refreshChoiceCount > _countof(v.refreshChoices) ||
        !p.U32(v.overrideRefreshHz) ||
        !p.Byte(static_cast<uint8_t>(v.refreshChoiceCount)))
        return false;
    for (unsigned i = 0; i < v.refreshChoiceCount; ++i) {
        if (!p.U32(v.refreshChoices[i]))
            return false;
    }
    if (!p.Byte(Wire::ReasonCode(v.overrideFpsAvailability)) ||
        !p.Text(v.overrideFps) || !p.Text(v.reflexLabel) ||
        !p.Text(v.fgLabel) || !p.Text(v.presentLabel) ||
        !p.Text(v.syntheticLabel) || !p.Text(v.wrappedLabel) || !p.U32(v.wrappedFunctionBits) ||
        !p.Byte(0)) // per-peer access byte is filled before sending
        return false;

    const uint32_t payload = static_cast<uint32_t>(p.size - Wire::kHeaderBytes);
    for (unsigned i = 0; i < 4; ++i)
        p.data[8 + i] = static_cast<uint8_t>(payload >> (8 * i));
    return true;
}

struct Peer {
    SOCKET socket = INVALID_SOCKET;
    Packet packet{};
    size_t sent = 0;
    ULONGLONG queuedAt = 0;
    ULONGLONG acceptedAt = 0;
    uint32_t ipv4 = 0;
    bool automatic = false;
    RemotePeerView view{};
};
struct Listener {
    SOCKET listening = INVALID_SOCKET;
    Peer peers[Wire::kMaxPeers]{};
    size_t first = 0;
    bool localOnly = true;
};
Listener* listener = nullptr;
constexpr ULONGLONG kSendDeadlineMs = 5000;
constexpr ULONGLONG kApprovalDeadlineMs = Wire::kApprovalSeconds * 1000ULL;
uint64_t nextPeerId = 0;

void DropPeer(Peer& peer)
{
    if (peer.socket != INVALID_SOCKET) closesocket(peer.socket);
    // No need to clear old packet bytes; size zero invalidates them.
    peer.socket = INVALID_SOCKET;
    peer.packet.size = 0;
    peer.sent = 0;
    peer.queuedAt = 0;
    peer.acceptedAt = 0;
    peer.ipv4 = 0;
    peer.automatic = false;
    peer.view = {};
}
Peer* FindPeer(uint64_t id)
{
    if (!listener || !id) return nullptr;
    for (auto& peer : listener->peers)
        if (peer.socket != INVALID_SOCKET && peer.view.id == id) return &peer;
    return nullptr;
}
bool Nonblocking(SOCKET socket)
{
    u_long yes = 1;
    return ioctlsocket(socket, FIONBIO, &yes) == 0;
}
bool AcceptOne(int& error)
{
    sockaddr_in address{};
    int length = static_cast<int>(sizeof(address));
    const SOCKET incoming = accept(listener->listening, reinterpret_cast<sockaddr*>(&address), &length);
    if (incoming == INVALID_SOCKET) {
        const int result = WSAGetLastError();
        if (result == WSAEWOULDBLOCK || result == WSAECONNRESET) return true;
        error = result;
        return false;
    }
    const uint32_t ip = ntohl(address.sin_addr.s_addr);
    Wire::AdmissionSlot slots[Wire::kMaxPeers]{};
    Peer* free = nullptr;
    for (size_t i = 0; i < Wire::kMaxPeers; ++i) {
        auto& peer = listener->peers[i];
        slots[i] = {peer.socket != INVALID_SOCKET, peer.ipv4, peer.view.access, peer.automatic};
        if (!slots[i].occupied && !free) free = &peer;
    }
    const auto admission = Wire::Admit(slots, ip, listener->localOnly);
    const BOOL noDelay = TRUE;
    wchar_t peerText[16]{};
    if (!free || admission == Wire::Admission::Reject ||
        address.sin_family != AF_INET || !Wire::IsDevelopmentAddress(ip) ||
        !InetNtopW(AF_INET, &address.sin_addr, peerText, _countof(peerText)) ||
        !Nonblocking(incoming) ||
        setsockopt(incoming, IPPROTO_TCP, TCP_NODELAY,
            reinterpret_cast<const char*>(&noDelay), static_cast<int>(sizeof(noDelay))) == SOCKET_ERROR) {
        closesocket(incoming);
        return true;
    }
    free->socket = incoming;
    free->acceptedAt = GetTickCount64();
    free->ipv4 = ip;
    free->automatic = admission == Wire::Admission::AutomaticReadOnly;
    free->view.id = ++nextPeerId;
    wcscpy_s(free->view.address, peerText);
    free->view.port = ntohs(address.sin_port);
    free->view.access = free->automatic ? Wire::Access::ReadOnly : Wire::Access::Pending;
    return true;
}
} // namespace

bool StartRemoteListener(const Wire::Endpoint& endpoint, int& error)
{
    error = 0;
    if (!Wire::IsDevelopmentAddress(endpoint.ipv4) || !endpoint.port) {
        error = WSAEINVAL;
        return false;
    }
    if (listener)
        return true;
    Listener* state = new (std::nothrow) Listener{};
    if (!state) {
        error = WSAENOBUFS;
        return false;
    }

    WSADATA data{};
    error = WSAStartup(MAKEWORD(2, 2), &data);
    if (error) {
        delete state;
        return false;
    }
    listener = state;
    if (data.wVersion != MAKEWORD(2, 2)) {
        error = WSAVERNOTSUPPORTED;
        StopRemoteListener();
        return false;
    }

    state->listening = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const BOOL exclusive = TRUE;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr.s_addr = htonl(endpoint.ipv4);
    state->localOnly = Wire::IsLoopback(endpoint.ipv4);
    if (state->listening == INVALID_SOCKET ||
        setsockopt(state->listening, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
            reinterpret_cast<const char*>(&exclusive), static_cast<int>(sizeof(exclusive))) == SOCKET_ERROR ||
        !Nonblocking(state->listening) ||
        bind(state->listening, reinterpret_cast<const sockaddr*>(&address),
            static_cast<int>(sizeof(address))) == SOCKET_ERROR ||
        listen(state->listening, static_cast<int>(Wire::kMaxPeers)) == SOCKET_ERROR) {
        error = WSAGetLastError();
        StopRemoteListener();
        return false;
    }
    return true;
}

void StopRemoteListener()
{
    if (!listener)
        return;
    for (auto& peer : listener->peers) DropPeer(peer);
    if (listener->listening != INVALID_SOCKET)
        closesocket(listener->listening);
    delete listener;
    listener = nullptr;
    WSACleanup();
}

bool RemoteListening()
{
    return listener != nullptr;
}

RemotePeersView ReadRemotePeers()
{
    RemotePeersView result{};
    if (listener) {
        for (const auto& peer : listener->peers)
            if (peer.socket != INVALID_SOCKET) result.peers[result.count++] = peer.view;
    }
    return result;
}
bool SetRemotePeerAccess(uint64_t id, Wire::Access access)
{
    auto* peer = FindPeer(id);
    if (!peer || !Wire::Approved(access)) return false;
    if (peer->view.access == Wire::Access::Pending &&
        GetTickCount64() - peer->acceptedAt >= kApprovalDeadlineMs) {
        DropPeer(*peer);
        return false;
    }
    peer->view.access = access;
    return true;
}
void DisconnectRemotePeer(uint64_t id)
{
    if (auto* peer = FindPeer(id)) DropPeer(*peer);
}
bool PumpRemoteListener(int& error)
{
    error = 0;
    if (!listener) return true;

    // Reap disconnected/expired peers before admission; no application
    // input is permitted, even for a peer designated read-write.
    const size_t first = listener->first;
    listener->first = (first + 1) % Wire::kMaxPeers;
    for (size_t i = 0; i < Wire::kMaxPeers; ++i) {
        auto& peer = listener->peers[(first + i) % Wire::kMaxPeers];
        if (peer.socket == INVALID_SOCKET) continue;
        char byte = 0;
        const int received = recv(peer.socket, &byte, 1, 0);
        if (received >= 0 || WSAGetLastError() != WSAEWOULDBLOCK ||
            (peer.view.access == Wire::Access::Pending &&
             GetTickCount64() - peer.acceptedAt >= kApprovalDeadlineMs))
            DropPeer(peer);
    }
    if (!AcceptOne(error)) return false;

    // Avoid even the temporary packet initialization with no approved peer.
    bool haveApproved = false;
    for (const auto& peer : listener->peers)
        if (peer.socket != INVALID_SOCKET && Wire::Approved(peer.view.access)) {
            haveApproved = true;
            break;
        }
    if (!haveApproved) return true;

    Packet common{};
    bool encoded = false, valid = false;
    for (size_t i = 0; i < Wire::kMaxPeers; ++i) {
        auto& peer = listener->peers[(first + i) % Wire::kMaxPeers];
        if (peer.socket == INVALID_SOCKET || !Wire::Approved(peer.view.access)) continue;
        if (peer.sent == peer.packet.size) {
            // Read/serialize the controller once, lazily, only if a peer
            // can accept a new frame. Keep each peer's partial frame immutable.
            if (!encoded) {
                valid = EncodeSnapshot(ReadControllerView(), common);
                encoded = true;
            }
            if (!valid) { DropPeer(peer); continue; }
            common.data[common.size - 1] = static_cast<uint8_t>(peer.view.access);
            if (common.size == peer.packet.size &&
                std::memcmp(common.data, peer.packet.data, common.size) == 0) continue;
            peer.packet = common;
            peer.sent = 0;
            peer.queuedAt = GetTickCount64();
        }
        if (GetTickCount64() - peer.queuedAt >= kSendDeadlineMs) {
            DropPeer(peer);
            continue;
        }
        const int sent = send(peer.socket,
            reinterpret_cast<const char*>(peer.packet.data + peer.sent),
            static_cast<int>(peer.packet.size - peer.sent), 0);
        if (sent > 0) peer.sent += static_cast<size_t>(sent);
        else if (sent == 0 || WSAGetLastError() != WSAEWOULDBLOCK) DropPeer(peer);
    }
    return true;
}

} // namespace ReflexProbeController
