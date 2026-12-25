#include "sim/sim_groups.hpp"

#include "sim/inventory.hpp"
#include "sim/world.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

constexpr std::size_t kMark = 0, kNumber = 1, kLine = 2, kCount = 3, kFirstMember = 4;
constexpr std::int16_t kMarkValue = 14;
constexpr int kMostLines = 10000;  // where the game stops looking for a free line
// The deleted flag of an inventory token.
constexpr std::uint16_t kDeleted = 0x04;

std::int16_t propertyOf(const InventoryToken& token, std::size_t i) {
    return i < token.properties.size() ? token.properties[i] : std::int16_t{0};
}

std::uint32_t guidAt(const InventoryToken& token, std::size_t i) {
    return static_cast<std::uint32_t>(static_cast<std::uint16_t>(propertyOf(token, i + 1))) << 16 | static_cast<std::uint16_t>(propertyOf(token, i));
}

void writeMembers(InventoryToken& token, const SimGroups::Members& members) {
    token.properties.resize(kFirstMember + 2 * members.size());
    token.properties[kCount] = static_cast<std::int16_t>(members.size());
    std::size_t at = kFirstMember;
    for (const std::int32_t guid : members) {
        token.properties[at++] = static_cast<std::int16_t>(guid & 0xFFFF);
        token.properties[at++] = static_cast<std::int16_t>(guid >> 16);
    }
}

// The first line from `from` that has no name, 0 for none.
int freeLine(const World& world, int from) {
    const auto& names = world.savedNeighborhood()->groupNames;
    for (int line = std::max(from, 1); line < kMostLines; ++line) {
        if (static_cast<std::size_t>(line) > names.size() || names[static_cast<std::size_t>(line - 1)].empty()) {
            return line;
        }
    }
    return 0;
}

} // namespace

bool canJoinGroup(const World& world, std::int16_t neighbor) {
    constexpr std::size_t kSpecies = 0xBA, kGhostFlags = 0x44;
    constexpr std::int16_t kToddler = 2;
    return world.neighbor(neighbor) != nullptr && (world.neighborPersonValue(neighbor, kGhostFlags) & 1) == 0 &&
           world.neighborPersonValue(neighbor, kSpecies) == 0 && world.neighborPersonValue(neighbor, kLifeStagePersonData) > kToddler;
}

bool playableNeighbor(const World& world, std::int16_t neighbor) {
    constexpr std::size_t kFamily = 0x3D;
    constexpr std::int16_t kFirstTownieFamily = 32000;
    const std::int16_t family = world.neighborPersonValue(neighbor, kFamily);
    return family >= 1 && family < kFirstTownieFamily;
}

SimGroups::SimGroups(World& world) {
    const SavedNeighborhood* hood = world.savedNeighborhood();
    const Inventory* inventory = hood != nullptr ? world.inventory(InventoryKind::Global, 0) : nullptr;
    if (inventory == nullptr) {
        return;
    }
    next_ = hood->nextGroupNumber.value_or(1);
    for (const auto& token : inventory->singular) {
        if (token->guid != kToken) {
            continue;
        }
        Entry entry;
        entry.token = token;
        entry.number = propertyOf(*token, kNumber);
        entry.line = propertyOf(*token, kLine);
        entry.order = made_++;
        if (entry.number == 0) {
            entry.number = static_cast<std::int16_t>(next_++);
            entry.changed = numbered_ = true;
        }
        if (entry.line < 1 || static_cast<std::size_t>(entry.line) > hood->groupNames.size()) {
            continue;
        }
        // The count may be more than a broken token holds.
        const std::size_t held = token->properties.size() > kFirstMember ? (token->properties.size() - kFirstMember) / 2 : 0;
        const std::size_t count = std::min(held, static_cast<std::size_t>(std::max<std::int16_t>(propertyOf(*token, kCount), 0)));
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint32_t guid = guidAt(*token, kFirstMember + 2 * i);
            if (canJoinGroup(world, world.neighborIdWithGuid(guid))) {
                entry.members.insert(static_cast<std::int32_t>(guid));
            }
        }
        if (entry.members.empty()) {
            entry.exists = false;
            entry.changed = true;
        }
        entries_.insert_or_assign(hood->groupNames[static_cast<std::size_t>(entry.line - 1)], std::move(entry));
    }
}

