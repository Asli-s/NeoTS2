#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace ts2::content {

// The sort the game gives its build catalog lists (fences, stairs, fireplaces and roof patterns):
// by `key` ascending, with the classic introsort of the game's library. It doesn't keep items of
// one key in their order, so a list only comes out as the game's when it goes in as the game's, and
// std::sort, whose library differs, can't stand in for it.
template <typename T, typename Key>
void catalogSort(std::vector<T>& items, Key key) {
    const auto less = [&](const T& a, const T& b) { return key(a) < key(b); };
    constexpr std::ptrdiff_t kThreshold = 16;  // ranges this small are left to the insertion sort

    const auto median = [&](const T& a, const T& b, const T& c) -> const T& {
        if (less(a, b)) {
            return less(b, c) ? b : less(a, c) ? c : a;
        }
        return less(a, c) ? a : less(b, c) ? c : b;
    };
    const auto partition = [&](std::ptrdiff_t first, std::ptrdiff_t last, const T& pivot) {
        while (true) {
            while (less(items[static_cast<std::size_t>(first)], pivot)) {
                ++first;
            }
            --last;
            while (less(pivot, items[static_cast<std::size_t>(last)])) {
                --last;
            }
            if (first >= last) {
                return first;
            }
            std::swap(items[static_cast<std::size_t>(first)], items[static_cast<std::size_t>(last)]);
            ++first;
        }
    };
    // The heap sort a range falls back on when it splits too badly too often.
    const auto at = [&](std::ptrdiff_t i) -> T& { return items[static_cast<std::size_t>(i)]; };
    const auto adjust = [&](std::ptrdiff_t first, std::ptrdiff_t hole, std::ptrdiff_t length, T value) {
        const std::ptrdiff_t top = hole;
        std::ptrdiff_t child = 2 * hole + 2;
        while (child < length) {
            if (less(at(first + child), at(first + child - 1))) {
                --child;
            }
            at(first + hole) = std::move(at(first + child));
            hole = child;
            child = 2 * (child + 1);
        }
        if (child == length) {
            at(first + hole) = std::move(at(first + child - 1));
            hole = child - 1;
        }
        std::ptrdiff_t parent = (hole - 1) / 2;
        while (hole > top && less(at(first + parent), value)) {
            at(first + hole) = std::move(at(first + parent));
            hole = parent;
            parent = (hole - 1) / 2;
        }
        at(first + hole) = std::move(value);
    };
    const auto heapSort = [&](std::ptrdiff_t first, std::ptrdiff_t last) {
        const std::ptrdiff_t length = last - first;
        if (length >= 2) {
            for (std::ptrdiff_t parent = (length - 2) / 2;; --parent) {
                adjust(first, parent, length, at(first + parent));
                if (parent == 0) {
                    break;
                }
            }
        }
        for (; last - first > 1; --last) {
            T value = std::move(at(last - 1));
            at(last - 1) = std::move(at(first));
            adjust(first, 0, last - 1 - first, std::move(value));
        }
    };
    const auto introsort = [&](auto& self, std::ptrdiff_t first, std::ptrdiff_t last, int depth) -> void {
        while (last - first > kThreshold) {
            if (depth == 0) {
                heapSort(first, last);
                return;
            }
            --depth;
            const T pivot = median(at(first), at(first + (last - first) / 2), at(last - 1));
            const std::ptrdiff_t cut = partition(first, last, pivot);
            self(self, cut, last, depth);
            last = cut;
        }
    };
    const auto insert = [&](std::ptrdiff_t i, bool guarded, std::ptrdiff_t first) {
        T value = std::move(at(i));
        if (guarded && less(value, at(first))) {
            for (std::ptrdiff_t j = i; j > first; --j) {
                at(j) = std::move(at(j - 1));
            }
            at(first) = std::move(value);
            return;
        }
        std::ptrdiff_t j = i;
        while (less(value, at(j - 1))) {
            at(j) = std::move(at(j - 1));
            --j;
        }
        at(j) = std::move(value);
    };

    const auto n = static_cast<std::ptrdiff_t>(items.size());
    if (n < 2) {
        return;
    }
    int depth = 0;
    for (std::ptrdiff_t k = n; k != 1; k >>= 1) {
        ++depth;
    }
    introsort(introsort, 0, n, depth * 2);
    // Then insertion sorts: the first range with a test against its first item, and the rest without,
    // as the smallest item is in it by then.
    const std::ptrdiff_t head = n > kThreshold ? kThreshold : n;
    for (std::ptrdiff_t i = 1; i < head; ++i) {
        insert(i, true, 0);
    }
    for (std::ptrdiff_t i = head; i < n; ++i) {
        insert(i, false, 0);
    }
}

} // namespace ts2::content
