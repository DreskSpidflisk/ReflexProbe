#include <winsock2.h>
#include <ws2tcpip.h>

#include "ControllerInternal.h"
#include "ControllerView.h"
#include "RemoteListener.h"
#include "../Common/RemoteProtocol.h"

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
        !p.Text(v.syntheticLabel) || !p.Text(v.wrappedLabel) || !p.U32(v.wrappedFunctionBits))
        return false;

    const uint32_t payload = static_cast<uint32_t>(p.size - Wire::kHeaderBytes);
    for (unsigned i = 0; i < 4; ++i)
        p.data[8 + i] = static_cast<uint8_t>(payload >> (8 * i));
    return true;
}

struct Listener {
    SOCKET listening = INVALID_SOCKET;
    SOCKET peer = INVALID_SOCKET;
    Packet packet{};
    size_t sent = 0;
    ULONGLONG queuedAt = 0;
    ULONGLONG acceptedAt = 0;
    bool localOnly = true;
    RemotePeerView view{};
};

Listener* listener = nullptr;
constexpr ULONGLONG kSendDeadlineMs = 5000;
constexpr ULONGLONG kApprovalDeadlineMs = 60000;
uint64_t nextPeerId = 0;

void DropPeer()
{
    if (listener->peer != INVALID_SOCKET)
        closesocket(listener->peer);
    listener->peer = INVALID_SOCKET;
    listener->packet.size = 0;
    listener->sent = 0;
    listener->queuedAt = 0;
    listener->acceptedAt = 0;
    listener->view = {};
}

bool Nonblocking(SOCKET socket)
{
    u_long yes = 1;
    return ioctlsocket(socket, FIONBIO, &yes) == 0;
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
        listen(state->listening, 1) == SOCKET_ERROR) {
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
    DropPeer();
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

RemotePeerView ReadRemotePeer()
{
    return listener ? listener->view : RemotePeerView{};
}

bool ApproveRemotePeer(uint64_t id)
{
    if (!listener || listener->view.state != RemotePeerState::Pending ||
        listener->view.id != id)
        return false;
    if (GetTickCount64() - listener->acceptedAt >= kApprovalDeadlineMs) {
        DropPeer();
        return false;
    }
    listener->view.state = RemotePeerState::Approved;
    return true;
}

void DisconnectRemotePeer(uint64_t id)
{
    if (listener && listener->view.state != RemotePeerState::None &&
        listener->view.id == id)
        DropPeer();
}

bool PumpRemoteListener(int& error)
{
    error = 0;
    if (!listener)
        return true;

    // At most one accept, one receive probe and one send per poll.
    // There is no command parser, blocking I/O or network worker.
    sockaddr_in peerAddress{};
    int peerLength = static_cast<int>(sizeof(peerAddress));
    const SOCKET incoming = accept(listener->listening,
        reinterpret_cast<sockaddr*>(&peerAddress), &peerLength);
    if (incoming != INVALID_SOCKET) {
        const BOOL noDelay = TRUE;
        wchar_t peerText[16]{};
        if (listener->peer != INVALID_SOCKET ||
            peerAddress.sin_family != AF_INET ||
            !Wire::IsDevelopmentAddress(ntohl(peerAddress.sin_addr.s_addr)) ||
            !InetNtopW(AF_INET, &peerAddress.sin_addr, peerText, _countof(peerText)) ||
            !Nonblocking(incoming) ||
            setsockopt(incoming, IPPROTO_TCP, TCP_NODELAY,
                reinterpret_cast<const char*>(&noDelay), static_cast<int>(sizeof(noDelay))) == SOCKET_ERROR) {
            closesocket(incoming);
        } else {
            listener->peer = incoming;
            listener->acceptedAt = GetTickCount64();
            listener->view.id = ++nextPeerId;
            wcscpy_s(listener->view.address, peerText);
            listener->view.state = listener->localOnly ?
                RemotePeerState::Approved : RemotePeerState::Pending;
        }
    } else {
        const int result = WSAGetLastError();
        if (result != WSAEWOULDBLOCK && result != WSAECONNRESET) {
            error = result;
            return false;
        }
    }
    if (listener->peer == INVALID_SOCKET)
        return true;

    char byte = 0;
    const int received = recv(listener->peer, &byte, 1, 0);
    if (received >= 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
        // EOF, socket error, or any inbound application data.
        DropPeer();
        return true;
    }

    // A LAN peer receives no application data until the local user approves.
    if (listener->view.state == RemotePeerState::Pending) {
        if (GetTickCount64() - listener->acceptedAt >= kApprovalDeadlineMs)
            DropPeer();
        return true;
    }

    if (listener->sent == listener->packet.size) {
        Packet current{};
        if (!EncodeSnapshot(ReadControllerView(), current)) {
            DropPeer();
            return true;
        }
        if (current.size == listener->packet.size &&
            std::memcmp(current.data, listener->packet.data, current.size) == 0)
            return true;
        listener->packet = current;
        listener->sent = 0;
        listener->queuedAt = GetTickCount64();
    }

    if (GetTickCount64() - listener->queuedAt >= kSendDeadlineMs) {
        DropPeer();
        return true;
    }
    const int sent = send(listener->peer,
        reinterpret_cast<const char*>(listener->packet.data + listener->sent),
        static_cast<int>(listener->packet.size - listener->sent), 0);
    if (sent > 0)
        listener->sent += static_cast<size_t>(sent);
    else if (sent == 0 || WSAGetLastError() != WSAEWOULDBLOCK)
        DropPeer();
    return true;
}

} // namespace ReflexProbeController
