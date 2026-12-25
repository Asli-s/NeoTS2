#pragma once

#include "content/lot.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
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
    // Adds only the paint of this texture name where the lot doesn't have it, or nothing for an empty
    // one. The paint is what `brush` lays.
    GroundPaints(Lot& lot, const std::string& paint);

    // Whether the lot's paint points fit a ground of this many corners.
    bool fits(std::int32_t columns, std::int32_t rows) const;

    // The paint gets this strength at the point in place of any it had. Strength 0 takes it away.
    void set(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t strength);
    // Adds to the paint's strength at the point, up to 255.
    void add(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t strength);
    // Where a point's paints add up to more than 255, the cliff keeps its strength and the others are
    // scaled down to what it leaves.
    void evenOut(std::int32_t x, std::int32_t y);

    // What the paint brush does to a point: the brush's paint gains `amount`, up to 255, and every
    // other paint there loses 1.
    void brush(std::int32_t x, std::int32_t y, std::uint8_t amount);
    // Takes `amount` from every paint at the point but the cliff.
    void weaken(std::int32_t x, std::int32_t y, std::uint8_t amount);
    // Whether any paint shows at the point.
    bool painted(std::int32_t x, std::int32_t y) const;

    // A point's paints by their number on the lot, 0xFF for none, and their strengths.
    struct Point {
        std::array<std::uint8_t, 3> paints{0xFF, 0xFF, 0xFF}, strengths{};
    };
    Point at(std::int32_t x, std::int32_t y) const;
    void put(std::int32_t x, std::int32_t y, const Point& point);

private:
    // Takes the lot's paints with `wanted` added to them, and returns the numbers of those. Nothing is
    // taken when the lot has no room for them all.
    std::vector<std::size_t> open(Lot& lot, const std::vector<std::string>& wanted);
    void lower(std::size_t cell, std::size_t kept, std::uint8_t amount) const;
    std::size_t cellAt(std::int32_t x, std::int32_t y) const { return static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x); }
    std::size_t idOf(GroundPaint paint) const { return ids_[static_cast<std::size_t>(paint)]; }
    std::uint8_t* strength(std::size_t cell, std::size_t id) const;
    std::uint8_t* slots(std::size_t cell) const;
    void dropSlot(std::size_t cell, std::size_t slot) const;
    void dropUnseen(std::size_t cell) const;
    void remove(std::size_t cell, std::size_t id) const;
    std::uint8_t& listed(std::size_t cell, std::size_t id, std::uint8_t& own) const;

    static constexpr std::size_t kNoId = SIZE_MAX;
    std::array<std::size_t, kGroundPaints> ids_{kNoId, kNoId, kNoId, kNoId};
    std::size_t brush_ = kNoId;
    std::vector<std::vector<std::uint8_t>*> maps_;
    std::vector<std::uint8_t>* points_ = nullptr;
    std::uint32_t width_ = 0, height_ = 0;
};

// The terrain paints near each tile of a lot, which decide how steps on bare ground sound.
class PaintsUnderfoot {
public:
    PaintsUnderfoot() = default;
    explicit PaintsUnderfoot(const Lot& lot);

    // The sound of the lot's first paint within a tile of this one, however faint, or of its base
    // ground where there is none. `sounds` holds each installed paint's sound by its name in lower
    // case, and a paint it lacks counts as not there. Empty for a silent paint, nothing for a base
    // ground it lacks.
    std::optional<std::string> sound(int x, int y, const std::map<std::string, std::string>& sounds) const;

private:
    std::vector<std::string> names_;  // in lower case, the base ground last
    std::vector<std::uint64_t> near_;  // for each tile, a bit for each paint near it
    std::uint32_t width_ = 0, height_ = 0;
};

} // namespace ts2::content
