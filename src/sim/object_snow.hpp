#pragma once

#include "content/lot.hpp"
#include "sim/outside_grid.hpp"
#include "sim/rooms.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <tuple>

namespace ts2::sim {

// Which of a lot's objects and fences snow lies on: those out in the open. Storeys count from the
// ground's 0, and points are in the lot's tiles.
class SnowReach {
public:
    SnowReach() = default;
    // For the lot as it is built, with the objects now on it.
    SnowReach(const content::Lot& lot, const World& world);
    // For the lot as it was saved.
    explicit SnowReach(const content::Lot& lot);

    // Whether the point is open to the sky.
    bool open(std::int32_t storey, float x, float y) const;
    // The same without an object there that keeps the weather off.
    bool unsheltered(std::int32_t storey, float x, float y) const;
    // Whether an object stands under a roof, a floor or another object. One off the lot doesn't.
    bool shelters(const SimObject& object) const;
    bool liesOn(const World& world, const SimObject& object) const;

private:
    void readGrids(const content::Lot& lot);
    bool liesOnPortal(const SimObject& object, std::int32_t storey, float x, float y) const;

    OutsideGrid outside_;
    std::array<RoomMap, 2> regions_;
    // The tiles an object keeps the weather off, by storey, x and y.
    std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t>> sheltered_;
};

} // namespace ts2::sim
