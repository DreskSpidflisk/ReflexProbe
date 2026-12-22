#pragma once

#include "RemoteProtocol.h"

namespace ReflexProbeRemoteProtocol {

// Host-order numeric IPv4 and TCP port. The OS determines routing and
// whether a numeric local bind address belongs to this machine.
struct Endpoint {
    uint32_t ipv4 = 0x7f000001u;
    uint16_t port = kPort;
};

inline bool IsLoopback(uint32_t ip)
{
    return (ip & 0xff000000u) == 0x7f000000u;
}

// Strict decimal dotted quad; no whitespace, abbreviated or octal notation.
inline bool ParseIpv4(const char* host, uint32_t& out)
{
    if (!host) return false;
    uint32_t ip = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (*host < '0' || *host > '9')
            return false;
        if (*host == '0' && host[1] >= '0' && host[1] <= '9')
            return false;
        unsigned value = 0;
        while (*host >= '0' && *host <= '9') {
            value = value * 10 + static_cast<unsigned>(*host++ - '0');
            if (value > 255)
                return false;
        }
        ip = (ip << 8) | value;
        if (i != 3) {
            if (*host++ != '.')
                return false;
        } else if (*host) {
            return false;
        }
    }
    out = ip;
    return true;
}

inline bool ParsePort(const char* port, uint16_t& out)
{
    if (!port || !*port) return false;
    unsigned number = 0;
    while (*port >= '0' && *port <= '9') {
        number = number * 10 + static_cast<unsigned>(*port++ - '0');
        if (number > 65535)
            return false;
    }
    if (*port || !number) return false;
    out = static_cast<uint16_t>(number);
    return true;
}

// A connection destination may be an ASCII DNS hostname (including
// single-label names and an optional final dot). Reject malformed numeric
// literals rather than reinterpreting them through the OS name resolver.
inline bool IsHostname(const char* host)
{
    if (!host || !*host) return false;
    size_t length = 0, label = 0;
    bool hasNameChar = false, lastHyphen = false;
    for (; *host; ++host) {
        if (++length > 254) return false;
        if (*host == '.') {
            if (!label || lastHyphen) return false;
            label = 0;
            continue;
        }
        const bool letter = (*host >= 'A' && *host <= 'Z') ||
                            (*host >= 'a' && *host <= 'z');
        const bool digit = *host >= '0' && *host <= '9';
        if (!letter && !digit && *host != '-') return false;
        if (!label && *host == '-') return false;
        if (++label > 63) return false;
        hasNameChar |= letter || *host == '-';
        lastHyphen = *host == '-';
    }
    return hasNameChar && !lastHyphen && (length <= 253 || label == 0);
}

// The wildcard is meaningful only as a local bind, not a destination.
inline bool ParseEndpoint(const char* host, const char* port, Endpoint& out)
{
    Endpoint candidate{};
    if (!ParseIpv4(host, candidate.ipv4) || !candidate.ipv4 ||
        !ParsePort(port, candidate.port)) return false;
    out = candidate;
    return true;
}

inline bool ParseBindEndpoint(const char* host, const char* port, Endpoint& out)
{
    Endpoint candidate{};
    if (!ParseIpv4(host, candidate.ipv4) || !ParsePort(port, candidate.port))
        return false;
    out = candidate;
    return true;
}

} // namespace ReflexProbeRemoteProtocol
