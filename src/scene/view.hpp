#pragma once

#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::scene {

// The game's wall views: all walls up, cutaway, and all walls on the storey looked at down.
// Cutaway cuts down the walls on that storey between two rooms, and those with a room on one side
// when the camera is on the outdoor side.
enum class WallView { Up, Cutaway, Down };

// The selected Sim as cutaway sees it, in the lot's own frame (in tiles, up the scene's way).
struct SimInView {
    int level = 0;  // its storey
    std::array<float, 3> at{};
    std::array<float, 3> eye{};  // the camera
};

struct View {
    WallView walls = WallView::Up;
    int level = 0;                      // the storey looked at, everything above it is hidden
    std::array<float, 2> facing{0, 1};  // the way the camera looks, along the ground
    bool roofs = true;                  // roofs shown, those whose eaves rest at or below the storey looked at
    bool ceilings = false;              // the puck's Toggle Ceiling
    bool buildGrid = false;             // the tile grid of Buy and Build modes
    bool buildMode = false;             // doors, gates and windows stay when their walls are down
    float eyeHeight = 1e9f;             // the camera's height in the lot
    // Where the camera is, in the walls' frame. Without it, cutaway takes the camera as far back along `facing`.
    std::optional<std::array<float, 2>> eye;
    // Cutaway also cuts the walls between the camera and this Sim while its storey is looked at.
    std::optional<SimInView> sim;
    // A cutscene's rooms (see cutawayRooms). With them cutaway cuts only these rooms' walls, none
    // when there are none, and leaves `sim` out.
    std::optional<std::vector<std::int32_t>> rooms;
};

// The highest storey anything but a roof or an attic wall is on.
int topLevel(const Scene& scene);
// A storey above everything the lot has, roofs and attics too. Looking at it shows every
// storey, as an imposter or a house next door is drawn.
int everyLevel(const Scene& scene);
// The lowest storey the view goes down to: the lot's ground, as in the game. Under a house on a
// foundation that shows the ground with the foundation's walls and what stands beneath a deck.
// The storey below the ground (pools) is never looked at on its own.
int groundLevel(const Scene& scene);

// The regions of the game's room layer 0 the rooms `rooms` lie in, for View::rooms. Outdoors is none.
std::vector<std::int32_t> cutawayRooms(const Scene& scene, const std::vector<std::int32_t>& rooms);

// Whether a view cuts a wall down. Cutaway lowers wall corners by it (see loweredWallEnds).
bool cutDown(const WallInfo& wall, const View& view);

// The lowered ends of each of the scene's walls in a view, 1 the start and 2 the end. Walls down lowers
// both ends of every wall cut down. Cutaway lowers the corners between walls it cuts down, but only
// those whose neighbors along the walls are lowered too, so a wall slopes up to a corner left standing.
std::vector<std::uint8_t> loweredWallEnds(const Scene& scene, const View& view);

// What visibleInstances says of an instance: kShown when it is shown, and with it, one place up, the
// objectshadow::WallShadow bits of the wall shadow groups drawn with it.
constexpr std::uint8_t kShown = 1;
constexpr bool wallShadowShown(std::uint8_t group, std::uint8_t shown) {
    return ((shown >> 1) & group) != 0;
}

// Which of a lot object's wall shadow groups have a wall behind them, placed as `inLot` is in the
// lot's own frame on grid level `level`.
std::uint8_t wallShadowsAt(const Mesh& mesh, const Transform& inLot, int level, const LotWalls& walls);

// Which of the scene's instances a view shows, 0 for one not shown (see kShown). Roofs show only with
// the walls up: those whose eaves rest on the storey looked at or below it. Attic walls go with the
// storey their roof's eaves rest on, and doors and windows with the walls they sit in, except in
// Build mode, which always shows them. Floors' undersides show up to the storey looked at, and one
// storey above it while the ceilings are turned on and the camera is below that storey's floor.
std::vector<std::uint8_t> visibleInstances(const Scene& scene, const View& view);

} // namespace ts2::scene
