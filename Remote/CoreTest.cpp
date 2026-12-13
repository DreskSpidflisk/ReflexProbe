#include "Connection.h"
#include "../Common/RemoteEndpoint.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

using Bytes = std::vector<uint8_t>;
void Require(bool result) { if (!result) { std::cerr << "RPR core test failed\n"; std::exit(1); } }
void Append(Bytes& b, uint32_t v, size_t n) { for (size_t i = 0; i < n; ++i) b.push_back(static_cast<uint8_t>(v >> (8*i))); }
Bytes Frame()
{
    Bytes b = {'R','P','R','1',1,0,1,0,0,0,0,0,2};
    b.insert(b.end(), 24, 3);
    for (int i = 0; i < 5; ++i) { b.push_back(0); b.push_back(1); }
    Append(b, 165, 4); b.push_back(2); Append(b, 165, 4); Append(b, 0, 4); b.push_back(1);
    const char* texts[] = {"157.778", "Reflex: On \xe2\x86\x92 On + Boost", "FG", "Present", "Synthetic", "Wrapped"};
    for (auto t : texts) { const auto n = std::strlen(t); Append(b, static_cast<uint32_t>(n), 2); b.insert(b.end(), t, t+n); }
    const auto n = static_cast<uint32_t>(b.size()-12);
    for (size_t i = 0; i < 4; ++i) b[8+i] = static_cast<uint8_t>(n >> (8*i));
    return b;
}
bool Feed(Rpr::Stream& s, const Bytes& b, Rpr::Snapshot& v, bool& updated)
{
    Require(b.size() <= s.Space()); std::memcpy(s.WritePtr(), b.data(), b.size());
    return s.Commit(b.size(), v, updated);
}
int main()
{
    const auto frame = Frame(); Rpr::Stream s; Rpr::Snapshot v; bool updated = false;
    for (size_t i = 0; i < frame.size(); ++i) {
        Require(Feed(s, {frame[i]}, v, updated)); Require(updated == (i+1 == frame.size()));
    }
    Require(s.Pending() == 0 && v.acquisition == 2 && v.checks[23].checked && v.choices[0].available && v.refreshCount == 2 && v.refreshChoices[0] == 165 && v.texts[1] == "Reflex: On \xe2\x86\x92 On + Boost");
    Bytes pair = frame; pair.insert(pair.end(), frame.begin(), frame.end());
    Require(Feed(s, pair, v, updated) && updated && !s.Pending());
    for (size_t index : {size_t(0), size_t(4), size_t(6), size_t(9), size_t(12), size_t(13), size_t(38), frame.size()-1}) {
        auto bad = frame; bad[index] = 255; s.Reset(); Require(!Feed(s, bad, v, updated));
    }
    s.Reset(); auto shortFrame = frame; shortFrame.pop_back();
    Require(Feed(s, shortFrame, v, updated) && !updated && s.Pending() == shortFrame.size());
    Require(Feed(s, {frame.back()}, v, updated) && updated && !s.Pending());
    using namespace ReflexProbeRemoteProtocol;
    Endpoint endpoint{};
    Require(ParseEndpoint("127.0.0.1", "52191", endpoint) &&
        endpoint.ipv4 == 0x7f000001u && endpoint.port == 52191);
    Require(ParseEndpoint("192.168.0.68", "1", endpoint) &&
        endpoint.ipv4 == 0xc0a80044u && endpoint.port == 1);
    Require(ParseEndpoint("10.255.0.1", "65535", endpoint));
    Require(ParseEndpoint("172.16.0.1", "52191", endpoint));
    Require(ParseEndpoint("172.31.255.254", "52191", endpoint));
    for (const char* host : {"", "localhost", "0.0.0.0", "8.8.8.8", "172.32.0.1",
            "192.168.0.256", "192.168.00.1", "192.168.1", "192.168.0.1 ",
            "192.168.0.1.2", "192.168..1", "::1", "99999999999999999999.0.0.1"})
        Require(!ParseEndpoint(host, "52191", endpoint));
    for (const char* port : {"", "0", "65536", "-1", "52191 ", "99999999999999999", "abc"})
        Require(!ParseEndpoint("127.0.0.1", port, endpoint));
    Rpr::Connection connection; Require(!connection.Active());
    Require(!connection.Start("0.0.0.0", "52191") && !connection.Active());
    Require(!connection.Start("127.0.0.1", "0") && !connection.Active());
    connection.Stop();
    std::cout << "RPR core tests passed\n";
}
