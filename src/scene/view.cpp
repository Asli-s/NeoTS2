#include "scene/view.hpp"

#include "scene/lot_parts.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace ts2::scene {

namespace {

// A wall or hub made only of attic walls.
bool attic(const Scene& scene, const Instance& instance) {
    if ((instance.part != Part::Wall && instance.part != Part::WallHub) || instance.walls.empty()) {
        return false;
    }
    return std::all_of(instance.walls.begin(), instance.walls.end(), [&](int wall) {
        return wall >= 0 && static_cast<std::size_t>(wall) < scene.walls.size() && scene.walls[static_cast<std::size_t>(wall)].attic;
    });
}

// The tiles a line from the Sim toward the camera passes, until it is a wall's height above the Sim.
// Heading down an axis it starts a tile over, as in the original game.
std::vector<std::array<int, 2>> tilesTowardEye(const SimInView& sim) {
    constexpr float kWallHeight = 3;
    constexpr int kMostTiles = 512;  // far past any lot, for a camera at a broken place
    std::array<float, 3> d{sim.eye[0] - sim.at[0], sim.eye[1] - sim.at[1], sim.eye[2] - sim.at[2]};
    const float shorter = d[2] > kWallHeight ? kWallHeight / d[2] : 1;
    std::array<int, 2> tile{}, end{}, step{};
    std::array<float, 2> length{};
    for (std::size_t c = 0; c < 2; ++c) {
        const float move = d[c] * shorter;
        if (!(std::fabs(sim.at[c]) < 1e5f) || !(std::fabs(move) < 1e5f)) {
            return {};
        }
        step[c] = (move > 0) - (move < 0);
        tile[c] = static_cast<int>(std::floor(sim.at[c])) - (step[c] < 0 ? 1 : 0);
        end[c] = static_cast<int>(std::floor(sim.at[c] + move));
        length[c] = std::fabs(move);
    }
    const std::size_t far = length[0] > length[1] ? 0 : 1, near = 1 - far;
    std::vector<std::array<int, 2>> tiles;
    float off = length[near];
    while (static_cast<int>(tiles.size()) < kMostTiles && (step[far] > 0 ? tile[far] < end[far] : tile[far] > end[far])) {
        tiles.push_back(tile);
        if (length[far] <= off) {
            off -= length[far];
            tile[near] += step[near];
        } else {
            off += length[near];
            tile[far] += step[far];
        }
    }
    return tiles;
}

// Whether a wall stands between two of the tiles, or crosses one of them.
bool crosses(const WallInfo& wall, const std::vector<std::array<int, 2>>& tiles) {
    const auto [x0, y0, x1, y1] = wall.tiles;
    const int x = std::min(x0, x1), y = std::min(y0, y1);
    const auto has = [&](int tx, int ty) { return std::find(tiles.begin(), tiles.end(), std::array{tx, ty}) != tiles.end(); };
    if (x0 != x1 && y0 != y1) {
        return has(x, y);
    }
    return has(x, y) && (x0 == x1 ? has(x - 1, y) : has(x, y - 1));
}

} // namespace

void numberWallCorners(std::vector<WallInfo>& walls) {
    std::map<std::array<int, 3>, int> numbers;
    for (auto& wall : walls) {
        for (std::size_t end = 0; end < 2; ++end) {
            const std::array<int, 3> at{wall.level, wall.tiles[2 * end], wall.tiles[2 * end + 1]};
            wall.corners[end] = numbers.try_emplace(at, static_cast<int>(numbers.size())).first->second;
        }
    }
}

int topLevel(const Scene& scene) {
    int top = 0;
    for (const auto& instance : scene.instances) {
        if (instance.part != Part::Roof && !attic(scene, instance)) {
            top = std::max(top, instance.level);
        }
    }
    return top;
}

int everyLevel(const Scene& scene) {
    int top = 0;
    for (const auto& instance : scene.instances) {
        top = std::max(top, instance.level);
    }
    return top + 1;
}

int groundLevel(const Scene& scene) {
    return scene.groundLevel;
}

std::vector<std::int32_t> cutawayRooms(const Scene& scene, const std::vector<std::int32_t>& rooms) {
    std::vector<std::int32_t> regions;
    for (const auto& wall : scene.walls) {
        for (std::size_t side = 0; side < 2; ++side) {
            if (wall.regions[side] > 0 && std::find(rooms.begin(), rooms.end(), wall.rooms[side]) != rooms.end() &&
                std::find(regions.begin(), regions.end(), wall.regions[side]) == regions.end()) {
                regions.push_back(wall.regions[side]);
            }
        }
    }
    return regions;
}

