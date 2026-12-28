#include "sim/sim_cheats.hpp"

#include "sim/career_rewards.hpp"
#include "sim/cheat_value.hpp"
#include "sim/cheat_words.hpp"
#include "sim/clock.hpp"
#include "sim/code_source.hpp"
#include "sim/lot_class.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/want_refill.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace ts2::sim {

namespace {

CheatResult done() {
    CheatResult result;
    result.ok = true;
    return result;
}

CheatResult refused(std::string why) {
    CheatResult result;
    result.output.push_back(std::move(why));
    return result;
}

// Decimal, or hexadecimal after 0x and octal after 0 as in C. A word that is no number counts as 0.
long number(std::string_view word) {
    return std::strtol(std::string(word).c_str(), nullptr, 0);
}

SimObject* selectedSim(CheatLot& lot) {
    return lot.globals.size() > global::kSelectedPerson ? lot.world.find(lot.globals[global::kSelectedPerson]) : nullptr;
}

// An on/off word sets a simulator global to 1 or 0, which the scripts read. Without a word nothing happens.
CheatResult setGlobal(CheatLot* lot, std::span<const std::string_view> args, const CheatNames& names, std::size_t which) {
    if (args.size() < 2) {
        return done();
    }
    const auto on = cheatSwitch(args[1], names);
    if (!on) {
        return {};
    }
    if (lot != nullptr && which < lot->globals.size()) {
        lot->globals[which] = *on ? 1 : 0;
    }
    return done();
}

void addAspirationPoints(CheatLot& lot, std::string_view word) {
    constexpr std::size_t kPoints = 0xA1;  // in tens
    SimObject* sim = selectedSim(lot);
    if (sim == nullptr || sim->personData.size() <= kPoints) {
        return;
    }
    // BUGFIX: the original lets the points turn negative past 327,670.
    const auto added = std::clamp<std::int64_t>(number(word), INT32_MIN, INT32_MAX);
    const std::int64_t points = (std::int64_t{sim->personData[kPoints]} * 10 + added) / 10;
    sim->personData[kPoints] = static_cast<std::int16_t>(std::clamp<std::int64_t>(points, INT16_MIN, INT16_MAX));
}

// The levels by name or number: 0 failure, 1 bad, 2 neutral, 3 green, 4 gold and 5 platinum. The Sim gets
// the score halfway through the level.
void setAspirationLevel(CheatLot& lot, std::string_view word) {
    static constexpr std::string_view kNames[] = {"failure", "bad", "neutral", "green", "gold", "platinum"};
    constexpr std::size_t kLifeStage = 0x3A;
    SimObject* sim = selectedSim(lot);
    const auto* wants = lot.world.wantDefinitions();
    if (sim == nullptr || wants == nullptr || sim->personData.size() <= kLifeStage) {
        return;
    }
    const auto name = std::ranges::find_if(kNames, [&](std::string_view n) { return sameNoCase(n, word); });
    // BUGFIX: the original knows only "plat", and takes "platinum" for failure.
    const long level = name != std::end(kNames) ? static_cast<long>(name - std::begin(kNames)) : sameNoCase(word, "plat") ? 5 : std::clamp(number(word), 0L, 5L);
    const auto levels = wants->aspirationLevels.find(wantAgeCode(sim->personData[kLifeStage]));
    if (levels != wants->aspirationLevels.end()) {
        const auto at = static_cast<std::size_t>(level);
        const std::int64_t sum = std::int64_t{levels->second[at]} + levels->second[at + 1];
        giveAspiration(wants, sim->personData, static_cast<std::int32_t>(sum / 2), false);
    }
}

void unlockCareerRewards(CheatLot& lot) {
    const SimObject* sim = selectedSim(lot);
    const std::int16_t neighbor = sim != nullptr ? lot.world.neighborIdOf(*sim) : std::int16_t{0};
    if (lot.code == nullptr || neighbor == 0) {
        return;
    }
    for (const std::uint32_t guid : lot.code->objectTypeGuids()) {
        const ObjectType* type = lot.code->objectType(guid);
        if (type != nullptr && isCareerReward(*type) && !hasCareerReward(lot.world, neighbor, guid)) {
            giveCareerReward(lot.world, neighbor, guid);
        }
    }
}

// An apartment building can only be made of a lot whose apartments the game finds in order. The mailbox
// then changes its look.
bool readyForApartments(CheatLot& lot) {
    constexpr std::uint32_t kApartmentController = 0xD4B48AA2, kMailbox = 0x39CCF441;
    constexpr std::uint16_t kApartmentLife = 1;  // of the packs past the first 16
    if (lot.globals.size() <= global::kGameEditionHigh || (lot.globals[global::kGameEditionHigh] & kApartmentLife) == 0 || !lot.askTree) {
        return false;
    }
    const auto invalid = lot.askTree(0, kApartmentController, "CT - Any Invalid Apartment?");
    const std::int16_t mailbox = lot.world.firstWithGuid(kMailbox, false);
    if (invalid != 0 || mailbox == 0) {
        return false;
    }
    lot.askTree(mailbox, 0, "CT - Change Graphic");
    return true;
}

CheatResult changeLotZoning(CheatLot* lot, std::span<const std::string_view> args) {
    constexpr std::uint8_t kApartmentBuilding = 8;
    constexpr std::size_t kLotTypeGlobal = 0x29;
    struct Type {
        std::string_view word;
        std::uint8_t type;
    };
    // The help also names apartmentsublot, which the original doesn't take.
    static constexpr Type kTypes[] = {{"residential", 0},       {"community", 1}, {"dorm", 2},           {"greek", 3},
                                      {"secretsociety", 4},     {"hotel", 5},     {"secretvacationlot", 6}, {"secrethobbylot", 7},
                                      {"apartmentbase", kApartmentBuilding}, {"secretwitchlot", 10}};
    if (args.size() != 2) {
        return done();
    }
    const auto number = lot != nullptr ? lot->world.lotNumber() : std::nullopt;
    if (!number) {
        return refused("Only works in lot!");
    }
    const auto found = std::ranges::find(kTypes, args[1], &Type::word);
    if (found == std::end(kTypes) || (found->type == kApartmentBuilding && !readyForApartments(*lot))) {
        return refused("Bad lot type!");
    }
    lot->world.changeLotType(*number, found->type);
    if (kLotTypeGlobal < lot->globals.size()) {
        lot->globals[kLotTypeGlobal] = found->type;
    }
    return done();
}

CheatResult changeLotClass(CheatLot* lot, std::string_view word) {
    const auto number = lot != nullptr ? lot->world.lotNumber() : std::nullopt;
    if (!number || lot->code == nullptr) {
        return refused("No lot!");
    }
    if (word.empty()) {
        clearLotClass(lot->world, *lot->code, lot->globals);
        return done();
    }
    const std::uint32_t asked = word == "low" ? kLowClassLot : word == "middle" ? kMiddleClassLot : word == "high" ? kHighClassLot : 0;
    if (asked == 0) {
        return refused("Bad lot class!");
    }
    giveLotClass(lot->world, *lot->code, lot->globals, asked);
    return done();
}

} // namespace

