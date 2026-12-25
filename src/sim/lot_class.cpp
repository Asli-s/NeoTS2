#include "sim/lot_class.hpp"

#include "sim/code_source.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/world.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

constexpr std::size_t kLotClassGlobal = 59;
constexpr std::uint32_t kEveryClass = kLowClassLot | kMiddleClassLot | kHighClassLot;

// The game counts with 32-bit numbers that wrap around.
std::uint32_t product(std::int32_t a, std::int32_t b) {
    return static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b);
}

// Each object of this category (object data 0x3B) adds to the standing, as the game's
// LotClassification script lists it. The script's list of single objects is empty.
std::uint32_t objectsStanding(const World& world) {
    constexpr std::size_t kCategoryField = 0x3B;
    constexpr std::int16_t kCategory = 103;
    constexpr std::uint32_t kAdded = 500;
    std::uint32_t sum = 0;
    world.nextAfter(0, [&](const SimObject& object) {
        if (object.data[kCategoryField] == kCategory) {
            sum += kAdded;
        }
        return false;
    });
    return sum;
}

void giveClassAs(World& world, std::int32_t lot, std::uint8_t type, std::uint32_t standing, const LotClassTuning& tuning,
                 std::span<std::int16_t> globals) {
    const std::uint32_t flag = lotClass(type, standing, tuning);
    world.setLotFlags(lot, kEveryClass, false);
    world.setLotFlags(lot, flag, true);
    if (kLotClassGlobal < globals.size()) {
        globals[kLotClassGlobal] = static_cast<std::int16_t>(flag);
    }
}

void giveClass(World& world, std::int32_t lot, std::uint32_t standing, const LotClassTuning& tuning, std::span<std::int16_t> globals) {
    giveClassAs(world, lot, world.placedLotType(lot).value_or(lot_type::kResidential), standing, tuning, globals);
}

} // namespace

std::optional<LotClassTuning> LotClassTuning::from(CodeSource& code) {
    constexpr std::uint32_t kCommunityLotController = 0x0CCA243B;
    constexpr std::uint16_t kNeighborhoodTuning = 0x101B;
    constexpr std::size_t kEntries = 31;
    const ObjectType* controller = code.objectType(kCommunityLotController);
    const std::vector<std::int16_t>* table = controller != nullptr ? code.constants(controller->group, kNeighborhoodTuning) : nullptr;
    if (table == nullptr || table->size() < kEntries) {
        return std::nullopt;
    }
    const auto& t = *table;
    const auto amount = [&](std::size_t number, std::size_t unit) { return std::int32_t{t[number]} * t[unit]; };
    LotClassTuning out;
    out.home = {amount(0, 3), amount(1, 4)};
    out.apartment = {amount(15, 18), amount(16, 19)};
    out.community = {amount(25, 28), amount(26, 29)};
    out.communityStanding = amount(7, 8);
    out.neighborPercent = t[6];
    out.neighborReach = t[12];
    out.perWidthTile = t[10];
    out.perMember = t[11];
    return out;
}

std::uint32_t lotClass(std::uint8_t type, std::uint32_t standing, const LotClassTuning& tuning) {
    const auto& limits = type == lot_type::kApartment ? tuning.apartment : type == lot_type::kCommunity ? tuning.community : tuning.home;
    return standing < static_cast<std::uint32_t>(limits.middle) ? kLowClassLot
           : standing < static_cast<std::uint32_t>(limits.high) ? kMiddleClassLot
                                                                : kHighClassLot;
}

bool classFromScript(World& world, std::int32_t lot, const LotClassTuning& tuning, std::span<std::int16_t> globals) {
    // The game divides the percentage by 100 as whole numbers, so its own 30 comes to nothing.
    if (tuning.neighborPercent / 100 != 0) {
        return false;
    }
    const std::uint32_t standing = world.lotStanding(lot);
    world.setLotStanding(lot, standing, false);
    giveClassAs(world, lot, lot_type::kResidential, standing, tuning, globals);
    return true;
}

std::uint32_t movedByNeighbors(const World& world, std::int32_t lot, std::uint32_t standing, const LotClassTuning& tuning) {
    const auto here = world.placedLotCorner(lot);
    if (!here) {
        return standing;
    }
    std::uint32_t sum = 0, count = 0;
    for (const std::int32_t other : world.placedLotIds()) {
        const auto type = world.placedLotType(other);
        const auto there = world.placedLotCorner(other);
        if (type == lot_type::kApartments || !there || world.placedLotNeighborhood(other) != world.placedLotNeighborhood(lot)) {
            continue;
        }
        const std::int64_t dx = std::int64_t{(*there)[0]} - (*here)[0], dy = std::int64_t{(*there)[1]} - (*here)[1];
        const std::uint32_t theirs = type == lot_type::kCommunity ? static_cast<std::uint32_t>(tuning.communityStanding) : world.lotStanding(other);
        if (dx * dx + dy * dy < tuning.neighborReach && theirs != 0) {
            sum += theirs;
            ++count;
        }
    }
    // The lot itself is among those counted, so its own standing comes off again.
    if (count > 0) {
        sum -= standing;
    }
    const std::uint32_t average = count > 1 ? sum / (count - 1) : sum;
    const std::uint32_t moved = static_cast<std::uint32_t>(tuning.neighborPercent) * average / 100;
    return average < standing ? standing - moved : standing + moved;
}

