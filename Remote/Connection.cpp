#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif
#include "Connection.h"
#include "../Common/RemoteEndpoint.h"
#include <chrono>

namespace Rpr {
namespace {
using Clock = std::chrono::steady_clock;
namespace Wire = ReflexProbeRemoteProtocol;
#ifdef _WIN32
using Socket = SOCKET;
using SockLen = int;
constexpr Socket Invalid = INVALID_SOCKET;
int Error() { return WSAGetLastError(); }
bool Pending(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
bool Interrupted(int e) { return e == WSAEINTR; }
bool PeerReset(int e) { return e == WSAECONNRESET; }
void Close(Socket s) { closesocket(s); }
bool Nonblocking(Socket s) { u_long yes = 1; return ioctlsocket(s, FIONBIO, &yes) == 0; }
#else
using Socket = int;
using SockLen = socklen_t;
constexpr Socket Invalid = -1;
int Error() { return errno; }
bool Pending(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINPROGRESS; }
bool Interrupted(int e) { return e == EINTR; }
bool PeerReset(int e) { return e == ECONNRESET; }
void Close(Socket s) { close(s); }
bool Nonblocking(Socket s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif
std::string ErrorText(const char* prefix, int e) { return std::string(prefix) + " (" + std::to_string(e) + ")"; }
} // namespace

struct Connection::Impl {
    Socket socket = Invalid;
    bool connecting = false, initial = true;
    Clock::time_point deadline = Clock::now() + std::chrono::seconds(5);
    Stream stream;
    Wire::Access access = Wire::Access::Pending;
    Wire::SettingFrame request{};
    size_t sent = 0;
    uint32_t nextId = 0, outstanding = 0;
    bool snapshotAfterSend = false;
    Clock::time_point requestDeadline{};
    Wire::SettingResult result{};
    uint8_t pong[Wire::kControlFrameBytes]{};
    size_t pongSent = Wire::kControlFrameBytes;
    Clock::time_point heartbeatDeadline{};
    uint8_t subscribe[Wire::kHeaderBytes + 1]{};
    size_t subscribeSent = 0;
    bool logRequested = false;
    uint8_t fgSubscribe[Wire::kHeaderBytes + 1]{};
    size_t fgSubscribeSent = 0;
    bool fgRequested = false;
#ifdef _WIN32
    bool started = false;
#endif
    ~Impl() {
        if (socket != Invalid) Close(socket);
#ifdef _WIN32
        if (started) WSACleanup();
#endif
    }
};

Connection::Connection() = default;
Connection::~Connection() = default;

bool Connection::Fail(const std::string& reason)
{
    status_ = reason;
    if (impl_ && impl_->outstanding && impl_->sent &&
        reason.find("outcome unknown") == std::string::npos)
        status_ += " | setting outcome unknown";
    impl_.reset();
    return false;
}

bool Connection::Start(const char* host, const char* port)
{
    if (impl_) return true;
    Wire::Endpoint endpoint{};
    if (!Wire::ParsePort(port, endpoint.port)) return Fail("Invalid port");
    const bool numeric = Wire::ParseIpv4(host, endpoint.ipv4);
    if ((numeric && !endpoint.ipv4) || (!numeric && !Wire::IsHostname(host)))
        return Fail("Invalid IPv4 address or hostname");
    impl_ = std::make_unique<Impl>();
#ifdef _WIN32
    WSADATA data{};
    const int startup = WSAStartup(MAKEWORD(2, 2), &data);
    if (startup) return Fail(ErrorText("WSAStartup failed", startup));
    impl_->started = true;
    if (data.wVersion != MAKEWORD(2, 2)) return Fail("Winsock 2.2 unavailable");
#endif
    // Resolve only on explicit Connect, after Winsock initialization.
    // Numeric destinations bypass DNS; the controller/wire remain IPv4.
    if (!numeric) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* addresses = nullptr;
        const int result = getaddrinfo(host, nullptr, &hints, &addresses);
        if (result) return Fail(ErrorText("Hostname resolution failed", result));
        endpoint.ipv4 = 0;
        for (const auto* entry = addresses; entry; entry = entry->ai_next) {
            if (entry->ai_family != AF_INET || !entry->ai_addr ||
                entry->ai_addrlen < sizeof(sockaddr_in)) continue;
            const auto* v4 = reinterpret_cast<const sockaddr_in*>(entry->ai_addr);
            endpoint.ipv4 = ntohl(v4->sin_addr.s_addr);
            if (endpoint.ipv4) break;
        }
        if (addresses) freeaddrinfo(addresses);
        if (!endpoint.ipv4) return Fail("Hostname has no IPv4 address");
    }
    auto& c = *impl_;
    // The TCP connection deadline starts after name resolution.
    c.deadline = Clock::now() + std::chrono::seconds(5);
    c.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (c.socket == Invalid) return Fail(ErrorText("Socket failed", Error()));
#ifndef _WIN32
    if (c.socket >= FD_SETSIZE) return Fail("Socket exceeds select capacity");
#endif
    if (!Nonblocking(c.socket)) return Fail(ErrorText("Nonblocking setup failed", Error()));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr.s_addr = htonl(endpoint.ipv4);
    if (connect(c.socket, reinterpret_cast<const sockaddr*>(&address), static_cast<SockLen>(sizeof(address))) != 0) {
        const int error = Error();
        if (!Pending(error)) return Fail(ErrorText("Connect failed", error));
        c.connecting = true;
    }
    if (!c.connecting) c.deadline = Clock::now() + std::chrono::seconds(ReflexProbeRemoteProtocol::kInitialSnapshotSeconds);
    status_ = c.connecting ? "Connecting" : "Awaiting approval";
    return true;
}

void Connection::Stop() { impl_.reset(); status_ = "Disconnected"; }

bool Connection::RequestSetting(ReflexProbeUi::Field field, uint32_t value, std::string_view fps)
{
    if (!impl_ || impl_->initial || impl_->connecting ||
        impl_->access != Wire::Access::ReadWrite || impl_->outstanding || impl_->result.id)
        return false;
    auto& c = *impl_;
    if (++c.nextId == 0) ++c.nextId;
    if (!Wire::EncodeSettingRequest({c.nextId, field, value, fps}, c.request)) return false;
    c.outstanding = c.nextId;
    c.sent = 0;
    c.snapshotAfterSend = false;
    c.requestDeadline = Clock::now() + std::chrono::seconds(15);
    return true;
}
bool Connection::SettingPending() const { return impl_ && impl_->outstanding != 0; }
bool Connection::TakeSettingResult(Wire::SettingResult& result)
{
    if (!impl_ || !impl_->result.id) return false;
    result = impl_->result;
    impl_->result = {};
    return true;
}

bool Connection::Poll(Snapshot& latest, bool& updated, std::string* liveLog,
    ReflexProbeFgInputStatus::Report* fgStatus, bool* fgUpdated)
{
    updated = false;
    if (fgUpdated) *fgUpdated = false;
    if (liveLog) liveLog->clear();
    if (!impl_) return false;
    auto& c = *impl_;
    if (c.initial && Clock::now() >= c.deadline)
        return Fail(c.connecting ? "Connection timed out" : "Approval timed out");
    if (c.connecting) {
        fd_set writes, errors;
        FD_ZERO(&writes); FD_ZERO(&errors);
        FD_SET(c.socket, &writes); FD_SET(c.socket, &errors);
        timeval timeout{};
#ifdef _WIN32
        const int ready = select(0, nullptr, &writes, &errors, &timeout);
#else
        const int ready = select(c.socket + 1, nullptr, &writes, &errors, &timeout);
#endif
        if (ready < 0) {
            const int e = Error();
            return Interrupted(e) ? true : Fail(ErrorText("Connect poll failed", e));
        }
        if (!ready) return true;
        int result = 0;
        SockLen length = static_cast<SockLen>(sizeof(result));
        if (getsockopt(c.socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&result), &length) != 0)
            return Fail(ErrorText("Connect status failed", Error()));
        if (result) return Fail(ErrorText("Connect failed", result));
        c.connecting = false;
        c.deadline = Clock::now() + std::chrono::seconds(ReflexProbeRemoteProtocol::kInitialSnapshotSeconds);
        status_ = "Awaiting approval";
    }
    const auto now = Clock::now();
    if (c.outstanding && now >= c.requestDeadline)
        return Fail("Setting request timed out; outcome unknown");
    if (!c.initial && now >= c.heartbeatDeadline)
        return Fail("Server heartbeat timed out");

