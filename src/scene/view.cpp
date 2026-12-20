#include "scene/view.hpp"

#include "scene/lot_parts.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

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

} // namespace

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

bool cutDown(const WallInfo& wall, const View& view) {
    if (!wall.cuttable || wall.level != view.level || view.walls == WallView::Up) {
        return false;
    }
    if (view.walls == WallView::Down) {
        return true;
    }
    if (wall.roomLeft == wall.roomRight) {
        return wall.roomLeft;  // between two rooms always, outdoors on both sides never
    }
    const float dx = wall.x1 - wall.x0, dy = wall.y1 - wall.y0;
    constexpr float kFarBack = 1e5f;
    const std::array<float, 2> eye = view.eye ? *view.eye
                                              : std::array<float, 2>{(wall.x0 + wall.x1) / 2 - view.facing[0] * kFarBack,
                                                                     (wall.y0 + wall.y1) / 2 - view.facing[1] * kFarBack};
    // How far the camera is to the wall's left side (dy, -dx). A wall with a room on one side is cut
    // when the camera is on the other side, not on its line.
    const float left = (eye[0] - wall.x0) * dy - (eye[1] - wall.y0) * dx;
    return wall.roomLeft ? left < 0 : left > 0;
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
    std::vector<std::uint8_t> cut(scene.walls.size());
    for (std::size_t i = 0; i < scene.walls.size(); ++i) {
        cut[i] = cutDown(scene.walls[i], view);
    }
    auto isCut = [&](int wall) { return wall >= 0 && static_cast<std::size_t>(wall) < cut.size() && cut[static_cast<std::size_t>(wall)]; };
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
        case Part::WallHub: {
            // The cut version shows when all its walls are cut, the full one otherwise.
            const bool allCut = !instance.walls.empty() && std::all_of(instance.walls.begin(), instance.walls.end(), isCut);
            show = show && instance.cut == allCut;
            break;
        }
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
            show = show && std::none_of(instance.walls.begin(), instance.walls.end(), isCut) &&
                   (!instance.needsWallsUp || instance.level < view.level || view.walls == WallView::Up || instance.neighborHouse);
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
