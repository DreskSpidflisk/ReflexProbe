#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ReflexProbeReplay {

// The replay candidate is a copy of the game's original version-1 request,
// never the caller's pointer or a previously overridden request.
struct Request {
    uint32_t frameLimitUs = 0;
    uint32_t idThread = 0;
    uint16_t virtualKey = 0;
    uint8_t mode = 0;
    bool useMarkersToOptimize = false;
};

// NVAPI v1's ABI stayed the same when R590 assigned the first reserved
// byte to bUseMinQueueTime. Keep all four recognized flags independently.
struct NvapiSleepModePrefix {
    uint32_t version;
    uint8_t lowLatencyMode;
    uint8_t lowLatencyBoost;
    uint8_t alignment[2];
    uint32_t minimumIntervalUs;
};
struct NvapiSleepModeV1 {
    NvapiSleepModePrefix prefix;
    uint8_t useMarkersToOptimize;
    uint8_t useMinQueueTime;
    uint8_t reserved[30];
};
static_assert(sizeof(NvapiSleepModePrefix) == 12);
static_assert(offsetof(NvapiSleepModePrefix, version) == 0);
static_assert(offsetof(NvapiSleepModePrefix, lowLatencyMode) == 4);
static_assert(offsetof(NvapiSleepModePrefix, lowLatencyBoost) == 5);
static_assert(offsetof(NvapiSleepModePrefix, minimumIntervalUs) == 8);
static_assert(sizeof(NvapiSleepModeV1) == 44);
static_assert(offsetof(NvapiSleepModeV1, useMarkersToOptimize) == 12);
static_assert(offsetof(NvapiSleepModeV1, useMinQueueTime) == 13);
static_assert(offsetof(NvapiSleepModeV1, reserved) == 14);
constexpr uint32_t kNvapiSleepModeVersion1 = (1u << 16) | sizeof(NvapiSleepModeV1);

constexpr size_t kNvapiOpaqueWords =
    (sizeof(NvapiSleepModePrefix::alignment) + sizeof(NvapiSleepModeV1::reserved)) / sizeof(uint32_t);
struct NvapiRequest {
    uint32_t frameLimitUs = 0;
    uint32_t flags = 0;
    uint64_t device = 0; // borrowed identity, never an owning COM reference
    // The 2 alignment bytes and 30 reserved bytes are opaque. GoW passes
    // nonzero reserved bytes with a successful NVAPI result. Retain the
    // exact bytes instead of assuming NVIDIA will always ignore them.
    uint32_t opaque[kNvapiOpaqueWords]{};
};

inline bool CaptureNvapiRequest(const NvapiSleepModeV1& options,
                                uint64_t device, NvapiRequest& request)
{
    if (!device || options.prefix.version != kNvapiSleepModeVersion1 ||
        options.prefix.lowLatencyMode > 1 || options.prefix.lowLatencyBoost > 1 ||
        options.useMarkersToOptimize > 1 || options.useMinQueueTime > 1)
        return false;
    request.frameLimitUs = options.prefix.minimumIntervalUs;
    request.flags =
        static_cast<uint32_t>(options.prefix.lowLatencyMode) |
        (static_cast<uint32_t>(options.prefix.lowLatencyBoost) << 1) |
        (static_cast<uint32_t>(options.useMarkersToOptimize) << 2) |
        (static_cast<uint32_t>(options.useMinQueueTime) << 3);
    request.device = device;
    auto* bytes = reinterpret_cast<unsigned char*>(request.opaque);
    std::memcpy(bytes, options.prefix.alignment, sizeof(options.prefix.alignment));
    std::memcpy(bytes + sizeof(options.prefix.alignment), options.reserved, sizeof(options.reserved));
    return true;
}

inline NvapiSleepModeV1 ReconstructNvapiOptions(const NvapiRequest& request)
{
    NvapiSleepModeV1 options{};
    options.prefix.version = kNvapiSleepModeVersion1;
    options.prefix.minimumIntervalUs = request.frameLimitUs;
    options.prefix.lowLatencyMode = static_cast<uint8_t>(request.flags & 1u);
    options.prefix.lowLatencyBoost = static_cast<uint8_t>((request.flags >> 1) & 1u);
    options.useMarkersToOptimize = static_cast<uint8_t>((request.flags >> 2) & 1u);
    options.useMinQueueTime = static_cast<uint8_t>((request.flags >> 3) & 1u);
    const auto* bytes = reinterpret_cast<const unsigned char*>(request.opaque);
    std::memcpy(options.prefix.alignment, bytes, sizeof(options.prefix.alignment));
    std::memcpy(options.reserved, bytes + sizeof(options.prefix.alignment), sizeof(options.reserved));
    return options;
}

// The normal and replayed NVAPI calls use the same policy. In particular,
// Low Latency Off must not erase an independently requested Boost flag.
inline void ApplyNvapiOverrides(NvapiSleepModePrefix& options,
                                bool forceBoost, uint32_t effectiveUs)
{
    if (forceBoost && options.lowLatencyMode && !options.lowLatencyBoost)
        options.lowLatencyBoost = 1;
    options.minimumIntervalUs = effectiveUs;
}

enum class ReadResult { Ready, NoRequest, Changed };