    if (c.logRequested && !liveLog) return Fail("Live log destination removed");
    if (!c.initial && liveLog && !c.logRequested) {
        Wire::WriteHeader(c.subscribe, Wire::kLogSubscribe, 1);
        c.subscribe[Wire::kHeaderBytes] = 1;
        c.logRequested = true;
    }

    if (c.fgRequested && !fgStatus) return Fail("FG status destination removed");
    if (!c.initial && fgStatus && !c.fgRequested) {
        Wire::WriteHeader(c.fgSubscribe, Wire::kFgStatusSubscribe, 1);
        c.fgSubscribe[Wire::kHeaderBytes] = 1;
        c.fgRequested = true;
    }

    // Finish an in-flight frame before selecting a new one. Pending pong
    // takes precedence over a new setting; subscribing is lowest priority.
    const bool requestPending = c.outstanding && c.sent < c.request.size;
    const bool pongPending = c.pongSent < Wire::kControlFrameBytes;
    const bool subscribePending = c.logRequested && c.subscribeSent < sizeof(c.subscribe);
    const bool fgPending = c.fgRequested && c.fgSubscribeSent < sizeof(c.fgSubscribe);
    const uint8_t* bytes = nullptr;
    size_t* offset = nullptr;
    size_t size = 0;
    const auto select = [&](const uint8_t* data, size_t length, size_t& sent) {
        bytes = data; size = length; offset = &sent;
    };
    // Only one frame can be partially sent. Prioritize its suffix over
    // every new message, then pong, setting, and subscriptions in order.
    if (requestPending && c.sent) select(c.request.bytes.data(), c.request.size, c.sent);
    else if (pongPending && c.pongSent) select(c.pong, Wire::kControlFrameBytes, c.pongSent);
    else if (subscribePending && c.subscribeSent) select(c.subscribe, sizeof(c.subscribe), c.subscribeSent);
    else if (fgPending && c.fgSubscribeSent) select(c.fgSubscribe, sizeof(c.fgSubscribe), c.fgSubscribeSent);
    else if (pongPending) select(c.pong, Wire::kControlFrameBytes, c.pongSent);
    else if (requestPending) select(c.request.bytes.data(), c.request.size, c.sent);
    else if (subscribePending) select(c.subscribe, sizeof(c.subscribe), c.subscribeSent);
    else if (fgPending) select(c.fgSubscribe, sizeof(c.fgSubscribe), c.fgSubscribeSent);
    if (offset) {
#ifdef _WIN32
        constexpr int flags = 0;
#else
        constexpr int flags = MSG_NOSIGNAL;
#endif
        const auto sent = send(c.socket, reinterpret_cast<const char*>(bytes + *offset),
            static_cast<int>(size - *offset), flags);
        if (sent > 0) *offset += static_cast<size_t>(sent);
        else if (!sent) return Fail("Send failed");
        else {
            const int e = Error();
            if (!Pending(e) && !Interrupted(e)) return Fail(ErrorText("Send failed", e));
        }
    }

