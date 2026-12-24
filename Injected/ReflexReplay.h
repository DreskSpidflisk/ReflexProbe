#pragma once

#include <atomic>
#include <cstdint>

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

enum class ReadResult { Ready, NoRequest, Changed };

// Use the existing native setter event serial as a unique publication tag.
// Three aligned lock-free atomic words avoid both a torn read and a writer
// lock. Even if game threads interleave their stores, the reader accepts
// only words belonging to the exact same request observed by the Controller.
// A mixed or superseded candidate is simply not replayed. No retries or
// additional atomic read-modify-write operations on the native call path.
class SavedRequest {
public:
    void Publish(uint32_t serial, const Request& request, bool replayable)
    {
        const uint32_t flags = replayable ?
            (static_cast<uint32_t>(request.virtualKey) << 16) |
            (static_cast<uint32_t>(request.useMarkersToOptimize) << 8) |
            (static_cast<uint32_t>(request.mode) + 1u) : 0u;
        interval_.store(Tag(serial, request.frameLimitUs), std::memory_order_relaxed);
        thread_.store(Tag(serial, request.idThread), std::memory_order_relaxed);
        flags_.store(Tag(serial, flags), std::memory_order_release);
    }

    ReadResult Read(uint32_t serial, Request& request) const
    {
        if (!serial) return ReadResult::NoRequest;
        const uint64_t flags = flags_.load(std::memory_order_acquire);
        if (Serial(flags) != serial) return ReadResult::Changed;
        const uint32_t packed = static_cast<uint32_t>(flags);
        if (!packed) return ReadResult::NoRequest;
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

private:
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
    std::atomic<uint64_t> interval_{0}, thread_{0}, flags_{0};
};

} // namespace ReflexProbeReplay
