#include "sim/lifetime_benefits.hpp"

#include "sim/vm.hpp"

#include <algorithm>
#include <memory>

namespace ts2::sim::lifetime_benefits {

namespace {

constexpr std::uint16_t kTranslation = 0x1019, kCosts = 0x101A;
constexpr std::size_t kNeighborId = 0x1F, kAspiration = 0x2E, kLifeStage = 0x3A, kEarned = 0xD9, kSpent = 0xDA;
constexpr std::uint32_t kLevelsToken = 0x33E355C0, kSecondaryToken = 0x53D08989;
constexpr int kGrowUp = 0x40;
// The levels token has 8 values. Tracks 1 to 4 keep their level in values 3 to 6.
constexpr std::size_t kTokenValues = 8, kFirstLevelValue = 3;

std::int16_t personValue(const SimObject& sim, std::size_t index) {
    return index < sim.personData.size() ? sim.personData[index] : 0;
}

std::shared_ptr<InventoryToken> findToken(Inventory& inventory, std::uint32_t guid) {
    for (auto* list : {&inventory.singular, &inventory.counted}) {
        for (const auto& token : *list) {
            if (token->guid == guid) {
                return token;
            }
        }
    }
    return nullptr;
}

int translated(const Tables& tables, int entry) {
    return entry >= 0 && static_cast<std::size_t>(entry) < tables.translation.size() ? tables.translation[static_cast<std::size_t>(entry)] : 0;
}

} // namespace

std::optional<Tables> loadTables(CodeSource& code) {
    const auto* translation = code.constants(kControllerGroup, kTranslation);
    if (translation == nullptr) {
        return std::nullopt;
    }
    Tables tables{*translation, {}, false};
    if (const auto* costs = code.constants(kControllerGroup, kCosts)) {
        tables.costs = *costs;
        tables.hasCosts = true;
    }
    return tables;
}

int aspirationIndex(int flags) {
    if (flags <= 0) {
        return -1;
    }
    for (int bit = 8; bit >= 0; --bit) {
        if ((flags & (1 << bit)) != 0) {
            return bit;
        }
    }
    return -1;
}

int benefitIndex(const Tables& tables, int track, int level, int primary, int secondary) {
    if (track == 1 || track == 2) {
        return translated(tables, track - 1) * kLevels + level;
    }
    if (track == 3) {
        return translated(tables, primary + 2) * kLevels + level;
    }
    if (level == 1) {
        return secondary < 0 ? kChooseSecondary : translated(tables, secondary + 2) + kChooseSecondary + 1;
    }
    return secondary < 0 ? -1 : translated(tables, secondary + 2) * kLevels + level - 1;
}

std::optional<State> load(World& world, std::int16_t sim) {
    const SimObject* person = world.find(sim);
    if (person == nullptr || !person->isPerson()) {
        return std::nullopt;
    }
    State state;
    state.sim = sim;
    state.neighbor = personValue(*person, kNeighborId);
    state.points = personValue(*person, kEarned) - personValue(*person, kSpent);
    // Toddlers and children by life stage (person data 0x3A): 2 and 3 to 15.
    const int stage = personValue(*person, kLifeStage);
    state.toddler = stage == 2;
    state.child = stage >= 3 && stage <= 15;
    const int aspiration = personValue(*person, kAspiration);
    state.growUp = aspiration == kGrowUp;
    if (Inventory* inventory = world.inventory(InventoryKind::Neighbor, state.neighbor)) {
        int secondaryFlag = 0;
        if (const auto token = findToken(*inventory, kSecondaryToken); token && !token->properties.empty()) {
            secondaryFlag = token->properties[0];
        }
        // Person data 0x2E holds both aspirations' flags.
        state.primary = aspirationIndex(aspiration ^ (secondaryFlag > 0 ? secondaryFlag : 0));
        state.secondary = secondaryFlag > 0 ? aspirationIndex(secondaryFlag) : -1;
        if (const auto token = findToken(*inventory, kLevelsToken)) {
            for (int track = 1; track <= kTracks; ++track) {
                const std::size_t value = kFirstLevelValue + static_cast<std::size_t>(track - 1);
                state.saved[static_cast<std::size_t>(track)] = value < token->properties.size() ? token->properties[value] : 0;
            }
        }
    }
    state.pending = state.saved;
    return state;
}

int cost(const Tables& tables, int index) {
    if (!tables.hasCosts) {
        return 1;
    }
    const int entry = index - 1;
    return entry >= 0 && static_cast<std::size_t>(entry) < tables.costs.size() ? tables.costs[static_cast<std::size_t>(entry)] : 0;
}

bool chosen(const State& state, int track, int level) {
    const auto t = static_cast<std::size_t>(track);
    return state.saved[t] >= level || state.pending[t] >= level;
}

bool canChoose(const State& state, const Tables& tables, int track, int level) {
    if (track >= 3 && state.aspirationTracksBlocked()) {
        return false;
    }
    const auto t = static_cast<std::size_t>(track);
    if (level <= state.saved[t]) {
        return false;
    }
    const int index = benefitIndex(tables, track, level, state.primary, state.secondary);
    // The check prices a level at 0 without BCON 0x101A, though choosing it then costs 1.
    const int price = tables.hasCosts ? cost(tables, index) : 0;
    return (price <= state.points && level == state.pending[t] + 1) || chosen(state, track, level);
}

void choose(State& state, const Tables& tables, int track, int level, bool checked) {
    const auto t = static_cast<std::size_t>(track);
    if (checked) {
        state.points -= cost(tables, benefitIndex(tables, track, level, state.primary, state.secondary));
        state.pending[t] = level;
        return;
    }
    for (int l = state.pending[t]; l >= level; --l) {
        state.points += cost(tables, benefitIndex(tables, track, l, state.primary, state.secondary));
    }
    state.pending[t] = level - 1;
}

void setSecondary(World& world, State& state, int flag) {
    SimObject* person = world.find(state.sim);
    Inventory* inventory = world.inventory(InventoryKind::Neighbor, state.neighbor);
    if (person == nullptr || inventory == nullptr || flag <= 0) {
        return;
    }
    auto token = findToken(*inventory, kSecondaryToken);
    const int old = token && !token->properties.empty() && token->properties[0] > 0 ? token->properties[0] : 0;
    if (kAspiration < person->personData.size()) {
        const int primary = personValue(*person, kAspiration) ^ old;
        person->personData[kAspiration] = static_cast<std::int16_t>(primary | flag);
    }
    if (!token) {
        token = std::make_shared<InventoryToken>();
        token->guid = kSecondaryToken;
        inventory->singular.push_back(token);
    }
    if (token->properties.empty()) {
        token->properties.resize(1, 0);
    }
    token->properties[0] = static_cast<std::int16_t>(flag);
    state.secondary = aspirationIndex(flag);
}

void dropSecondary(World& world, State& state) {
    SimObject* person = world.find(state.sim);
    Inventory* inventory = world.inventory(InventoryKind::Neighbor, state.neighbor);
    if (person == nullptr || inventory == nullptr) {
        return;
    }
    const auto token = findToken(*inventory, kSecondaryToken);
    if (!token || token->properties.empty() || token->properties[0] <= 0) {
        return;
    }
    if (kAspiration < person->personData.size()) {
        person->personData[kAspiration] = static_cast<std::int16_t>(personValue(*person, kAspiration) ^ token->properties[0]);
    }
    token->properties[0] = -1;
    state.secondary = -1;
}

int secondaryFlag(World& world, std::int16_t neighbor) {
    Inventory* inventory = world.inventory(InventoryKind::Neighbor, neighbor);
    const auto token = inventory != nullptr ? findToken(*inventory, kSecondaryToken) : nullptr;
    return token && !token->properties.empty() && token->properties[0] > 0 ? token->properties[0] : 0;
}

void setPrimary(World& world, SimObject& person, std::int16_t neighbor, int flag) {
    const int secondary = secondaryFlag(world, neighbor);
    if (secondary != 0 && secondary == flag) {
        findToken(*world.inventory(InventoryKind::Neighbor, neighbor), kSecondaryToken)->properties[0] = -1;
    }
    const auto value = static_cast<std::int16_t>(flag | secondary);
    if (kAspiration < person.personData.size()) {
        person.personData[kAspiration] = value;
    }
    if (auto* saved = world.neighborPersonData(neighbor); saved != nullptr && kAspiration < saved->size()) {
        (*saved)[kAspiration] = value;
    }
}

void accept(World& world, Vm& vm, CodeSource& code, const Tables& tables, const State& state) {
    SimObject* person = world.find(state.sim);
    if (person == nullptr) {
        return;
    }
    constexpr std::size_t kGlobalSimObject = 0x2A;  // object definition field
    const auto globalSim = [&world] {
        return world.nextAfter(0, [](const SimObject& o) { return o.definition.field(kGlobalSimObject) == 1; });
    };
    if (const auto tree = code.behaviorByName(kControllerGroup, "CT - GiveBenefits")) {
        for (int track = 1; track <= kTracks; ++track) {
            const auto t = static_cast<std::size_t>(track);
            for (int level = state.saved[t] + 1; level <= state.pending[t]; ++level) {
                const int benefit = benefitIndex(tables, track, level, state.primary, state.secondary) - 1;
                SimObject* runs = benefit >= 0 && benefit < kChooseSecondary ? globalSim() : nullptr;
                if (runs != nullptr) {
                    const std::int16_t args[] = {state.neighbor, static_cast<std::int16_t>(benefit), 0, 0};
                    (void)vm.runOnce(*runs, kControllerGroup, *tree, args);
                }
            }
        }
    }
    if (Inventory* inventory = world.inventory(InventoryKind::Neighbor, state.neighbor)) {
        auto token = findToken(*inventory, kLevelsToken);
        if (!token) {
            token = std::make_shared<InventoryToken>();
            token->guid = kLevelsToken;
            inventory->singular.push_back(token);
        }
        if (token->properties.size() < kTokenValues) {
            token->properties.resize(kTokenValues, 0);
        }
        for (int track = 1; track <= kTracks; ++track) {
            token->properties[kFirstLevelValue + static_cast<std::size_t>(track - 1)] =
                static_cast<std::int16_t>(state.pending[static_cast<std::size_t>(track)]);
        }
    }
    person = world.find(state.sim);  // a tree may have deleted it
    if (person != nullptr && kSpent < person->personData.size()) {
        person->personData[kSpent] = static_cast<std::int16_t>(personValue(*person, kEarned) - state.points);
    }
}

} // namespace lifetime_benefits
