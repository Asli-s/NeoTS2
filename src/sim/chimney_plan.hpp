#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

// Temp 2 of a piece's "CT - Get Link Data" tree. A stove is a hearth.
enum class FireplacePiece : std::int16_t { None, Mantle, Chimney, Cap, Hearth, HearthPipe, PipeCap, Foundation };

constexpr bool isFireside(FireplacePiece piece) { return piece == FireplacePiece::Mantle || piece == FireplacePiece::Hearth; }

enum class ChimneyPart { Chimney, Top, TopFootprint, Foundation };

// Levels count from 0, the ground's.
struct ChimneyPiece {
    ChimneyPart part = ChimneyPart::Chimney;
    int level = 0;
    int elevation = 0;  // over its level's floor, a storey is 3
    bool operator==(const ChimneyPiece&) const = default;
};

struct ChimneySite {
    int level = 0;
    int highest = 0;
    bool hearth = false;
    // The mantle joins a standing chimney, so nothing is built below it and a low storey is no problem.
    bool joins = false;
    bool onFoundation = false;                   // the chimney's whole tile is a house's foundation
    std::function<bool(int level)> heldUp;  // at the mantle
    std::function<float(int level)> floorHeight;  // at the chimney
    std::function<bool(int level)> closed;  // a room or roof is at the chimney
    float roofHeight = 0;  // 0 for none
};

struct ChimneyPlan {
    std::vector<ChimneyPiece> pieces;  // from the bottom up
    std::size_t below = 0;  // how many come before the mantle or hearth
};

// Where the chimney stands from its mantle, in tiles along the simulation's x and y, for the mantle's
// facing (object data 1).
std::array<int, 2> chimneyOffset(std::int16_t facing);

// None when the mantle's storey is too low.
std::optional<ChimneyPlan> planChimney(const ChimneySite& site);

} // namespace ts2::sim
