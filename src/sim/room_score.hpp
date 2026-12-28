#pragma once

#include "sim/happiness.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>

namespace ts2::content {
struct BuildingPrices;
struct BuildScripts;
struct Lot;
} // namespace ts2::content

namespace ts2::fcns {
struct Tunings;
} // namespace ts2::fcns

namespace ts2::sim {

class CodeSource;
class RoomMap;
class World;
struct SimObject;

struct RoomScoreTunings {
    // Average worth of a covering that earns all of the points.
    float bestWall = 14, bestFloor = 23;
    // The objects give the rest.
    float floorShare = 0.25f, wallShare = 0.25f, lightShare = 0.2f;
    float dark = 0.55f, bright = 0.9f;
    float cellTiles = 5;

    static RoomScoreTunings from(const fcns::Tunings* tunings);
};

// How nice each room of a lot is, which every Sim's Environment motive is set to each time its motives
// decay. A room gets up to 50 points for its objects and up to 25 each for its floor and its wall
// coverings, less what dirty and broken things take away. Outdoors counts in cells of 5 by 5 tiles.
class RoomScores {
public:
    RoomScores() = default;
    // Adds up the floors and walls of `lot`. `rooms` is its room map.
    RoomScores(const content::Lot& lot, const RoomMap& rooms, const content::BuildScripts& scripts, const content::BuildingPrices& prices,
               const RoomScoreTunings& tunings = {});

    // Objects without a model, by `hasModel`, are left out.
    void countObjects(const World& world, CodeSource& code, const std::function<bool(const SimObject&)>& hasModel = {});

    // The score where a Sim is, -100 to 100, and 0 off the lot. In the dark it is up to 20 lower:
    // `light` is how bright the floor there is (0 to 1), and none counts as well lit.
    float at(const SimObject& sim, std::optional<float> light) const;

    // One room's or outdoor cell's points. `roomKey` and `cellKey` give the numbers.
    float value(std::int32_t key) const;
    static std::int32_t roomKey(std::int32_t room);
    static std::int32_t cellKey(std::int32_t column, std::int32_t row);

private:
    struct Room {
        std::int32_t tiles = 0, wallSides = 0;
        float floors = 0, walls = 0, objects = 0;
        float buildingCrap = 0, objectCrap = 0;
    };

    RoomScoreTunings tunings_;
    std::map<std::int32_t, Room> rooms_;
    std::optional<ScoreCurve> objectsWanted_;  // what a room's objects are measured against, by the root of its size
};

} // namespace ts2::sim
