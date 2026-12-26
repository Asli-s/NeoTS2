#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::sim {

namespace message {
inline constexpr std::uint32_t kGameSaving = 0xACFD5984;
inline constexpr std::uint32_t kLiveModeChanged = 0x709AE21B;
inline constexpr std::uint32_t kScreenModeSet = 0x4C3220E7;
inline constexpr std::uint32_t kSeasonChanged = 0xB23B7D66;
} // namespace message

// A map walked in the order of the game's hash tables, which the order objects hear a message
// follows. A key belongs to the group of its remainder by the table's size. The groups go upwards,
// and in each one the newest key comes first. A full table grows to a larger prime, which turns
// around the order inside its groups.
template <class Value>
class HashOrdered {
public:
    struct Place {
        std::uint32_t group = 0;
        std::int64_t order = 0;
        auto operator<=>(const Place&) const = default;
    };
    using Entries = std::map<Place, std::pair<std::uint32_t, Value>>;

    typename Entries::iterator find(std::uint32_t key) {
        const auto place = places_.find(key);
        return place != places_.end() ? entries_.find(place->second) : entries_.end();
    }
    typename Entries::const_iterator find(std::uint32_t key) const {
        const auto place = places_.find(key);
        return place != places_.end() ? entries_.find(place->second) : entries_.end();
    }

    typename Entries::iterator add(std::uint32_t key, Value value) {
        if (entries_.size() + 1 > size_) {
            grow(entries_.size() + 1);
        }
        return put(key, std::pair(key, std::move(value)));
    }
    typename Entries::iterator erase(typename Entries::iterator at) {
        places_.erase(at->second.first);
        return entries_.erase(at);
    }

    const Entries& entries() const { return entries_; }
    Entries& entries() { return entries_; }

private:
    typename Entries::iterator put(std::uint32_t key, std::pair<std::uint32_t, Value> entry) {
        const Place place{key % size_, --newest_};
        places_.insert_or_assign(key, place);
        return entries_.emplace(place, std::move(entry)).first;
    }

    void grow(std::size_t needed) {
        static constexpr std::array<std::uint32_t, 10> kPrimes{193, 389, 769, 1543, 3079, 6151, 12289, 24593, 49157, 98317};
        const auto larger = std::ranges::find_if(kPrimes, [&](std::uint32_t prime) { return prime >= needed; });
        size_ = larger != kPrimes.end() ? *larger : kPrimes.back();
        Entries old = std::exchange(entries_, {});
        for (auto& [place, entry] : old) {
            put(entry.first, std::move(entry));
        }
    }

    Entries entries_;
    std::map<std::uint32_t, Place> places_;
    std::uint32_t size_ = 193;
    std::int64_t newest_ = 0;
};

// The messages objects subscribed to with nMessaging.SubscribeMessage: for each message id, the
// objects that hear it and the name of the tree each one runs when it comes.
class MessageSubscriptions {
public:
    using Subscribers = HashOrdered<std::string>;

    // The game keeps no limit. These bound what a runaway script can pile up. A name longer than a
    // tree's name can hold matches no tree, so keeping only its start changes nothing.
    static constexpr std::size_t kMaxSubscriptions = 1 << 16;
    static constexpr std::size_t kMaxNameLength = 255;

    bool subscribe(std::uint32_t message, std::int16_t object, std::string_view tree) {
        const auto id = static_cast<std::uint16_t>(object);
        std::string name(tree.substr(0, kMaxNameLength));
        auto at = byMessage_.find(message);
        if (at != byMessage_.entries().end()) {
            Subscribers& objects = at->second.second;
            if (const auto known = objects.find(id); known != objects.entries().end()) {
                known->second.second = std::move(name);
                return true;
            }
        }
        if (count_ >= kMaxSubscriptions) {
            return false;
        }
        if (at == byMessage_.entries().end()) {
            at = byMessage_.add(message, {});
        }
        at->second.second.add(id, std::move(name));
        ++count_;
        return true;
    }

    // A deleted object's subscriptions go with it.
    void dropObject(std::int16_t object) {
        for (auto at = byMessage_.entries().begin(); at != byMessage_.entries().end();) {
            Subscribers& objects = at->second.second;
            if (const auto known = objects.find(static_cast<std::uint16_t>(object)); known != objects.entries().end()) {
                objects.erase(known);
                --count_;
            }
            at = objects.entries().empty() ? byMessage_.erase(at) : std::next(at);
        }
    }

    const std::string* treeOf(std::uint32_t message, std::int16_t object) const {
        const auto at = byMessage_.find(message);
        if (at == byMessage_.entries().end()) {
            return nullptr;
        }
        const Subscribers& objects = at->second.second;
        const auto known = objects.find(static_cast<std::uint16_t>(object));
        return known != objects.entries().end() ? &known->second.second : nullptr;
    }

    // One step of a walk over the objects that hear a message. The trees run on the way may
    // subscribe and delete objects, so each step looks the list up again.
    struct Step {
        std::int16_t object = 0;
        std::string tree;
        Subscribers::Place place;
    };
    std::optional<Step> next(std::uint32_t message, const std::optional<Step>& last) const {
        const auto at = byMessage_.find(message);
        if (at == byMessage_.entries().end()) {
            return std::nullopt;
        }
        const Subscribers& objects = at->second.second;
        auto it = objects.entries().begin();
        if (last) {
            const auto still = objects.find(static_cast<std::uint16_t>(last->object));
            it = objects.entries().upper_bound(still != objects.entries().end() ? still->first : last->place);
        }
        if (it == objects.entries().end()) {
            return std::nullopt;
        }
        return Step{static_cast<std::int16_t>(it->second.first), it->second.second, it->first};
    }

    std::size_t size() const { return count_; }

    const HashOrdered<Subscribers>::Entries& all() const { return byMessage_.entries(); }

private:
    HashOrdered<Subscribers> byMessage_;
    std::size_t count_ = 0;
};

} // namespace ts2::sim
