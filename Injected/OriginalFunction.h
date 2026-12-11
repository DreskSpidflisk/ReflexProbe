#pragma once
#include <atomic>

// Bind once for the lifetime of the injected process. A conflicting
// predecessor cannot replace the target of previously returned wrappers.
template<typename T>
inline bool BindOriginal(std::atomic<T*>& original, T* candidate, T* wrapper)
{
    if (!candidate || candidate == wrapper) return false;
    T* expected = nullptr;
    return original.compare_exchange_strong(expected, candidate,
        std::memory_order_acq_rel) || expected == candidate;
}
