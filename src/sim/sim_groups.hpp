#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ts2::sim {

class World;
struct InventoryToken;

// The groups of Sims a neighborhood keeps to invite together, as the group windows change them.
// Each is a "Token - Saved Group" in the neighborhood's own inventory: its properties are 14, the
// group's number, the line of its name in the string table 0x1F4 (from 1), the count of its members
// and each member's GUID as its low and high half. Nothing reaches the neighborhood before store().
class SimGroups {
public:
    // A member's GUID, signed because the game lists members in that order.
    using Members = std::set<std::int32_t>;
    static constexpr std::uint32_t kToken = 0xAFE3C527;

    // Reads the saved groups. Members who are gone or can't be in a group are left out, and so is a
    // group left with none.
    explicit SimGroups(World& world);

    // The names of the groups the Sim is in, the saved ones first in the order they are kept.
    std::vector<std::string> namesWith(std::uint32_t guid) const;
    // Null for no such group.
    const Members* members(const std::string& name) const;
    std::int16_t number(const std::string& name) const;

    // Makes a group of one. Names tell upper from lower case, and a used one makes nothing.
    bool create(const std::string& name, std::uint32_t guid);
    void add(const std::string& name, std::uint32_t guid);
    void remove(const std::string& name, std::uint32_t guid);
    void erase(const std::string& name);

    // Writes the changed groups into the neighborhood's inventory and its table of group names.
    void store(World& world);

private:
    struct Entry {
        bool exists = true;
        std::int16_t number = 0, line = 0;
        std::size_t order = 0;  // among the groups as saved, new ones after them
        Members members;
        std::shared_ptr<InventoryToken> token;  // null for a new group
        bool changed = false;
    };
    Entry* find(const std::string& name);

    std::map<std::string, Entry> entries_;
    std::size_t made_ = 0;
    std::int32_t next_ = 1;
    bool numbered_ = false;  // a number was given out
};

// Whether a neighbor can be in a group: a living human from child to elder.
bool canJoinGroup(const World& world, std::int16_t neighbor);

// Whether the player can play this neighbor's household, not true for townies.
bool playableNeighbor(const World& world, std::int16_t neighbor);

} // namespace ts2::sim
