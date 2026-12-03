#include "formats/package_index_order.hpp"

#include "formats/game_hash_map.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace ts2::dbpf {

namespace {

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;

using TypeGroup = std::pair<std::uint32_t, std::uint32_t>;

std::uint32_t pairHash(const TypeGroup& g) {
    return g.first + g.second;
}

std::uint32_t instanceHash(const ResourceKey& key) {
    return key.instance;
}

} // namespace

std::vector<ResourceKey> largeIndexOrder(std::span<const ResourceKey> indexOrder, std::uint32_t ownGroup) {
    const auto groupOf = [&](const ResourceKey& k) { return TypeGroup{k.type, k.group == kLocalGroup ? ownGroup : k.group}; };
    hashmap::Map<TypeGroup, std::uint32_t (*)(const TypeGroup&)> map(pairHash);
    std::map<TypeGroup, std::vector<ResourceKey>> members;
    for (const ResourceKey& key : indexOrder) {
        map.insert(groupOf(key));
        members[groupOf(key)].push_back(key);
    }
    const std::size_t count = map.size();
    std::vector<std::vector<TypeGroup>> wanted(count);
    for (const TypeGroup& g : map.keys()) {
        wanted[pairHash(g) % count].push_back(g);
    }
    std::vector<TypeGroup> slots;
    slots.reserve(count);
    std::size_t donor = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!wanted[i].empty()) {
            slots.push_back(wanted[i].front());
            continue;
        }
        // The empty slots always match the pairs still waiting, so a donor is always found.
        while (donor < count && wanted[donor].size() < 2) {
            ++donor;
        }
        if (donor == count) {
            throw std::logic_error("package index order: no pair left for an empty slot");
        }
        slots.push_back(wanted[donor].back());
        wanted[donor].pop_back();
    }
    std::vector<ResourceKey> out;
    out.reserve(indexOrder.size());
    for (const TypeGroup& g : slots) {
        std::vector<ResourceKey>& list = members[g];
        std::sort(list.begin(), list.end(),
                  [](const ResourceKey& a, const ResourceKey& b) { return std::tie(a.instanceHigh, a.instance) < std::tie(b.instanceHigh, b.instance); });
        out.insert(out.end(), list.begin(), list.end());
    }
    return out;
}

std::vector<ResourceKey> writtenIndexOrder(std::span<const ResourceKey> listed, std::span<const IndexChange> changes) {
    hashmap::Map<ResourceKey, std::uint32_t (*)(const ResourceKey&)> map(instanceHash);
    for (const ResourceKey& key : listed) {
        map.insert(key);
    }
    for (const IndexChange& change : changes) {
        if (change.erase) {
            map.erase(change.key);
        } else {
            map.insert(change.key);
        }
    }
    return map.keys();
}

} // namespace ts2::dbpf