bool cutDown(const WallInfo& wall, const View& view) {
    if (!wall.cuttable || wall.level != view.level || view.walls == WallView::Up) {
        return false;
    }
    if (view.walls == WallView::Down) {
        return true;
    }
    bool roomLeft = wall.roomLeft, roomRight = wall.roomRight;
    if (view.rooms) {
        const auto chosen = [&](std::int32_t region) { return std::find(view.rooms->begin(), view.rooms->end(), region) != view.rooms->end(); };
        roomLeft = chosen(wall.regions[0]);
        roomRight = chosen(wall.regions[1]);
    }
    if (roomLeft == roomRight) {
        return roomLeft;  // between two rooms always, outdoors on both sides never
    }
    const float dx = wall.x1 - wall.x0, dy = wall.y1 - wall.y0;
    constexpr float kFarBack = 1e5f;
    const std::array<float, 2> eye = view.eye ? *view.eye
                                              : std::array<float, 2>{(wall.x0 + wall.x1) / 2 - view.facing[0] * kFarBack,
                                                                     (wall.y0 + wall.y1) / 2 - view.facing[1] * kFarBack};
    // How far the camera is to the wall's left side (dy, -dx). A wall with a room on one side is cut
    // when the camera is on the other side, not on its line.
    const float left = (eye[0] - wall.x0) * dy - (eye[1] - wall.y0) * dx;
    return roomLeft ? left < 0 : left > 0;
}

std::vector<std::uint8_t> loweredWallEnds(const Scene& scene, const View& view) {
    std::vector<std::uint8_t> ends(scene.walls.size());
    if (view.walls != WallView::Cutaway) {
        for (std::size_t i = 0; i < scene.walls.size(); ++i) {
            ends[i] = cutDown(scene.walls[i], view) ? 3 : 0;
        }
        return ends;
    }
    int corners = 0;
    for (const auto& wall : scene.walls) {
        corners = std::max({corners, wall.corners[0] + 1, wall.corners[1] + 1});
    }
    const auto numbered = [](const WallInfo& wall) { return wall.corners[0] >= 0 && wall.corners[1] >= 0; };
    const auto at = [](const WallInfo& wall, std::size_t end) { return static_cast<std::size_t>(wall.corners[end]); };
    std::vector<std::uint8_t> between(static_cast<std::size_t>(corners));
    for (const auto& wall : scene.walls) {
        if (numbered(wall) && cutDown(wall, view)) {
            between[at(wall, 0)] = between[at(wall, 1)] = 1;
        }
    }
    auto lowered = between;
    for (const auto& wall : scene.walls) {
        if (wall.level != view.level || !wall.blocksLight || !numbered(wall)) {
            continue;
        }
        for (const std::size_t end : {std::size_t{0}, std::size_t{1}}) {
            if (!between[at(wall, 1 - end)]) {
                lowered[at(wall, end)] = 0;
            }
        }
    }
    if (view.sim && !view.rooms && view.sim->level == view.level) {
        const auto tiles = tilesTowardEye(*view.sim);
        for (const auto& wall : scene.walls) {
            if (wall.level == view.level && wall.cuttable && wall.blocksLight && numbered(wall) && crosses(wall, tiles)) {
                lowered[at(wall, 0)] = lowered[at(wall, 1)] = 1;
            }
        }
    }
    for (std::size_t i = 0; i < scene.walls.size(); ++i) {
        const auto& wall = scene.walls[i];
        if (wall.level == view.level && wall.cuttable && numbered(wall)) {
            ends[i] = static_cast<std::uint8_t>(lowered[at(wall, 0)] | lowered[at(wall, 1)] << 1);
        }
    }
    return ends;
}

std::uint8_t wallShadowsAt(const Mesh& mesh, const Transform& inLot, int level, const LotWalls& walls) {
    constexpr float kHuge = std::numeric_limits<float>::max();
    std::uint8_t out = 0;
    for (const auto& p : mesh.primitives) {
        const std::uint8_t group = objectshadow::wallShadowOf(p.group) & objectshadow::kSidedWallShadows;
        if (group == 0) {
            continue;
        }
        std::array<float, 3> low{kHuge, kHuge, kHuge}, high{-kHuge, -kHuge, -kHuge};
        // A model's groups can share one list of vertices, so only those of its triangles count.
        for (const std::uint32_t vertex : p.indices) {
            const std::size_t at = std::size_t{vertex} * 3;
            if (at + 2 >= p.positions.size()) {
                continue;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                low[k] = std::min(low[k], p.positions[at + k]);
                high[k] = std::max(high[k], p.positions[at + k]);
            }
        }
        if (low[0] > high[0]) {
            continue;
        }
        // The box around the group's own box turned and moved into place.
        std::array<float, 2> from{kHuge, kHuge}, to{-kHuge, -kHuge};
        for (int corner = 0; corner < 8; ++corner) {
            float v[3] = {corner & 1 ? high[0] : low[0], corner & 2 ? high[1] : low[1], corner & 4 ? high[2] : low[2]};
            inLot.apply(v, true);
            for (std::size_t k = 0; k < 2; ++k) {
                from[k] = std::min(from[k], v[k]);
                to[k] = std::max(to[k], v[k]);
            }
        }
        const auto wallOn = [&](int x0, int y0, int x1, int y1) {
            return walls.edges.contains(edgeKey(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1), static_cast<float>(y1), level));
        };
        if (objectshadow::wallBehind(from, to, wallOn)) {
            out |= group;
        }
    }
    return out;
}

