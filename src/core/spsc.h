// Bounded single-producer single-consumer queue; never blocks or allocates.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>

template <class T, size_t N> class Spsc {
    static_assert((N & (N - 1)) == 0);
public:
    bool push(const T& v) {
        size_t h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) == N) return false;
        buf[h & (N - 1)] = v;
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        size_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        v = buf[t & (N - 1)];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N> buf{};
    alignas(64) std::atomic<size_t> head{0};
    alignas(64) std::atomic<size_t> tail{0};
};
