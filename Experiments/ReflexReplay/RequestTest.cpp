#include "../../Injected/ReflexReplay.h"
#include <cstdlib>
#include <iostream>
#include <thread>

namespace Replay = ReflexProbeReplay;

void Require(bool result)
{
    if (!result) {
        std::cerr << "Reflex replay request test failed\n";
        std::exit(1);
    }
}

Replay::Request MakeRequest(uint32_t serial)
{
    return {serial, serial ^ 0x89ABCDEFu,
        static_cast<uint16_t>(serial ^ 0x1234u),
        static_cast<uint8_t>(serial % 3), (serial & 1u) != 0};
}

bool Matches(const Replay::Request& a, const Replay::Request& b)
{
    return a.frameLimitUs == b.frameLimitUs && a.idThread == b.idThread &&
        a.virtualKey == b.virtualKey && a.mode == b.mode &&
        a.useMarkersToOptimize == b.useMarkersToOptimize;
}

int main()
{
    Replay::SavedRequest saved;
    Replay::Request request{};
    Require(saved.Read(0, request) == Replay::ReadResult::NoRequest);
    saved.Publish(1, MakeRequest(1), true);
    Require(saved.Read(1, request) == Replay::ReadResult::Ready);
    Require(Matches(request, MakeRequest(1)));
    saved.Publish(2, {}, false);
    Require(saved.Read(1, request) == Replay::ReadResult::Changed);
    Require(saved.Read(2, request) == Replay::ReadResult::NoRequest);
    saved.Publish(3, MakeRequest(3), true);
    Require(saved.Read(3, request) == Replay::ReadResult::Ready);
    Require(Matches(request, MakeRequest(3)));

    // Two possible game threads publish distinct, recognizable requests.
    // A reader may miss either publication, but every accepted read must
    // consist entirely of fields from its requested serial.
    constexpr uint32_t first = 4, last = 200004;
    const auto publish = [&](uint32_t begin) {
        for (uint32_t serial = begin; serial < last; serial += 2)
            saved.Publish(serial, MakeRequest(serial), true);
    };
    std::thread a(publish, first), b(publish, first + 1);
    for (uint32_t serial = first; serial < last; ++serial) {
        if (saved.Read(serial, request) == Replay::ReadResult::Ready)
            Require(Matches(request, MakeRequest(serial)));
    }
    a.join();
    b.join();
    saved.Publish(last, MakeRequest(last), true);
    Require(saved.Read(last, request) == Replay::ReadResult::Ready);
    Require(Matches(request, MakeRequest(last)));
    std::cout << "Reflex replay request tests passed\n";
}