void classLoadedLot(World& world, CodeSource& code, std::span<std::int16_t> globals) {
    const auto lot = world.lotNumber();
    const auto type = lot ? world.placedLotType(*lot) : std::nullopt;
    const auto tuning = type ? LotClassTuning::from(code) : std::nullopt;
    if (!tuning) {
        return;
    }
    const bool community = type == lot_type::kCommunity;
    const std::uint32_t standing = community ? static_cast<std::uint32_t>(tuning->communityStanding) : world.lotStanding(*lot);
    const std::uint32_t moved = movedByNeighbors(world, *lot, standing, *tuning);
    if (community) {
        world.setLotStanding(*lot, moved, true);
    }
    const bool fixed = type == lot_type::kApartments || world.lotStandingKept(*lot);
    giveClass(world, *lot, fixed ? world.lotStanding(*lot) : moved, *tuning, globals);
}

void classSavedLot(World& world, CodeSource& code, std::span<std::int16_t> globals, std::int32_t width, std::int32_t homeValue) {
    const auto lot = world.lotNumber();
    const auto type = lot ? world.placedLotType(*lot) : std::nullopt;
    const auto tuning = type ? LotClassTuning::from(code) : std::nullopt;
    if (!tuning) {
        return;
    }
    const std::uint32_t space = product(width, tuning->perWidthTile);
    const auto household = world.lotHousehold();
    std::uint32_t standing = 0;
    if (type == lot_type::kResidential) {
        if (household) {
            const auto members = static_cast<std::int32_t>(world.familyMemberGuids(*household).size());
            standing = space - product(members, tuning->perMember) + static_cast<std::uint32_t>(homeValue);
        }
    } else if (const auto tenants = world.lotApartments(*lot); type == lot_type::kApartment && !tenants.empty()) {
        constexpr std::size_t kFamily = 1;
        const auto count = static_cast<std::int32_t>(tenants.size());
        for (const auto& tenant : tenants) {
            // An apartment that isn't being played adds no value of its own.
            const bool played = household && tenant[kFamily] == *household;
            if (world.hasFamily(tenant[kFamily])) {
                standing += space - product(count, tuning->perMember) + static_cast<std::uint32_t>(played ? homeValue : 0);
            }
        }
        standing = static_cast<std::uint32_t>(static_cast<std::int32_t>(standing) / count);
    }
    standing += objectsStanding(world);
    world.setLotStanding(*lot, movedByNeighbors(world, *lot, standing, *tuning), false);
    giveClass(world, *lot, world.lotStanding(*lot), *tuning, globals);
}

void giveLotClass(World& world, CodeSource& code, std::span<std::int16_t> globals, std::uint32_t asked) {
    const auto lot = world.lotNumber();
    const auto type = lot ? world.placedLotType(*lot) : std::nullopt;
    const auto tuning = type ? LotClassTuning::from(code) : std::nullopt;
    if (!tuning) {
        return;
    }
    const auto& limits = type == lot_type::kApartment ? tuning->apartment : type == lot_type::kCommunity ? tuning->community : tuning->home;
    const std::int32_t half = (limits.high - limits.middle) / 2;
    const std::int32_t standing = asked == kLowClassLot ? limits.middle / 2 : (asked == kMiddleClassLot ? limits.middle : limits.high) + half;
    // An apartment building's description has no class, but its scripts still read the global.
    if (type != lot_type::kApartments) {
        world.setLotFlags(*lot, kEveryClass, false);
        world.setLotFlags(*lot, asked, true);
        world.setLotStanding(*lot, static_cast<std::uint32_t>(std::max(standing, 0)), false);
    }
    if (kLotClassGlobal < globals.size()) {
        globals[kLotClassGlobal] = static_cast<std::int16_t>(asked);
    }
}

void clearLotClass(World& world, CodeSource& code, std::span<std::int16_t> globals) {
    const auto lot = world.lotNumber();
    const auto tuning = lot ? LotClassTuning::from(code) : std::nullopt;
    if (tuning) {
        world.clearLotStanding(*lot);
        giveClass(world, *lot, 0, *tuning, globals);
    }
}

} // namespace ts2::sim
