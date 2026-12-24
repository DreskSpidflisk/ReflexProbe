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

Replay::NvapiRequest MakeNvapiRequest(uint32_t serial)
{
    Replay::NvapiRequest request{serial ^ 0x12345678u, serial & 0xFu,
        (static_cast<uint64_t>(serial ^ 0xFEDCBA98u) << 32) | (serial ^ 0x76543210u)};
    for (size_t i = 0; i < Replay::kNvapiOpaqueWords; ++i)
        request.opaque[i] = serial ^ (0x87654321u * static_cast<uint32_t>(i + 1));
    return request;
}

bool Matches(const Replay::NvapiRequest& a, const Replay::NvapiRequest& b)
{
    return a.frameLimitUs == b.frameLimitUs && a.flags == b.flags && a.device == b.device &&
        std::memcmp(a.opaque, b.opaque, sizeof(a.opaque)) == 0;
}

void TestNvapiOptions()
{
    constexpr uint64_t device = 0x123456789ABCDEF0ull;
    // All four flags are independent, including Boost with Low Latency Off.
    for (uint32_t flags = 0; flags < 16; ++flags) {
        const Replay::NvapiRequest original{4166, flags, device};
        auto options = Replay::ReconstructNvapiOptions(original);
        Require(options.prefix.version == 0x1002Cu);
        options.prefix.alignment[0] = 0xAB;
        options.prefix.alignment[1] = 0xCD;
        // GoW observed 0x003FFFC4. Use that nonzero-byte pattern without
        // claiming to know the game's actual reserved-byte values.
        for (uint32_t i = 0; i < sizeof(options.reserved); ++i)
            if (0x003FFFC4u & (1u << i))
                options.reserved[i] = static_cast<uint8_t>(0x80u + i);
        Replay::NvapiRequest captured{};
        Require(Replay::CaptureNvapiRequest(options, device, captured));
        Require(captured.frameLimitUs == original.frameLimitUs &&
            captured.flags == flags && captured.device == device);
        auto roundTrip = Replay::ReconstructNvapiOptions(captured);
        Require(std::memcmp(&roundTrip, &options, sizeof(options)) == 0);
        for (bool forceBoost : {false, true}) {
            auto forwarded = Replay::ReconstructNvapiOptions(captured);
            Replay::ApplyNvapiOverrides(forwarded.prefix, forceBoost, 6338);
            auto expected = options;
            expected.prefix.minimumIntervalUs = 6338;
            if (forceBoost && (flags & 1u))
                expected.prefix.lowLatencyBoost = 1;
            Require(std::memcmp(&forwarded, &expected, sizeof(expected)) == 0);
            // Removing overrides replays the original, not the last effective request.
            auto restored = Replay::ReconstructNvapiOptions(captured);
            Replay::ApplyNvapiOverrides(restored.prefix, false, original.frameLimitUs);
            Require(std::memcmp(&restored, &options, sizeof(options)) == 0);
        }
    }

    auto options = Replay::ReconstructNvapiOptions({0, 0, device});
    Replay::NvapiRequest request{};
    Require(!Replay::CaptureNvapiRequest(options, 0, request));
    options.prefix.version = 0x2002Cu;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
    options.prefix.version = 0x1002Bu;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
    options.prefix.version = Replay::kNvapiSleepModeVersion1;
    options.reserved[29] = 1;
    Require(Replay::CaptureNvapiRequest(options, device, request));
    auto roundTrip = Replay::ReconstructNvapiOptions(request);
    Require(std::memcmp(&roundTrip, &options, sizeof(options)) == 0);
    options.reserved[29] = 0;
    options.useMinQueueTime = 2;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
    options.useMinQueueTime = 0;
    options.useMarkersToOptimize = 2;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
    options.useMarkersToOptimize = 0;
    options.prefix.lowLatencyMode = 2;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
    options.prefix.lowLatencyMode = 0;
    options.prefix.lowLatencyBoost = 2;
    Require(!Replay::CaptureNvapiRequest(options, device, request));
}

void TestMixedPublication()
{
    Replay::SavedRequest saved;
    Replay::NvapiRequest native{};
    Replay::Request modern{};
    Require(saved.ReadNvapi(0, native) == Replay::ReadResult::NoRequest);
    saved.PublishNvapi(1, MakeNvapiRequest(1), true);
    Require(saved.ReadNvapi(1, native) == Replay::ReadResult::Ready);
    Require(Matches(native, MakeNvapiRequest(1)));
    Require(saved.Read(1, modern) == Replay::ReadResult::Changed);
    saved.Publish(2, MakeRequest(2), true);
    Require(saved.ReadNvapi(1, native) == Replay::ReadResult::Changed);
    Require(saved.ReadNvapi(2, native) == Replay::ReadResult::Changed);
    Require(saved.Read(2, modern) == Replay::ReadResult::Ready);
    Require(Matches(modern, MakeRequest(2)));
    saved.PublishNvapi(3, {}, false);
    Require(saved.ReadNvapi(3, native) == Replay::ReadResult::NoRequest);
    Require(saved.Read(2, modern) == Replay::ReadResult::Changed);

    // Two NVAPI writers can contend for the opaque fields, and modern
    // Streamline can supersede either. Every accepted read must correspond
    // to its serial, including the borrowed device and all opaque bytes.
    constexpr uint32_t first = 4, last = 200004;
    std::thread a([&] {
        for (uint32_t serial = first; serial < last; serial += 2)
            saved.PublishNvapi(serial, MakeNvapiRequest(serial), true);
    });
    std::thread b([&] {
        for (uint32_t serial = first + 1; serial < last; serial += 2) {
            if (serial & 2u)
                saved.PublishNvapi(serial, MakeNvapiRequest(serial), true);
            else
                saved.Publish(serial, MakeRequest(serial), true);
        }
    });
    for (uint32_t serial = first; serial < last; ++serial) {
        if (saved.ReadNvapi(serial, native) == Replay::ReadResult::Ready) {
            Require((serial & 3u) != 1u);
            Require(Matches(native, MakeNvapiRequest(serial)));
        }
        if (saved.Read(serial, modern) == Replay::ReadResult::Ready) {
            Require((serial & 3u) == 1u);
            Require(Matches(modern, MakeRequest(serial)));
        }
    }
    a.join();
    b.join();
    saved.PublishNvapi(last, MakeNvapiRequest(last), true);
    Require(saved.ReadNvapi(last, native) == Replay::ReadResult::Ready);
    Require(Matches(native, MakeNvapiRequest(last)));
    saved.Invalidate(last + 1);
    Require(saved.ReadNvapi(last, native) == Replay::ReadResult::Changed);
    Require(saved.ReadNvapi(last + 1, native) == Replay::ReadResult::NoRequest);
}

int main()
{
    TestNvapiOptions();
    TestMixedPublication();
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
