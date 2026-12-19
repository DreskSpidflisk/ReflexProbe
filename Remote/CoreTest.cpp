#include "Connection.h"
#include "../Common/RemoteEndpoint.h"
#include "../Common/RemoteAdmission.h"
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
    Bytes b = {'R','P','R','1',5,0,1,0,0,0,0,0,2};
    b.insert(b.end(), 24, 1);
    b[14] = 5; // checked, locked
    b[15] = 14; // unchecked, unknown reason 7
    for (int i = 0; i < 5; ++i) { b.push_back(0); b.push_back(i == 1 ? 2 : 0); }
    Append(b, 165, 4); b.push_back(2); Append(b, 165, 4); Append(b, 0, 4); b.push_back(1);
    const char* texts[] = {"157.778", "Reflex: On \xe2\x86\x92 On + Boost", "FG", "Present", "Synthetic", "Wrapped"};
    for (auto t : texts) { const auto n = std::strlen(t); Append(b, static_cast<uint32_t>(n), 2); b.insert(b.end(), t, t+n); }
    Append(b, 0x20000001u, 4); b.push_back(1);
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
    Require(s.Pending() == 0 && v.acquisition == 2 && v.checks[23].checked && v.choices[0].availability == Rpr::Availability::Available && v.refreshCount == 2 && v.refreshChoices[0] == 165 && v.texts[1] == "Reflex: On \xe2\x86\x92 On + Boost");
    Require(v.checks[1].availability == Rpr::Availability::Locked && v.checks[1].checked);
    Require(static_cast<unsigned>(v.checks[2].availability) == 7 && !v.checks[2].checked);
    Require(v.choices[1].availability == Rpr::Availability::Locked);
    Require(v.fpsAvailability == Rpr::Availability::Unavailable && v.wrappedFunctionBits == 0x20000001u);
    Bytes pair = frame; pair.insert(pair.end(), frame.begin(), frame.end());
    Require(Feed(s, pair, v, updated) && updated && !s.Pending());
    for (size_t index : {size_t(0), size_t(4), size_t(6), size_t(9), size_t(12), size_t(38), frame.size()-6}) {
        auto bad = frame; bad[index] = 255; s.Reset(); Require(!Feed(s, bad, v, updated));
    }
    auto v1 = frame; v1[4] = 1; s.Reset(); Require(!Feed(s, v1, v, updated));
    auto v2 = frame; v2[4] = 2; s.Reset(); Require(!Feed(s, v2, v, updated));
    auto v3 = frame; v3[4] = 3; s.Reset(); Require(!Feed(s, v3, v, updated));
    auto v4 = frame; v4[4] = 4; s.Reset(); Require(!Feed(s, v4, v, updated));
    auto rw = frame; rw.back() = 2; s.Reset();
    Require(Feed(s, rw, v, updated) && updated && v.access == ReflexProbeRemoteProtocol::Access::ReadWrite);
    for (uint8_t access : {uint8_t(0), uint8_t(3), uint8_t(255)}) {
        auto bad = frame; bad.back() = access; s.Reset(); Require(!Feed(s, bad, v, updated));
    }
    s.Reset(); auto shortFrame = frame; shortFrame.pop_back();
    Require(Feed(s, shortFrame, v, updated) && !updated && s.Pending() == shortFrame.size());
    Require(Feed(s, {frame.back()}, v, updated) && updated && !s.Pending());
    using namespace ReflexProbeRemoteProtocol;
    Require(v.access == Access::ReadOnly);
    SettingFrame resultFrame{};
    Require(EncodeSettingResult({7, SettingOutcome::Accepted}, resultFrame));
    SettingResult result{};
    Bytes combined = frame;
    combined.insert(combined.end(), resultFrame.bytes.begin(),
        resultFrame.bytes.begin() + resultFrame.size);
    s.Reset();
    for (size_t i = 0; i < combined.size(); ++i) {
        *s.WritePtr() = combined[i];
        Require(s.Commit(1, v, updated, &result));
        Require(updated == (i + 1 == frame.size()));
        Require(result.id == (i + 1 == combined.size() ? 7u : 0u));
    }
    s.Reset();
    std::memcpy(s.WritePtr(), combined.data(), combined.size());
    bool snapshotBeforeResult = false;
    Require(s.Commit(combined.size(), v, updated, &result, &snapshotBeforeResult) && updated &&
        result.id == 7 && result.outcome == SettingOutcome::Accepted && !s.Pending() && snapshotBeforeResult);
    Bytes reversed(resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size);
    reversed.insert(reversed.end(), frame.begin(), frame.end());
    s.Reset();
    std::memcpy(s.WritePtr(), reversed.data(), reversed.size());
    Require(s.Commit(reversed.size(), v, updated, &result, &snapshotBeforeResult) && updated &&
        result.id == 7 && !snapshotBeforeResult);
    Bytes duplicate = combined;
    duplicate.insert(duplicate.end(), resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size);
    s.Reset();
    std::memcpy(s.WritePtr(), duplicate.data(), duplicate.size());
    Require(!s.Commit(duplicate.size(), v, updated, &result));
    s.Reset();
    Require(!Feed(s, Bytes(resultFrame.bytes.begin(), resultFrame.bytes.begin() + resultFrame.size), v, updated));
    Require(v.access == Access::ReadOnly);
    AdmissionSlot slots[kMaxPeers]{};
    Require(Admit(slots, 1, true) == Admission::AutomaticReadOnly);
    slots[0] = {true, 1, Access::ReadOnly, true};
    Require(Admit(slots, 1, true) == Admission::Pending);
    slots[1] = {true, 1, Access::Pending, false};
    Require(Admit(slots, 1, true) == Admission::Reject);
    Require(Admit(slots, 2, false) == Admission::Pending);
    slots[2] = {true, 2, Access::Pending, false};
    slots[3] = {true, 3, Access::Pending, false};
    slots[4] = {true, 4, Access::Pending, false};
    Require(Admit(slots, 5, false) == Admission::Reject);
    slots[1].access = Access::ReadWrite;
    Require(Admit(slots, 1, true) == Admission::Pending);
    for (size_t i = 0; i < kMaxPeers; ++i) slots[i] = {true, 1, Access::ReadOnly, false};
    Require(Admit(slots, 2, false) == Admission::Reject);
    Endpoint endpoint{};
    Require(ParseEndpoint("127.0.0.1", "52191", endpoint) &&
        endpoint.ipv4 == 0x7f000001u && endpoint.port == 52191);
    Require(ParseEndpoint("192.168.0.68", "1", endpoint) &&
        endpoint.ipv4 == 0xc0a80044u && endpoint.port == 1);
    Require(ParseEndpoint("10.255.0.1", "65535", endpoint));
    Require(ParseEndpoint("172.16.0.1", "52191", endpoint));
    Require(ParseEndpoint("172.31.255.254", "52191", endpoint));
    Require(ParseBindEndpoint("0.0.0.0", "52191", endpoint) &&
        endpoint.ipv4 == 0 && endpoint.port == 52191);
    Require(ParseBindEndpoint("127.0.0.1", "1", endpoint));
    Require(ParseBindEndpoint("192.168.1.10", "65535", endpoint));
    Require(!ParseBindEndpoint("8.8.8.8", "52191", endpoint));
    Require(!ParseBindEndpoint("0.0.0.0", "0", endpoint));
    Require(!ParseBindEndpoint("0.0.0.00", "52191", endpoint));
    Require(!IsDevelopmentAddress(0));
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
