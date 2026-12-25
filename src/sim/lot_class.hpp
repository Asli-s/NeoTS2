#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace ts2::sim {

class CodeSource;
class World;

// A lot's class: low, middle or high, a flag of its description each. Scripts read the class of the
// lot being played from global 59, and the community lot controller brings Sims of the social groups
// that suit it. The class comes from the lot's standing, an amount of money its description keeps.
constexpr std::uint32_t kLowClassLot = 0x1000, kMiddleClassLot = 0x2000, kHighClassLot = 0x4000;

// The numbers of the community lot controller's neighborhood tuning (BCON 0x101B) the classes use.
struct LotClassTuning {
    // From how much on a lot is of the middle and of the high class.
    struct Limits {
        std::int32_t middle = 0, high = 0;
    };
    Limits home, apartment, community;
    std::int32_t communityStanding = 0;  // where every community lot starts
    std::int32_t neighborPercent = 0;    // how much of its neighbors' average moves a lot's standing
    std::int32_t neighborReach = 0;      // the square of the distance neighbors are within, in neighborhood tiles
    std::int32_t perWidthTile = 0;       // a home's standing for each tile of its width
    std::int32_t perMember = 0;          // and what each member of the household takes off

    // None when the game has no such tuning.
    static std::optional<LotClassTuning> from(CodeSource& code);
};

// The class flag for a lot of this type (see content::Neighborhood::lotTypes) and standing.
std::uint32_t lotClass(std::uint8_t type, std::uint32_t standing, const LotClassTuning& tuning);

// `standing` moved by the lots near `lot`: up by a part of their average standing when that is at
// least as high, else down by it. Lots without a standing don't count, nor do apartment buildings.
std::uint32_t movedByNeighbors(const World& world, std::int32_t lot, std::uint32_t standing, const LotClassTuning& tuning);

// The class as the script function Neighborhood:updateLotClass works it out: from the standing the lot
// has, always with a home's limits, and written to global 59 whichever lot it is. The game moves the
// standing by its neighbors only for a neighborPercent of 100 or more, which isn't done here. False then.
bool classFromScript(World& world, std::int32_t lot, const LotClassTuning& tuning, std::span<std::int16_t> globals);

// Works out the class of the lot being played as it loads, from the standing it was saved with moved by
// its neighbors. Only a community lot keeps the moved standing. A home's stays as it was saved, as the
// game's next save counts it among the lots nearby.
void classLoadedLot(World& world, CodeSource& code, std::span<std::int16_t> globals);

// Works it out again as the lot is saved. A home's standing then comes from `width`, its width in lot
// tiles, its household and `homeValue`, what it is worth. An apartment takes the average of its
// building's households.
void classSavedLot(World& world, CodeSource& code, std::span<std::int16_t> globals, std::int32_t width, std::int32_t homeValue);

// Gives the lot being played one of the class flags above, with a standing in the middle of that class.
void giveLotClass(World& world, CodeSource& code, std::span<std::int16_t> globals, std::uint32_t asked);

// Takes the lot's standing away, kept or not, and works out the class of a lot without one.
void clearLotClass(World& world, CodeSource& code, std::span<std::int16_t> globals);

} // namespace ts2::sim
