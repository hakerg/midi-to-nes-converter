#pragma once
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

inline void parallel(size_t count, const std::function<void(size_t)>& job) {
    std::atomic<size_t> next = 0;
    std::vector<std::jthread> pool;
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency() * 3 / 4);
    for (unsigned t = 0; t < threads; t++)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < count;) job(i);
        });
}
