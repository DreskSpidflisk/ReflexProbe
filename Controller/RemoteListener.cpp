#include <winsock2.h>
#include <ws2tcpip.h>

#include "ControllerInternal.h"
#include "ControllerView.h"
#include "RemoteListener.h"
#include "../Common/RemoteProtocol.h"
#include "../Common/RemoteAdmission.h"
#include "../Common/FgInputStatusWire.h"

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
        v.presentationTearingOff, v.presentationTearingOn, v.enableHotkeys, v.fgInputStatus, v.suppressReflexSleep
    };
    static_assert(_countof(checks) == ReflexProbeUi::CheckCount);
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
        !p.Byte(v.forceApplyReflexAvailable ? 1 : 0) ||
        !p.Byte(v.forceApplyFgAvailable ? 1 : 0) ||
        !p.Byte(static_cast<uint8_t>(v.fgMultiplierMax)) ||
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
    bool initialSent = false;
    Wire::SettingFrame request{}, reply{};
    ULONGLONG requestAt = 0;
    bool replyQueued = false;
    size_t replySent = 0;
    uint8_t ping[Wire::kControlFrameBytes]{};
    size_t pingSent = Wire::kControlFrameBytes;
    uint32_t pingId = 0;
    ULONGLONG pingAt = 0;
    ULONGLONG nextPingAt = 0;
    bool pingOutstanding = false;
    bool fgStatusSubscribed = false;
    Wire::FgStatusFrame fgStatus{};
    size_t fgStatusSent = 0;
    ULONGLONG fgStatusQueuedAt = 0;
    bool logSubscribed = false;
    bool logFailed = false;
    uint64_t logSequence = 0;
    size_t logSent = 0;
    ULONGLONG logQueuedAt = 0;
    uint32_t ipv4 = 0;
    bool automatic = false;
    RemotePeerView view{};
};
// One shared queue of sealed frames plus one writable slot. The extra slot
// prevents overwriting the oldest retained frame until the next seal.
// With 256 retained frames this is approximately 1 MiB, allocated only
// upon the first live-log subscription. No per-message allocation.
constexpr size_t kLogSlots = 256;
struct LogPacket {
    uint8_t data[Wire::kMaxFrame];
    size_t size;
};
struct Listener {
    SOCKET listening = INVALID_SOCKET;
    Peer peers[Wire::kMaxPeers]{};
    size_t first = 0;
    bool localOnly = true;
    LogPacket* logs = nullptr;
    size_t logSubscribers = 0;
    bool logAccepting = false;
    uint64_t nextLog = 0;
    size_t logFill = 0;
};
Listener* listener = nullptr;
constexpr ULONGLONG kSendDeadlineMs = 5000;
constexpr ULONGLONG kHeartbeatIntervalMs = Wire::kHeartbeatIntervalSeconds * 1000ULL;
constexpr ULONGLONG kHeartbeatDeadlineMs = Wire::kHeartbeatDeadlineSeconds * 1000ULL;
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
    peer.initialSent = false;
    peer.request.size = peer.reply.size = 0;
    peer.requestAt = 0;
    peer.replyQueued = false;
    peer.replySent = 0;
    peer.pingSent = Wire::kControlFrameBytes;
    peer.pingId = 0;
    peer.pingAt = peer.nextPingAt = 0;
    peer.pingOutstanding = false;
    peer.fgStatusSubscribed = false;
    peer.fgStatus.size = peer.fgStatusSent = 0;
    peer.fgStatusQueuedAt = 0;
    if (peer.logSubscribed && --listener->logSubscribers == 0) {
        delete[] listener->logs;
        listener->logs = nullptr;
        listener->nextLog = 0;
        listener->logFill = 0;
        listener->logAccepting = false;
    }
    const bool wasAccepting = peer.logSubscribed && !peer.logFailed;
    peer.logSubscribed = peer.logFailed = false;
    if (wasAccepting && listener->logSubscribers) {
        listener->logAccepting = false;
        for (const auto& remaining : listener->peers)
            if (remaining.logSubscribed && !remaining.logFailed) {
                listener->logAccepting = true;
                break;
            }
    }
    peer.logSequence = 0;
    peer.logSent = 0;
    peer.logQueuedAt = 0;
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
LogPacket& WritableLog()
{
    return listener->logs[listener->nextLog % (kLogSlots + 1)];
}
void SealLog()
{
    if (!listener->logFill) return;
    auto& packet = WritableLog();
    Wire::WriteHeader(packet.data, Wire::kLiveLog, listener->logFill);
    packet.size = Wire::kHeaderBytes + listener->logFill;
    ++listener->nextLog;
    listener->logFill = 0;
    if (listener->nextLog > kLogSlots) {
        // Stop converting a burst as soon as every viewer has overrun.
        // Do not close sockets from inside the log callback.
        listener->logAccepting = false;
        for (auto& peer : listener->peers) {
            if (!peer.logSubscribed || peer.logFailed) continue;
            if (listener->nextLog - peer.logSequence > kLogSlots) peer.logFailed = true;
            else listener->logAccepting = true;
        }
    }
}
bool SubscribeLog(Peer& peer)
{
    if (peer.logSubscribed) return false;
    if (!listener->logs) {
        // Default initialization leaves the packet bytes untouched.
        listener->logs = new (std::nothrow) LogPacket[kLogSlots + 1];
        if (!listener->logs) return false;
    }
    // The joining viewer must not receive any earlier log, even an
    // as-yet-unsealed batch. Existing viewers retain their cursor.
    SealLog();
    peer.logSequence = listener->nextLog;
    peer.logSubscribed = true;
    ++listener->logSubscribers;
    listener->logAccepting = true;
    return true;
}
bool LogOverrun(const Peer& peer)
{
    return peer.logSubscribed &&
        (peer.logFailed || listener->nextLog - peer.logSequence > kLogSlots);
}
void FailLogSubscribers()
{
    // Appends can occur within a setting commit on the controller thread.
    // Mark only; the pump closes affected sockets after the commit returns.
    listener->logAccepting = false;
    for (auto& peer : listener->peers)
        if (peer.logSubscribed) peer.logFailed = true;
}
bool Nonblocking(SOCKET socket)
{
    u_long yes = 1;
    return ioctlsocket(socket, FIONBIO, &yes) == 0;
}
// One bounded receive per tick. Pending peers cannot send application
// data, and an approved peer must first receive its initial snapshot.
bool ReceivePeer(Peer& peer, ULONGLONG now)
{
    if (peer.view.access == Wire::Access::Pending &&
        now - peer.acceptedAt >= kApprovalDeadlineMs) return false;
    if (!Wire::Approved(peer.view.access) || !peer.initialSent) {
        char byte = 0;
        const int count = recv(peer.socket, &byte, 1, 0);
        return count < 0 && WSAGetLastError() == WSAEWOULDBLOCK;
    }
    if (LogOverrun(peer)) return false;
    if (peer.pingOutstanding && now - peer.pingAt >= kHeartbeatDeadlineMs) return false;
    if (peer.request.size && now - peer.requestAt >= kSendDeadlineMs) return false;
    auto& frame = peer.request;
    const int count = recv(peer.socket,
        reinterpret_cast<char*>(frame.bytes.data() + frame.size),
        static_cast<int>(frame.bytes.size() - frame.size), 0);
    if (count < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
    if (!count) return false;
    if (!frame.size) peer.requestAt = now;
    frame.size += static_cast<size_t>(count);

    // A read may contain a setting, pong or subscription. Keep the
    // incomplete suffix; do not accept a second outstanding setting.
    size_t consumed = 0;
    while (frame.size - consumed >= Wire::kHeaderBytes) {
        const auto* p = frame.bytes.data() + consumed;
        Wire::FrameHeader header{};
        if (!Wire::ReadHeader(p, frame.size - consumed, header)) return false;
        if (header.type == Wire::kSettingRequest) {
            size_t length = 0;
            if (peer.reply.size || !Wire::RequestFrameLength(p, frame.size - consumed, length))
                return false;
            if (length > frame.size - consumed) break;
            Wire::SettingRequest request{};
            if (!Wire::DecodeSettingRequest(p, length, request)) return false;
            // Authorization is evaluated when executing the request.
            const auto outcome = peer.view.access == Wire::Access::ReadWrite
                ? ApplyRemoteSetting(request) : Wire::SettingOutcome::Denied;
            if (!Wire::EncodeSettingResult({request.id, outcome}, peer.reply)) return false;
        } else if (header.type == Wire::kPong) {
            if (header.payload != Wire::kHeartbeatPayload || !peer.pingOutstanding ||
                peer.pingSent != Wire::kControlFrameBytes) return false;
            if (header.Size() > frame.size - consumed) break;
            if (Wire::GetLittle(p + Wire::kHeaderBytes, Wire::kHeartbeatPayload) != peer.pingId)
                return false;
            peer.pingOutstanding = false;
        } else if (header.type == Wire::kFgStatusSubscribe) {
            if (header.payload != 1 || peer.fgStatusSubscribed) return false;
            if (header.Size() > frame.size - consumed) break;
            if (p[Wire::kHeaderBytes] != 1) return false;
            peer.fgStatusSubscribed = true;
        } else if (header.type == Wire::kLogSubscribe) {
            if (header.payload != 1 || peer.logSubscribed) return false;
            if (header.Size() > frame.size - consumed) break;
            if (p[Wire::kHeaderBytes] != 1 || !SubscribeLog(peer)) return false;
        } else return false;
        consumed += header.Size();
    }
    if (consumed) {
        frame.size -= consumed;
        if (frame.size) std::memmove(frame.bytes.data(), frame.bytes.data() + consumed, frame.size);
        peer.requestAt = frame.size ? now : 0;
    }
    return frame.size < frame.bytes.size();
}

// Nonblocking sends report only bytes accepted by the local TCP stack.
enum class SendProgress { Complete, Blocked, Failed };
SendProgress SendBytes(Peer& peer, const uint8_t* bytes, size_t size, size_t& offset)
{
    const int sent = send(peer.socket, reinterpret_cast<const char*>(bytes + offset),
        static_cast<int>(size - offset), 0);
    if (sent < 0) return WSAGetLastError() == WSAEWOULDBLOCK
        ? SendProgress::Blocked : SendProgress::Failed;
    if (!sent) return SendProgress::Failed;
    offset += static_cast<size_t>(sent);
    return offset == size ? SendProgress::Complete : SendProgress::Blocked;
}

bool ConfigurationPending(const Peer& peer)
{
    return peer.sent != peer.packet.size || peer.replyQueued;
}

SendProgress SendConfiguration(Peer& peer, Packet& common, bool& encoded, bool& valid,
    ULONGLONG now)
{
    if (!ConfigurationPending(peer)) {
        // Same snapshot encoder, sharing the candidate across all peers.
        if (!encoded) {
            valid = EncodeSnapshot(ReadControllerView(), common);
            encoded = true;
        }
        if (!valid) return SendProgress::Failed;
        common.data[common.size - 1] = static_cast<uint8_t>(peer.view.access);
        if (!peer.reply.size && common.size == peer.packet.size &&
            std::memcmp(common.data, peer.packet.data, common.size) == 0)
            return SendProgress::Complete;
        peer.packet = common;
        peer.sent = 0;
        peer.queuedAt = now;
        peer.replyQueued = peer.reply.size != 0;
    }
    if (now - peer.queuedAt >= kSendDeadlineMs) return SendProgress::Failed;
    WSABUF buffers[2]{};
    DWORD bufferCount = 0, sent = 0;
    const size_t snapshotLeft = peer.packet.size - peer.sent;
    if (snapshotLeft) {
        buffers[bufferCount].buf = reinterpret_cast<char*>(peer.packet.data + peer.sent);
        buffers[bufferCount++].len = static_cast<ULONG>(snapshotLeft);
    }
    if (peer.replyQueued) {
        buffers[bufferCount].buf = reinterpret_cast<char*>(peer.reply.bytes.data() + peer.replySent);
        buffers[bufferCount++].len = static_cast<ULONG>(peer.reply.size - peer.replySent);
    }
    const int status = WSASend(peer.socket, buffers, bufferCount, &sent, 0, nullptr, nullptr);
    if (status == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK
        ? SendProgress::Blocked : SendProgress::Failed;
    if (!sent) return SendProgress::Failed;
    const size_t snapshotSent = sent < snapshotLeft ? sent : snapshotLeft;
    peer.sent += snapshotSent;
    if (!peer.initialSent && peer.sent == peer.packet.size) {
        peer.initialSent = true;
        peer.nextPingAt = now + kHeartbeatIntervalMs;
    }
    if (peer.replyQueued) {
        peer.replySent += static_cast<size_t>(sent) - snapshotSent;
        if (peer.replySent == peer.reply.size) {
            peer.replyQueued = false;
            peer.reply.size = peer.replySent = 0;
        }
    }
    return ConfigurationPending(peer) ? SendProgress::Blocked : SendProgress::Complete;
}

SendProgress SendLog(Peer& peer, ULONGLONG now)
{
    if (LogOverrun(peer)) return SendProgress::Failed;
    if (!peer.logSubscribed || peer.logSequence == listener->nextLog)
        return SendProgress::Complete;
    if (!peer.logQueuedAt) peer.logQueuedAt = now;
    if (now - peer.logQueuedAt >= kSendDeadlineMs) return SendProgress::Failed;
    const auto& packet = listener->logs[peer.logSequence % (kLogSlots + 1)];
    const auto progress = SendBytes(peer, packet.data, packet.size, peer.logSent);
    if (progress == SendProgress::Complete) {
        ++peer.logSequence;
        peer.logSent = 0;
        peer.logQueuedAt = 0;
    }
    return progress;
}

struct FgStatusCandidate {
    Wire::FgStatusFrame packet{};
    bool encoded = false, valid = false, deferred = false;
};

bool FgStatusPending(const Peer& peer)
{
    return peer.fgStatusSent != peer.fgStatus.size;
}

SendProgress SendFgStatus(Peer& peer, FgStatusCandidate& common, ULONGLONG now)
{
    if (!peer.fgStatusSubscribed) return SendProgress::Complete;
    if (!FgStatusPending(peer)) {
        if (!common.encoded) {
            ReflexProbeFgInputStatus::Report view{};
            common.deferred = !TryReadFgInputStatus(view);
            if (!common.deferred) common.valid = Wire::EncodeFgStatus(view, common.packet);
            common.encoded = true;
        }
        if (common.deferred) return SendProgress::Complete;
        if (!common.valid) return SendProgress::Failed;
        if (peer.fgStatus.size == common.packet.size &&
            std::memcmp(peer.fgStatus.bytes.data(), common.packet.bytes.data(), common.packet.size) == 0)
            return SendProgress::Complete;
        peer.fgStatus = common.packet;
        peer.fgStatusSent = 0;
        peer.fgStatusQueuedAt = now;
    }
    if (now - peer.fgStatusQueuedAt >= kSendDeadlineMs) return SendProgress::Failed;
    return SendBytes(peer, peer.fgStatus.bytes.data(), peer.fgStatus.size, peer.fgStatusSent);
}

bool SendPeer(Peer& peer, Packet& common, bool& encoded, bool& valid,
    FgStatusCandidate& fgStatus, ULONGLONG now)
{
    if (LogOverrun(peer)) return false;
    // Never interleave a partially submitted frame with another message.
    // A completed log frame is no longer needed by this peer; control
    // messages take precedence over the remaining unsent log frames.
    size_t logFrames = 0;
    if (peer.logSent) {
        const auto progress = SendLog(peer, now);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
        ++logFrames;
    }
    // Finish any previously queued status frame before another frame.
    // At most one status transmission per poll; skipped intermediate state
    // is intentional, and no pending packet can grow with game FPS.
    const bool pendingFgStatus = FgStatusPending(peer);
    if (pendingFgStatus) {
        const auto progress = SendFgStatus(peer, fgStatus, now);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
    }
    const bool pendingConfiguration = ConfigurationPending(peer);
    if (pendingConfiguration) {
        const auto progress = SendConfiguration(peer, common, encoded, valid, now);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
    }
    if (peer.initialSent && !peer.pingOutstanding && now >= peer.nextPingAt) {
        if (++peer.pingId == 0) ++peer.pingId;
        Wire::WriteHeartbeat(peer.ping, Wire::kPing, peer.pingId);
        peer.pingSent = 0;
        peer.pingAt = now;
        peer.nextPingAt = now + kHeartbeatIntervalMs;
        peer.pingOutstanding = true;
    }
    if (peer.pingSent != Wire::kControlFrameBytes) {
        if (now - peer.pingAt >= kSendDeadlineMs) return false;
        const auto progress = SendBytes(peer, peer.ping, Wire::kControlFrameBytes, peer.pingSent);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
    }
    if (!pendingConfiguration) {
        const auto progress = SendConfiguration(peer, common, encoded, valid, now);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
    }
    if (!pendingFgStatus && peer.fgStatusSubscribed) {
        const auto progress = SendFgStatus(peer, fgStatus, now);
        if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
    }
    // One bounded batch of sends; no log traffic or scanning without a
    // subscriber. Never wait for a slow socket or move another peer's cursor.
    if (peer.logSubscribed) {
        while (logFrames < Wire::kLogFramesPerPoll && peer.logSequence != listener->nextLog) {
            const auto progress = SendLog(peer, now);
            if (progress != SendProgress::Complete) return progress == SendProgress::Blocked;
            ++logFrames;
        }
    }
    return true;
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
        address.sin_family != AF_INET ||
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

void AppendRemoteLog(const wchar_t* text)
{
    if (!listener || !listener->logAccepting || !text || !*text) return;

    // Convert once for the whole audience, in bounded UTF-16 chunks. Each
    // packet is valid UTF-8 on its own; never split a surrogate pair.
    // A batch bigger than the whole queue cannot be delivered faithfully.
    size_t remaining = std::wcslen(text);
    if (remaining > kLogSlots * Wire::kMaxPayload) {
        FailLogSubscribers();
        return;
    }
    char utf8[Wire::kMaxPayload];
    constexpr size_t maxChars = Wire::kMaxPayload / 3;
    while (remaining && listener->logAccepting) {
        size_t chars = remaining < maxChars ? remaining : maxChars;
        if (chars < remaining && text[chars - 1] >= 0xd800 && text[chars - 1] <= 0xdbff)
            --chars;
        const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text,
            static_cast<int>(chars), utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
        if (bytes <= 0) {
            FailLogSubscribers();
            return;
        }
        const size_t count = static_cast<size_t>(bytes);
        if (count > Wire::kMaxPayload - listener->logFill) SealLog();
        if (!listener->logAccepting) return;
        auto& packet = WritableLog();
        std::memcpy(packet.data + Wire::kHeaderBytes + listener->logFill, utf8, count);
        listener->logFill += count;
        if (listener->logFill == Wire::kMaxPayload) SealLog();
        text += chars;
        remaining -= chars;
    }
}

bool StartRemoteListener(const Wire::Endpoint& endpoint, int& error)
{
    error = 0;
    if (!endpoint.port) {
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

    // Reap disconnected/expired peers and apply at most one complete
    // request per occupied slot, in rotating controller-thread order.
    const size_t first = listener->first;
    listener->first = (first + 1) % Wire::kMaxPeers;
    for (size_t i = 0; i < Wire::kMaxPeers; ++i) {
        auto& peer = listener->peers[(first + i) % Wire::kMaxPeers];
        if (peer.socket == INVALID_SOCKET) continue;
        if (!ReceivePeer(peer, GetTickCount64())) DropPeer(peer);
    }
    if (!AcceptOne(error)) return false;
    SealLog();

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
    FgStatusCandidate fgStatus{};
    for (size_t i = 0; i < Wire::kMaxPeers; ++i) {
        auto& peer = listener->peers[(first + i) % Wire::kMaxPeers];
        if (peer.socket == INVALID_SOCKET || !Wire::Approved(peer.view.access)) continue;
        if (!SendPeer(peer, common, encoded, valid, fgStatus, GetTickCount64())) DropPeer(peer);
    }
    return true;
}

} // namespace ReflexProbeController