std::vector<std::uint8_t> visibleInstances(const Scene& scene, const View& view) {
    const auto ends = loweredWallEnds(scene, view);
    auto endsOf = [&](int wall) { return wall >= 0 && static_cast<std::size_t>(wall) < ends.size() ? ends[static_cast<std::size_t>(wall)] : 0; };
    auto isCut = [&](int wall) { return endsOf(wall) == 3; };
    // A window, door or wall lamp hides with its walls. In cutaway one standing end under any part of a
    // wide window keeps it all up, as in the original. Walls on other storeys don't count.
    auto goneWithWalls = [&](const std::vector<int>& walls) {
        return std::any_of(walls.begin(), walls.end(), isCut) &&
               (view.walls != WallView::Cutaway || std::none_of(walls.begin(), walls.end(), [&](int wall) {
                   return wall >= 0 && static_cast<std::size_t>(wall) < scene.walls.size() &&
                          scene.walls[static_cast<std::size_t>(wall)].level == view.level && !isCut(wall);
               }));
    };
    // Build mode keeps doors, gates and windows in sight. Wall lamps still go.
    const auto keptByBuildMode = [&](const Instance& instance) {
        constexpr int kDoorType = 8, kWindowType = 9;
        return view.buildMode && (instance.shadowFacts.type == kDoorType || instance.shadowFacts.type == kWindowType);
    };
    // Whether the corner a hub's walls meet at is lowered.
    auto hubLowered = [&](const std::vector<int>& walls) {
        const auto known = [&](int wall) { return wall >= 0 && static_cast<std::size_t>(wall) < scene.walls.size(); };
        if (view.walls != WallView::Cutaway || walls.size() < 2 || !known(walls[0]) || !known(walls[1])) {
            return !walls.empty() && std::all_of(walls.begin(), walls.end(), isCut);
        }
        const auto& a = scene.walls[static_cast<std::size_t>(walls[0])].corners;
        const auto& b = scene.walls[static_cast<std::size_t>(walls[1])].corners;
        return (endsOf(walls[0]) & (a[0] == b[0] || a[0] == b[1] ? 1 : 2)) != 0;
    };
    std::vector<std::uint8_t> visible(scene.instances.size());
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& instance = scene.instances[i];
        if (instance.hidden) {
            continue;
        }
        if (instance.underside != Underside::None) {
            // The storey above the one looked at shows them only with Toggle Ceiling on and the
            // camera below its floor. The edges above walls show only with the toggle on, on the
            // storeys below too.
            const bool above = instance.level == view.level + 1 && view.ceilings && view.eyeHeight < instance.floorHeight;
            visible[i] = instance.underside == Underside::Floor ? instance.level <= view.level || above
                                                                : view.ceilings && (instance.level <= view.level || above);
            continue;
        }
        bool show = instance.part == Part::Other || instance.level <= view.level;
        switch (instance.part) {
        case Part::Roof:
            // With the walls up, a roof shows once the storey its eaves rest on is looked at, as
            // the game turns each saved level on. Dormer roofs a storey up stay off until then, and
            // the holes the main roof keeps under them show the rooms there.
            show = show && view.roofs && view.walls == WallView::Up && instance.level < view.level;
            break;
        case Part::Wall:
            show = show && instance.loweredEnds == (instance.walls.empty() ? 0 : endsOf(instance.walls.front()));
            break;
        case Part::WallHub:
            show = show && instance.cut == hubLowered(instance.walls);
            break;
        case Part::Grid:
            show = show && view.buildGrid;
            break;
        case Part::UpperGrid:
            show = view.buildGrid && instance.level < view.level;
            break;
        case Part::ActiveGrid:
            show = view.buildGrid && instance.level == view.level;
            break;
        case Part::Object:
            show = show && (keptByBuildMode(instance) || !goneWithWalls(instance.walls)) &&
                   (!instance.needsWallsUp || instance.level < view.level || view.walls == WallView::Up || instance.neighborHouse) &&
                   (!instance.goneWithWallsDown || instance.level < view.level || view.walls != WallView::Down || instance.neighborHouse);
            break;
        default:
            break;
        }
        visible[i] = show ? kShown : std::uint8_t{0};
        // A neighbor's house always has its walls up.
        const WallView walls = instance.neighborHouse ? WallView::Up : view.walls;
        if (show && instance.object != 0 && walls != WallView::Down) {
            const int shadows = objectshadow::kPlainWallShadow | (walls == WallView::Up ? instance.wallShadows : 0);
            visible[i] = static_cast<std::uint8_t>(kShown | shadows << 1);
        }
    }
    return visible;
}

} // namespace ts2::scene
