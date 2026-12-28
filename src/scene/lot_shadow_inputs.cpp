#include "scene/lot_shadow.hpp"

#include "content/awnings.hpp"
#include "content/lot.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene_builder.hpp"
#include "scene/roof_plan.hpp"
#include "scene/scene.hpp"
#include "scene/wall_runs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ts2::scene::lotshadow {

Inputs fromLot(const content::Lot& lot, const std::function<std::optional<float>(std::uint32_t covering)>& fenceHeight,
              const content::PagodaTuning& pagodas, const std::function<bool(std::uint32_t covering)>& halfWall) {
    Inputs in;
    const auto floors = lot.grids.find(content::kFloorGridInstance);
    if (floors == lot.grids.end() || floors->second.elementSize != 8) {
        return in;
    }
    const auto& g = floors->second;
    // Levels count from the ground storey, as walls save them. Levels below the ground cast no shadow.
    const int ground = content::groundGridLevel(lot);
    in.width = static_cast<int>(g.width);
    in.height = static_cast<int>(g.height);
    in.levels = static_cast<int>(g.levels) - ground;
    in.corner = [heights = Heights(lot), ground](int x, int y, int level) {
        return heights.corner(level + ground, static_cast<float>(x), static_cast<float>(y));
    };
    // The floor grid keeps its quarters west, north, east, south, as the shadow numbers them.
    in.floorAt = [g, ground](int x, int y, int level, int quarter) {
        return g.contains(level + ground, x, y) && g.i16(level + ground, x, y, static_cast<std::size_t>(quarter)) != 0;
    };
    const auto regions = lot.grids.find(content::kPlatformRegionGridInstance);
    const auto onStage = [&](int x, int y, int level) {
        return regions != lot.grids.end() && cornerOnStage(regions->second, level + ground, static_cast<float>(x), static_cast<float>(y));
    };
    for (const auto& w : wallruns::wallsOf(lot, nullptr)) {
        Wall sw{w.level, w.x0, w.y0, w.x1, w.y1};
        if (const auto height = fenceHeight ? fenceHeight(w.covering) : std::nullopt) {
            sw.fence = true;
            sw.fenceHeight = *height;
            if (halfWall && halfWall(w.covering) && onStage(w.x0, w.y0, w.level) && onStage(w.x1, w.y1, w.level)) {
                sw.fenceHeight += kStageHeight;
            }
        }
        in.walls.push_back(sw);
    }
    // Each roof stands on its saved level's floor at its first corner (a diagonal roof at that corner's
    // whole tile). They go in the game's order, so a higher roof covers a lower one.
    auto shadowRoofs = std::make_shared<std::vector<ShadowRoof>>();
    const Heights heights(lot);
    std::vector<const roofs::Roof*> byId;
    for (const auto& roof : lot.roofs) {
        if (sensibleRoof(roof)) {
            byId.push_back(&roof);
        }
    }
    std::stable_sort(byId.begin(), byId.end(), [](const roofs::Roof* a, const roofs::Roof* b) {
        return a->level0 != b->level0 ? a->level0 < b->level0 : a->id < b->id;
    });
    for (const roofs::Roof* roof : byId) {
        const int level = content::gridIndex(lot, roof->level0);
        if (auto grid = RoofGrid::of(*roof, heights.corner(level, roof->x0, roof->y0), &pagodas)) {
            shadowRoofs->push_back({std::move(grid), std::nullopt, std::nullopt});
        } else if (auto diagonal = DiagonalRoof::of(*roof, heights.corner(level, std::trunc(roof->x0), std::trunc(roof->y0)), pagodas)) {
            shadowRoofs->push_back({std::nullopt, std::move(diagonal), std::nullopt});
        } else if (auto shaped = LotRoof::of(*roof, lot, heights, &pagodas); shaped && shaped->round) {
            shadowRoofs->push_back({std::nullopt, std::nullopt, std::move(shaped->round)});
        }
    }
    in.roofs = std::move(shadowRoofs);
    if (const auto awnings = lot.grids.find(content::kAwningGridInstance); awnings != lot.grids.end() && awnings->second.elementSize == 8) {
        const auto& tiles = awnings->second;
        const int width = std::min(in.width, static_cast<int>(tiles.width)), height = std::min(in.height, static_cast<int>(tiles.height));
        for (int level = 0; level < in.levels; ++level) {
            for (int x = 0; x < width; ++x) {
                for (int y = 0; y < height; ++y) {
                    if (tiles.contains(level + ground, x, y) && static_cast<std::int32_t>(tiles.u32(level + ground, x, y, 0)) != -1) {
                        in.awnings.push_back({level, x, y});
                    }
                }
            }
        }
    }
    return in;
}

float fenceTop(const Scene& scene, const std::string& post, const std::string& rail) {
    auto same = [](const std::string& a, const std::string& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                   return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
               });
    };
    float top = 0;
    for (const auto& mesh : scene.meshes) {
        if (!same(mesh.name, post.empty() ? rail : post)) continue;
        for (const auto& p : mesh.primitives) {
            for (std::size_t i = 2; i < p.positions.size(); i += 3) {
                // Past 16 is a broken model, not a fence.
                if (std::isfinite(p.positions[i]) && p.positions[i] <= 16) top = std::max(top, p.positions[i]);
            }
        }
    }
    return top;
}

} // namespace ts2::scene::lotshadow
