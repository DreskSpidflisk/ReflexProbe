#pragma once

#include "RemoteProtocol.h"

namespace ReflexProbeRemoteProtocol {

// Host-order numeric IPv4 and TCP port. Development endpoints only.
struct Endpoint {
    uint32_t ipv4 = 0x7f000001u;
    uint16_t port = kPort;
};

inline bool IsLoopback(uint32_t ip)
{
    return (ip & 0xff000000u) == 0x7f000000u;
}

inline bool IsDevelopmentAddress(uint32_t ip)
{
    return IsLoopback(ip) ||
        (ip & 0xff000000u) == 0x0a000000u ||
        (ip & 0xfff00000u) == 0xac100000u ||
        (ip & 0xffff0000u) == 0xc0a80000u;
}

// Wildcard is meaningful only for a local listener, never a destination
// or accepted peer address.
inline bool IsBindAddress(uint32_t ip)
{
    return ip == 0 || IsDevelopmentAddress(ip);
}

// Strict decimal dotted quad; no DNS, whitespace or octal notation.
inline bool ParseNumericEndpoint(const char* host, const char* port, Endpoint& out, bool bind)
{
    if (!host || !port)
        return false;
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
    if (!(bind ? IsBindAddress(ip) : IsDevelopmentAddress(ip)) || !*port)
        return false;
    unsigned number = 0;
    while (*port >= '0' && *port <= '9') {
        number = number * 10 + static_cast<unsigned>(*port++ - '0');
        if (number > 65535)
            return false;
    }
    if (*port || !number)
        return false;
    out = {ip, static_cast<uint16_t>(number)};
    return true;
}

inline bool ParseEndpoint(const char* host, const char* port, Endpoint& out)
{
    return ParseNumericEndpoint(host, port, out, false);
}

inline bool ParseBindEndpoint(const char* host, const char* port, Endpoint& out)
{
    return ParseNumericEndpoint(host, port, out, true);
}

} // namespace ReflexProbeRemoteProtocol