CheatLot cheatLot(LotSimulation& simulation) {
    CheatLot lot{simulation.world(), simulation.globals(), [&simulation](std::uint32_t guid, const std::string& tree) { simulation.runNamedTree(guid, tree); }};
    lot.code = &simulation.code();
    lot.askTree = [&simulation](std::int16_t object, std::uint32_t type, const std::string& tree) -> std::optional<std::int16_t> {
        constexpr std::size_t kGlobalSimObject = 0x2A;  // object definition field
        if (object == 0) {
            const SimObject* any = simulation.world().nextAfter(0, [](const SimObject& o) { return o.definition.field(kGlobalSimObject) == 1; });
            object = any != nullptr ? any->id : std::int16_t{0};
        }
        const auto temps = type != 0 ? simulation.askTypeTree(object, type, tree, 0) : simulation.askObjectTree(object, tree);
        return temps ? std::optional((*temps)[0]) : std::nullopt;
    };
    return lot;
}

std::optional<CheatResult> runSimCheat(std::span<const std::string_view> args, CheatLot* lot, const CheatNames& names) {
    const std::string_view name = args[0];
    if (sameNoCase(name, "aging")) {
        return setGlobal(lot, args, names, global::kAging);
    }
    if (sameNoCase(name, "disablePuppyKittenAging")) {
        return setGlobal(lot, args, names, global::kNoPuppyKittenAging);
    }
    if (sameNoCase(name, "bugJarTimeDecay")) {
        return setGlobal(lot, args, names, global::kBugJarDecay);
    }
    if (sameNoCase(name, "aspirationPoints") || sameNoCase(name, "aspirationLevel")) {
        if (lot != nullptr && args.size() >= 2) {
            sameNoCase(name, "aspirationPoints") ? addAspirationPoints(*lot, args[1]) : setAspirationLevel(*lot, args[1]);
        }
        return done();
    }
    if (sameNoCase(name, "unlockCareerRewards")) {
        if (lot != nullptr) {
            unlockCareerRewards(*lot);
        }
        return done();
    }
    if (sameNoCase(name, "forceTwins")) {
        // A Sim's own debug tree leaves the mark that a birth reads.
        const SimObject* sim = lot != nullptr ? selectedSim(*lot) : nullptr;
        if (sim != nullptr && lot->askTree) {
            lot->askTree(sim->id, 0, "DEBUG - Force Twins");
        }
        return done();
    }
    if (sameNoCase(name, "changeLotZoning")) {
        return changeLotZoning(lot, args);
    }
    if (sameNoCase(name, "changeLotClassification")) {
        return args.size() == 2 && !args[1].empty() ? changeLotClass(lot, args[1]) : done();
    }
    if (sameNoCase(name, "clearLotClassValue")) {
        return changeLotClass(lot, {});
    }
    return std::nullopt;
}

} // namespace ts2::sim
