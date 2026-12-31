#include "content/family_friends.hpp"

#include "content/neighborhood.hpp"

#include <algorithm>
#include <limits>

namespace ts2::content {

namespace {

bool bothFriends(std::int16_t a, std::int16_t b, const RelationshipValue& relationship) {
    const auto friendOf = [&](std::int16_t from, std::int16_t to) {
        return (relationship(from, to, 1) & 0x30) != 0 || (relationship(from, to, 9) & 0x01) != 0;
    };
    return friendOf(a, b) && friendOf(b, a);
}

bool kin(std::int16_t a, std::int16_t b, const RelationshipValue& relationship) {
    return relationship(a, b, 3) != 0 || relationship(b, a, 3) != 0;
}

// Read as 16-bit values, as the simulator reads them.
RelationshipValue savedValues(const RelationshipMap& relationships) {
    return [&relationships](std::int16_t from, std::int16_t to, std::size_t index) {
        const auto r = relationships.find({from, to});
        return r != relationships.end() && index < r->second.size() ? std::int32_t{static_cast<std::int16_t>(r->second[index])} : 0;
    };
}

} // namespace

bool neighborsAreFriends(std::int16_t a, std::int16_t b, const RelationshipValue& relationship) {
    return !kin(a, b, relationship) && bothFriends(a, b, relationship);
}

std::int16_t familyFriends(const std::vector<std::uint32_t>& members, const std::vector<FriendNeighbor>& neighbors,
                           const RelationshipValue& relationship) {
    const auto isMember = [&](std::uint32_t guid) { return std::find(members.begin(), members.end(), guid) != members.end(); };
    std::vector<std::int16_t> memberIds;
    for (const std::uint32_t guid : members) {
        const auto first = std::find_if(neighbors.begin(), neighbors.end(), [&](const FriendNeighbor& n) { return n.guid == guid; });
        if (first != neighbors.end()) {
            memberIds.push_back(first->id);
        }
    }
    std::int16_t count = 0;
    for (const FriendNeighbor& n : neighbors) {
        if (isMember(n.guid) || n.family == 0) {
            continue;
        }
        if (std::any_of(memberIds.begin(), memberIds.end(), [&](std::int16_t m) { return neighborsAreFriends(n.id, m, relationship); })) {
            ++count;
        }
    }
    return count;
}

std::int16_t familyFriends(const Neighborhood& hood, std::uint32_t family) {
    constexpr std::size_t kFamilyPersonData = 0x3D;
    const auto f = hood.families.find(family);
    if (f == hood.families.end()) {
        return 0;
    }
    std::vector<FriendNeighbor> neighbors;
    for (const auto& [id, n] : hood.neighbors) {
        neighbors.push_back({id, n.guid, n.personData.size() > kFamilyPersonData ? n.personData[kFamilyPersonData] : std::int16_t{0}});
    }
    return familyFriends(f->second.members, neighbors, savedValues(hood.relationships));
}

std::set<std::uint32_t> friendsAndRelatives(const std::vector<std::uint32_t>& members, const std::vector<FriendNeighbor>& neighbors,
                                            const RelationshipMap& relationships) {
    const RelationshipValue relationship = savedValues(relationships);
    std::set<std::uint32_t> out;
    for (const std::uint32_t guid : members) {
        const auto member = std::find_if(neighbors.begin(), neighbors.end(), [&](const FriendNeighbor& n) { return n.guid == guid; });
        if (member == neighbors.end()) {
            continue;
        }
        const std::int16_t from = member->id;
        for (auto r = relationships.lower_bound({from, std::numeric_limits<std::int16_t>::min()}); r != relationships.end() && r->first.first == from; ++r) {
            const std::int16_t to = r->first.second;
            const auto back = relationships.find({to, from});
            if (r->second.empty() || back == relationships.end() || back->second.empty()) {
                continue;
            }
            const auto other = std::lower_bound(neighbors.begin(), neighbors.end(), to, [](const FriendNeighbor& n, std::int16_t id) { return n.id < id; });
            if (other == neighbors.end() || other->id != to || other->family == 0 || std::find(members.begin(), members.end(), other->guid) != members.end()) {
                continue;
            }
            if (bothFriends(from, to, relationship) || kin(from, to, relationship)) {
                out.insert(other->guid);
            }
        }
    }
    return out;
}

void dropUnlistedRelationships(RelationshipMap& relationships, const std::function<const std::vector<std::uint32_t>*(std::int16_t)>& listOf) {
    std::erase_if(relationships, [&](const auto& relationship) {
        const auto [from, to] = relationship.first;
        const auto* list = listOf(from);
        return list != nullptr && std::ranges::none_of(*list, [to](std::uint32_t id) { return static_cast<std::int16_t>(id) == to; });
    });
}

} // namespace ts2::content
