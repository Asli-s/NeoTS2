#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace ts2::hashmap {

// The order the game's hash maps list their keys in, which some of its files keep. A map starts with
// 193 buckets (room asked for 100) and grows to the next size in the list once it would hold more
// keys than buckets. A new key goes to the front of its bucket, and growing moves each bucket's keys,
// front first, to the front of their new buckets. The map lists its buckets in order, each front first.
inline constexpr std::array<std::uint32_t, 28> kBucketCounts{
    53u,       97u,       193u,      389u,       769u,       1543u,      3079u,       6151u,       12289u,      24593u,
    49157u,    98317u,    196613u,   393241u,    786433u,    1572869u,   3145739u,    6291469u,    12582917u,   25165843u,
    50331653u, 100663319u, 201326611u, 402653189u, 805306457u, 1610612741u, 3221225473u, 4294967291u};

inline std::uint32_t bucketCountFor(std::uint64_t wanted) {
    const auto it = std::lower_bound(kBucketCounts.begin(), kBucketCounts.end(), wanted);
    if (it == kBucketCounts.end()) {
        throw std::runtime_error("hash map: more keys than the game's largest map holds");
    }
    return *it;
}

// `Key` needs ==, and `hash(key)` gives the number the bucket is taken from (modulo the count).
template <typename Key, typename Hash>
class Map {
public:
    explicit Map(Hash hash) : hash_(hash), buckets_(bucketCountFor(100)) {}

    // A test for `key`. A plain find on a 16-byte key fails to compile with clang and newer MSVC
    // libraries, which try to compare it as raw bytes.
    static auto same(const Key& key) {
        return [&key](const Key& k) { return k == key; };
    }

    // Adds `key` unless the map has it. Returns whether it was added.
    bool insert(const Key& key) {
        grow(count_ + 1);
        auto& bucket = buckets_[hash_(key) % buckets_.size()];
        if (std::find_if(bucket.begin(), bucket.end(), same(key)) != bucket.end()) {
            return false;
        }
        bucket.insert(bucket.begin(), key);
        ++count_;
        return true;
    }

    // Takes `key` out. Returns whether the map had it.
    bool erase(const Key& key) {
        auto& bucket = buckets_[hash_(key) % buckets_.size()];
        const auto it = std::find_if(bucket.begin(), bucket.end(), same(key));
        if (it == bucket.end()) {
            return false;
        }
        bucket.erase(it);
        --count_;
        return true;
    }

    // Takes every key out. The map keeps its buckets, as the game's does.
    void clear() {
        for (auto& bucket : buckets_) {
            bucket.clear();
        }
        count_ = 0;
    }

    std::size_t size() const { return count_; }
    std::size_t bucketCount() const { return buckets_.size(); }

    std::vector<Key> keys() const {
        std::vector<Key> out;
        out.reserve(count_);
        for (const auto& bucket : buckets_) {
            out.insert(out.end(), bucket.begin(), bucket.end());
        }
        return out;
    }

    const std::vector<std::vector<Key>>& buckets() const { return buckets_; }

private:
    void grow(std::uint64_t wanted) {
        if (wanted <= buckets_.size()) {
            return;
        }
        const std::uint32_t count = bucketCountFor(wanted);
        std::vector<std::vector<Key>> grown(count);
        for (const auto& bucket : buckets_) {
            for (const Key& key : bucket) {
                auto& to = grown[hash_(key) % count];
                to.insert(to.begin(), key);
            }
        }
        buckets_ = std::move(grown);
    }

    Hash hash_;
    std::vector<std::vector<Key>> buckets_;
    std::size_t count_ = 0;
};

} // namespace ts2::hashmap
