#include "content/missing_walls.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ts2::content {

namespace {

std::vector<std::pair<WallSegment, std::uint32_t>> sectionsOf(const Lot& lot, std::uint32_t graph, const std::vector<walllayer::Entry>& coverings,
                                                              const std::set<std::uint32_t>& missing) {
    std::vector<std::pair<WallSegment, std::uint32_t>> out;
    const auto layer = lot.wallLayers.find(graph);
    if (layer == lot.wallLayers.end()) {
        return out;
    }
    std::unordered_map<std::uint32_t, std::uint32_t> styles;
    for (const auto& c : coverings) {
        if (missing.contains(c.type)) {
            styles.emplace(c.wall, c.type);
        }
    }
    const wallgraph::PointIndex points(layer->second);
    for (const auto& w : layer->second.walls) {
        const auto style = styles.find(static_cast<std::uint32_t>(w.id));
        const auto* a = points(w.from);
        const auto* b = points(w.to);
        if (style != styles.end() && a != nullptr && b != nullptr) {
            out.push_back({{a->x, a->y, b->x, b->y, a->level}, style->second});
        }
    }
    return out;
}

// Takes out the posts at corners where no fence, half wall or fence arch stands. Returns whether there
// were any.
bool dropLoosePosts(Lot& lot) {
    const auto walls = lot.wallLayers.find(kWallGraphInstance);
    if (lot.fencePosts.empty() || walls == lot.wallLayers.end()) {
        return false;
    }
    std::set<std::tuple<std::int32_t, float, float>> held;
    const auto hold = [&](const wallgraph::WallGraph& graph, const auto& holds) {
        const wallgraph::PointIndex points(graph);
        for (const auto& w : graph.walls) {
            if (!holds(static_cast<std::uint32_t>(w.id))) {
                continue;
            }
            for (const auto* p : {points(w.from), points(w.to)}) {
                if (p != nullptr && usableCoordinate(p->x) && usableCoordinate(p->y)) {
                    held.emplace(p->level, p->x, p->y);
                }
            }
        }
    };
    std::unordered_set<std::uint32_t> fences;
    for (const auto& c : lot.savedWallCoverings) {
        if (walllayer::isFence(c.type)) {
            fences.insert(c.wall);
        }
    }
    hold(walls->second, [&](std::uint32_t id) { return fences.contains(id); });
    if (const auto arches = lot.wallLayers.find(kArchWallGraphInstance); arches != lot.wallLayers.end()) {
        hold(arches->second, [](std::uint32_t) { return true; });
    }
    return std::erase_if(lot.fencePosts, [&](const auto& p) {
               return !usableCoordinate(p.x) || !usableCoordinate(p.y) || !held.contains({p.level, p.x, p.y});
           }) > 0;
}

} // namespace

bool replaceMissingWalls(Lot& lot, const BuildScripts& scripts, const std::function<std::optional<WallManager::Fence>(std::uint32_t)>& fenceOf) {
    // With no wall styles read the install is broken, and every wall would seem to be missing.
    if (scripts.wallStyles.empty()) {
        return false;
    }
    const auto installed = [&](std::uint32_t style) { return WallManager::knownStyle(scripts, style) || fenceOf(style).has_value(); };
    std::set<std::uint32_t> seen, missing;
    const auto look = [&](std::uint32_t style) {
        if (seen.insert(style).second && !installed(style)) {
            missing.insert(style);
        }
    };
    for (const auto* coverings : {&lot.savedWallCoverings, &lot.archCoverings}) {
        for (const auto& c : *coverings) {
            look(c.type);
        }
    }
    for (const auto& p : lot.fencePosts) {
        look(p.fence);
    }
    if (missing.empty()) {
        return dropLoosePosts(lot);
    }
    const auto sections = sectionsOf(lot, kWallGraphInstance, lot.savedWallCoverings, missing);
    const auto arches = sectionsOf(lot, kArchWallGraphInstance, lot.archCoverings, missing);
    const WorldBounds b = lot.worldBounds.value_or(WorldBounds{});
    WallManager walls(lot.wallLayers, lot.grids, lot.savedWallCoverings, lot.wallPatterns, {b.minX, b.minY, b.minLevel, b.maxX, b.maxY, b.maxLevel}, scripts);
    walls.setFences(fenceOf);
    walls.setPosts(&lot.fencePosts);
    walls.setStageSides(&lot.stageWallCoverings, &lot.stageWallPatterns);
    walls.setArches(&lot.archCoverings);
    std::size_t swapped = 0, removed = 0;
    for (const auto* list : {&sections, &arches}) {
        for (const auto& [segment, style] : *list) {
            if (!walls.remove(segment)) {
                continue;
            }
            const auto other = lot.standInWalls.find(style);
            const bool in = other != lot.standInWalls.end() && installed(other->second) && walls.add(other->second, {}, {}, segment);
            ++(in ? swapped : removed);
        }
    }
    std::erase_if(lot.fencePosts, [&](const auto& p) { return missing.contains(p.fence); });
    walls.save();
    (void)dropLoosePosts(lot);
    refreshRoomWalls(lot);
    diag::info("missing fences: " + std::to_string(missing.size()) + " not installed, " + std::to_string(swapped) + " sections became their stand-in, " +
               std::to_string(removed) + " are left out");
    return true;
}

} // namespace ts2::content
