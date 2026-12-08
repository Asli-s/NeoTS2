#include "content/family_friends.hpp"

#include "content/neighborhood.hpp"

#include <algorithm>

namespace ts2::content {

bool neighborsAreFriends(std::int16_t a, std::int16_t b, const RelationshipValue& relationship) {
    const auto friendOf = [&](std::int16_t from, std::int16_t to) {
        return (relationship(from, to, 1) & 0x30) != 0 || (relationship(from, to, 9) & 0x01) != 0;
    };
    if (relationship(a, b, 3) != 0 || relationship(b, a, 3) != 0) {
        return false;
    }
    return friendOf(a, b) && friendOf(b, a);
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
    const RelationshipValue relationship = [&](std::int16_t from, std::int16_t to, std::size_t index) {
        const auto r = hood.relationships.find({from, to});
        // Read as the simulator reads them, as 16-bit values.
        return r != hood.relationships.end() && index < r->second.size() ? std::int32_t{static_cast<std::int16_t>(r->second[index])} : 0;
    };
    return familyFriends(f->second.members, neighbors, relationship);
}

} // namespace ts2::content