// Use the existing native setter event serial as a unique publication tag.
// Three (Streamline) or twelve (NVAPI) lock-free atomic words avoid a torn
// read and a writer lock. Even if game threads interleave stores, the reader accepts
// only words belonging to the exact same request observed by the Controller.
// A mixed or superseded candidate is simply not replayed. No retries or
// additional atomic read-modify-write operations on the native call path.
class SavedRequest {
public:
    void Publish(uint32_t serial, const Request& request, bool replayable)
    {
        if (!replayable) {
            Invalidate(serial);
            return;
        }
        const uint32_t flags =
            (static_cast<uint32_t>(request.virtualKey) << 16) |
            (static_cast<uint32_t>(request.useMarkersToOptimize) << 8) |
            (static_cast<uint32_t>(request.mode) + 1u);
        interval_.store(Tag(serial, request.frameLimitUs), std::memory_order_relaxed);
        thread_.store(Tag(serial, request.idThread), std::memory_order_relaxed);
        flags_.store(Tag(serial, flags), std::memory_order_release);
    }

    void PublishNvapi(uint32_t serial, const NvapiRequest& request, bool replayable)
    {
        if (!replayable) {
            Invalidate(serial);
            return;
        }
        interval_.store(Tag(serial, request.frameLimitUs), std::memory_order_relaxed);
        thread_.store(Tag(serial, static_cast<uint32_t>(request.device)), std::memory_order_relaxed);
        deviceHigh_.store(Tag(serial, static_cast<uint32_t>(request.device >> 32)), std::memory_order_relaxed);
        for (size_t i = 0; i < kNvapiOpaqueWords; ++i)
            opaque_[i].store(Tag(serial, request.opaque[i]), std::memory_order_relaxed);
        flags_.store(Tag(serial, kNvapiFlag | request.flags), std::memory_order_release);
    }

    void Invalidate(uint32_t serial)
    {
        flags_.store(Tag(serial, 0), std::memory_order_release);
    }

    ReadResult Read(uint32_t serial, Request& request) const
    {
        if (!serial) return ReadResult::NoRequest;
        const uint64_t flags = flags_.load(std::memory_order_acquire);
        if (Serial(flags) != serial) return ReadResult::Changed;
        const uint32_t packed = static_cast<uint32_t>(flags);
        if (!packed) return ReadResult::NoRequest;
        // Low byte 1..3 is reserved for Streamline; NVAPI sets bit 7.
        if (!(packed & 0xFFu) || (packed & 0xFFu) > 3u) return ReadResult::Changed;
        const uint64_t interval = interval_.load(std::memory_order_relaxed);
        const uint64_t thread = thread_.load(std::memory_order_relaxed);
        if (Serial(interval) != serial || Serial(thread) != serial ||
            flags_.load(std::memory_order_acquire) != flags)
            return ReadResult::Changed;
        request.frameLimitUs = static_cast<uint32_t>(interval);
        request.idThread = static_cast<uint32_t>(thread);
        request.virtualKey = static_cast<uint16_t>(packed >> 16);
        request.mode = static_cast<uint8_t>((packed & 0xFFu) - 1u);
        request.useMarkersToOptimize = ((packed >> 8) & 1u) != 0;
        return ReadResult::Ready;
    }

    ReadResult ReadNvapi(uint32_t serial, NvapiRequest& request) const
    {
        if (!serial) return ReadResult::NoRequest;
        const uint64_t flags = flags_.load(std::memory_order_acquire);
        if (Serial(flags) != serial) return ReadResult::Changed;
        const uint32_t packed = static_cast<uint32_t>(flags);
        if (!packed) return ReadResult::NoRequest;
        if ((packed & ~0xFu) != kNvapiFlag) return ReadResult::Changed;
        const uint64_t interval = interval_.load(std::memory_order_relaxed);
        const uint64_t low = thread_.load(std::memory_order_relaxed);
        const uint64_t high = deviceHigh_.load(std::memory_order_relaxed);
        if (Serial(interval) != serial || Serial(low) != serial || Serial(high) != serial)
            return ReadResult::Changed;
        for (size_t i = 0; i < kNvapiOpaqueWords; ++i) {
            const uint64_t word = opaque_[i].load(std::memory_order_relaxed);
            if (Serial(word) != serial)
                return ReadResult::Changed;
            request.opaque[i] = static_cast<uint32_t>(word);
        }
        if (flags_.load(std::memory_order_acquire) != flags)
            return ReadResult::Changed;
        request.frameLimitUs = static_cast<uint32_t>(interval);
        request.flags = packed & 0xFu;
        request.device = (static_cast<uint64_t>(static_cast<uint32_t>(high)) << 32) |
            static_cast<uint32_t>(low);
        return ReadResult::Ready;
    }

private:
    static constexpr uint32_t kNvapiFlag = 0x80u;
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
        "Reflex replay requires lock-free 64-bit atomic load/store");
    static constexpr uint64_t Tag(uint32_t serial, uint32_t value)
    {
        return (static_cast<uint64_t>(serial) << 32) | value;
    }
    static constexpr uint32_t Serial(uint64_t word)
    {
        return static_cast<uint32_t>(word >> 32);
    }
    std::atomic<uint64_t> interval_{0}, thread_{0}, deviceHigh_{0}, flags_{0};
    std::atomic<uint64_t> opaque_[kNvapiOpaqueWords]{};
    static_assert(sizeof(NvapiRequest::opaque) ==
        sizeof(NvapiSleepModePrefix::alignment) + sizeof(NvapiSleepModeV1::reserved));
};

} // namespace ReflexProbeReplay