    // Idle still costs one recv. Drain additional data only after a read
    // succeeds, with finite work per UI poll.
    for (size_t i = 0; i < Wire::kLogFramesPerPoll; ++i) {
        if (!c.stream.Space()) return Fail("Invalid frame size");
        const auto count = recv(c.socket, reinterpret_cast<char*>(c.stream.WritePtr()),
            static_cast<int>(c.stream.Space()), 0);
        if (count < 0) {
            const int e = Error();
            if (Pending(e) || Interrupted(e)) return true;
            if (PeerReset(e))
                return Fail(c.initial ? "Connection rejected or closed" : "Server disconnected");
            return Fail(ErrorText("Receive failed", e));
        }
        if (!count) return Fail(c.stream.Pending() ? "Disconnected mid-frame" :
            c.initial ? "Connection rejected or closed" : "Server disconnected");
        Wire::SettingResult result{};
        bool snapshotBeforeResult = false, changed = false, fgChanged = false;
        uint32_t ping = 0;
        if (!c.stream.Commit(static_cast<size_t>(count), latest, changed, &result,
                &snapshotBeforeResult, &ping, !c.initial,
                c.logRequested && c.subscribeSent == sizeof(c.subscribe) ? liveLog : nullptr,
                c.fgRequested && c.fgSubscribeSent == sizeof(c.fgSubscribe) ? fgStatus : nullptr, &fgChanged)) {
            updated = false;
            return Fail("Invalid or incompatible RPR frame");
        }
        if (fgUpdated && fgChanged) *fgUpdated = true;
        if (result.id && (!c.outstanding || result.id != c.outstanding ||
            c.sent != c.request.size || (!c.snapshotAfterSend && !snapshotBeforeResult))) {
            updated = false;
            return Fail("Unexpected setting result");
        }
        if (changed) {
            if (c.initial)
                c.heartbeatDeadline = now + std::chrono::seconds(Wire::kHeartbeatReceiveSeconds);
            c.initial = false;
            c.access = latest.access;
            if (c.outstanding && c.sent == c.request.size) c.snapshotAfterSend = true;
            status_ = latest.access == Wire::Access::ReadWrite ?
                "Connected | Read-write | Unencrypted" : "Connected | Read-only | Unencrypted";
            updated = true;
        }
        if (result.id) {
            c.result = result;
            c.outstanding = 0;
            c.request.size = c.sent = 0;
        }
        if (ping) {
            if (c.pongSent != Wire::kControlFrameBytes) return Fail("Unexpected heartbeat");
            Wire::WriteHeartbeat(c.pong, Wire::kPong, ping);
            c.pongSent = 0;
            c.heartbeatDeadline = now + std::chrono::seconds(Wire::kHeartbeatReceiveSeconds);
        }
    }
    return true;
}

} // namespace Rpr
