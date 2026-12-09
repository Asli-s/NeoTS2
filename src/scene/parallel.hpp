#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <system_error>
#include <thread>
#include <vector>

namespace ts2::scene {

// Calls `work(i)` for every i below `count` across the cores and returns once all are done. Each call
// must touch only its own data. If calls throw, the lowest i's exception is rethrown after all finish.
// Without spare threads it runs them in turn.
template <class Work>
void forEachIndex(std::size_t count, const Work& work) {
    if (count == 0) {
        return;
    }
    std::vector<std::exception_ptr> failed(count);
    std::atomic<std::size_t> next{0};
    const auto run = [&] {
        for (std::size_t i = next++; i < count; i = next++) {
            try {
                work(i);
            } catch (...) {
                failed[i] = std::current_exception();
            }
        }
    };
    const std::size_t threads = std::min<std::size_t>(count, std::max(1u, std::thread::hardware_concurrency()));
    std::vector<std::thread> helpers;
    for (std::size_t t = 1; t < threads; ++t) {
        try {
            helpers.emplace_back(run);
        } catch (const std::system_error&) {
            break;
        }
    }
    run();
    for (auto& h : helpers) {
        h.join();
    }
    for (const auto& f : failed) {
        if (f) {
            std::rethrow_exception(f);
        }
    }
}

} // namespace ts2::scene