SimGroups::Entry* SimGroups::find(const std::string& name) {
    const auto it = entries_.find(name);
    return it != entries_.end() && it->second.exists ? &it->second : nullptr;
}

std::vector<std::string> SimGroups::namesWith(std::uint32_t guid) const {
    std::map<std::size_t, std::string> inOrder;
    for (const auto& [name, entry] : entries_) {
        if (entry.exists && entry.members.contains(static_cast<std::int32_t>(guid))) {
            inOrder.emplace(entry.order, name);
        }
    }
    std::vector<std::string> names;
    for (auto& [order, name] : inOrder) {
        names.push_back(std::move(name));
    }
    return names;
}

const SimGroups::Members* SimGroups::members(const std::string& name) const {
    const auto it = entries_.find(name);
    return it != entries_.end() && it->second.exists ? &it->second.members : nullptr;
}

std::int16_t SimGroups::number(const std::string& name) const {
    const auto it = entries_.find(name);
    return it != entries_.end() && it->second.exists ? it->second.number : std::int16_t{0};
}

bool SimGroups::create(const std::string& name, std::uint32_t guid) {
    if (name.empty() || find(name) != nullptr) {
        return false;
    }
    Entry& entry = entries_[name];
    entry.exists = entry.changed = numbered_ = true;
    entry.order = made_++;
    entry.number = static_cast<std::int16_t>(next_++);
    entry.members = {static_cast<std::int32_t>(guid)};
    return true;
}

void SimGroups::add(const std::string& name, std::uint32_t guid) {
    if (Entry* entry = find(name)) {
        entry->members.insert(static_cast<std::int32_t>(guid));
        entry->changed = true;
    }
}

void SimGroups::remove(const std::string& name, std::uint32_t guid) {
    if (Entry* entry = find(name)) {
        entry->members.erase(static_cast<std::int32_t>(guid));
        entry->changed = true;
    }
}

void SimGroups::erase(const std::string& name) {
    if (Entry* entry = find(name)) {
        entry->exists = false;
        entry->members.clear();
        entry->changed = true;
    }
}

void SimGroups::store(World& world) {
    Inventory* inventory = world.savedNeighborhood() != nullptr ? world.inventory(InventoryKind::Global, 0) : nullptr;
    if (inventory == nullptr) {
        return;
    }
    // The game looks for a new group's line from the line it handled last.
    int line = 1;
    for (auto& [name, entry] : entries_) {
        if (!entry.changed) {
            continue;
        }
        entry.changed = false;
        if (entry.token && !entry.exists) {
            line = propertyOf(*entry.token, kLine);
            world.setGroupName(line, {});
            entry.token->flags |= kDeleted;
            std::erase(inventory->singular, entry.token);
        } else if (entry.token) {
            line = entry.line;
            writeMembers(*entry.token, entry.members);
            // BUGFIX: The original keeps the old number when a group is deleted and one of the same name
            // is made in the same visit, so the number the scripts were given names no group.
            entry.token->properties[kNumber] = entry.number;
        } else if (entry.exists) {
            line = freeLine(world, line);
            if (line == 0) {
                continue;
            }
            entry.line = static_cast<std::int16_t>(line);
            entry.token = std::make_shared<InventoryToken>();
            entry.token->guid = kToken;
            entry.token->properties = {kMarkValue, entry.number, entry.line};
            writeMembers(*entry.token, entry.members);
            inventory->singular.push_back(entry.token);
            world.setGroupName(line, name);
        }
    }
    if (numbered_) {
        world.setNextGroupNumber(next_);
        numbered_ = false;
    }
}

} // namespace ts2::sim
