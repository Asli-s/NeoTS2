#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace ts2::content {

struct Neighborhood;

// Relationship variable `index` neighbor `from` holds towards `to`, 0 when there is none.
using RelationshipValue = std::function<std::int32_t(std::int16_t from, std::int16_t to, std::size_t index)>;

// Friends as the neighbor fields count them: no relationship value 3 either way, and each a friend
// of the other (value 1 bit 4 or 5, or value 9 bit 0).
bool neighborsAreFriends(std::int16_t a, std::int16_t b, const RelationshipValue& relationship);

// A neighbor as the family friends count sees it: its family is its person data 0x3D, 0 for none.
struct FriendNeighbor {
    std::int16_t id = 0;
    std::uint32_t guid = 0;
    std::int16_t family = 0;
};

// A family's friends, as the family bin's popup and neighbor data field 9 show them: the neighbors
// outside the family, with a family of their own, who are friends of any of its members. Each
// member is the first neighbor of its GUID. `neighbors` come in id order.
std::int16_t familyFriends(const std::vector<std::uint32_t>& members, const std::vector<FriendNeighbor>& neighbors,
                           const RelationshipValue& relationship);
// The same from a neighborhood's saved records.
std::int16_t familyFriends(const Neighborhood& hood, std::uint32_t family);

using RelationshipMap = std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>>;

// Drops the records of neighbors a Sim's description doesn't list, which the game never reads.
// `listOf` gives a neighbor's list, null when it can't be read, and then its records stay.
void dropUnlistedRelationships(RelationshipMap& relationships, const std::function<const std::vector<std::uint32_t>*(std::int16_t)>& listOf);

// Neighbors outside the family, with a family of their own, who share saved relationships both ways
// with a member and are friends (value 1 bit 4 or 5, or value 9 bit 0, both ways) or kin (value 3
// either way). `neighbors` come in id order.
std::set<std::uint32_t> friendsAndRelatives(const std::vector<std::uint32_t>& members, const std::vector<FriendNeighbor>& neighbors,
                                            const RelationshipMap& relationships);

} // namespace ts2::content
