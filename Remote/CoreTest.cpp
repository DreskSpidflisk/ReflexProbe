#include "Connection.h"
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
    Rpr::Connection connection; Require(!connection.Active()); connection.Stop();
    std::cout << "RPR core tests passed\n";
}
