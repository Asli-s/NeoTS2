#pragma once

#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ts2::sim {

// What a pet has learned. Each command (Stay, Shake...) and behavior (Housebroken, Playful...) is an
// object type, and the pet's neighbor keeps a value for each in its data table 3. Object data 0x4B
// tells the kinds of learned things apart, and 0x4C numbers them.
namespace pet_learning {

constexpr std::uint32_t kDataTable = 3;
// A command counts as learned from this value on.
constexpr std::int32_t kLearnedFrom = 1000;

enum class Kind : std::uint16_t { Command = 0x95, Behavior = 0x96 };

struct Item {
    std::uint32_t type = 0;  // the object's GUID
    std::int32_t value = 0;  // -1000..1000

    bool operator==(const Item&) const = default;
};
// A neighbor's learned things of a kind, in the order the game lists them.
std::vector<Item> items(World& world, CodeSource& code, std::int16_t neighbor, Kind kind);
// Only the commands that count as learned.
std::vector<Item> learnedCommands(World& world, CodeSource& code, std::int16_t neighbor);

// The commands' object types by number (object data 0x4C).
std::map<std::int16_t, std::uint32_t> commandTypes(CodeSource& code);
// The commands a pet at `level` of a career still has to learn for its next promotion. The career's
// constants 0x1004 are pairs of a command's number and the level that needs it.
std::vector<std::uint32_t> commandsForPromotion(CodeSource& code, const ObjectType& career, int level,
                                                const std::map<std::int16_t, std::uint32_t>& commands, const std::vector<Item>& learned);

struct Texts {
    std::string name, description;
};
// A learned thing's name and description, from its catalog strings.
Texts texts(CodeSource& code, std::uint32_t type);
// What the opposite is called, for a behavior trained the other way (Yardbroken for Housebroken).
Texts oppositeTexts(CodeSource& code, std::uint32_t type);

// In ticks. "Learned Behaviors - Set Most Recent" keeps the behavior and its time in the pet's data table 7.
std::int32_t trainingTimeLeft(const SimObject& pet);
void countTrainingTime(SimObject& pet);

} // namespace pet_learning

} // namespace ts2::sim
