#pragma once

#include "content/lot.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ts2::content {

// The terrain paints the ground lays by itself, from its slope and the water over it.
enum class GroundPaint : std::uint8_t { Cliff, ShallowSeabed, DeepSeabed, Beach };
constexpr std::size_t kGroundPaints = 4;

constexpr std::int32_t kPaintStepsPerTile = 4;  // paint points along a tile

// A lot's paint points with their up to three paints, and each paint's strength map.
class GroundPaints {
public:
    // Adds the ground's own paints to the lot where it has none yet.
    explicit GroundPaints(Lot& lot);

    // Whether the lot's paint points fit a ground of this many corners.
    bool fits(std::int32_t columns, std::int32_t rows) const;

    // The paint gets this strength at the point in place of any it had. Strength 0 takes it away.
    void set(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t strength);
    // Adds to the paint's strength at the point, up to 255.
    void add(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t strength);
    // Where a point's paints add up to more than 255, the cliff keeps its strength and the others are
    // scaled down to what it leaves.
    void evenOut(std::int32_t x, std::int32_t y);

private:
    std::size_t cellAt(std::int32_t x, std::int32_t y) const { return static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x); }
    std::size_t idOf(GroundPaint paint) const { return ids_[static_cast<std::size_t>(paint)]; }
    std::uint8_t* strength(std::size_t cell, std::size_t id) const;
    std::uint8_t* slots(std::size_t cell) const;
    void dropSlot(std::size_t cell, std::size_t slot) const;
    void dropUnseen(std::size_t cell) const;
    void remove(std::size_t cell, std::size_t id) const;
    std::uint8_t& listed(std::size_t cell, std::size_t id, std::uint8_t& own) const;

    std::array<std::size_t, kGroundPaints> ids_{};
    std::vector<std::vector<std::uint8_t>*> maps_;
    std::vector<std::uint8_t>* points_ = nullptr;
    std::uint32_t width_ = 0, height_ = 0;
};

} // namespace ts2::content
