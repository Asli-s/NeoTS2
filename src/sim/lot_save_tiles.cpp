#include "sim/lot_save.hpp"

#include "content/lot.hpp"
#include "diag/log.hpp"
#include "formats/array3d.hpp"
#include "formats/lot_grid.hpp"
#include "formats/resource_types.hpp"
#include "formats/world_db.hpp"
#include "sim/lot_save_detail.hpp"
#include "sim/tile_objects.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ts2::sim {

namespace {

// On the game's axes, whose x is a position's y. An object that spans tiles is on each as its negative id.
class TileLists {
public:
    using List = std::vector<std::uint32_t>;

    TileLists(array3d::ListGrid grid, const std::array<std::int32_t, 6>& bounds, const World& world, std::unordered_set<std::int32_t> saved)
        : grid_(std::move(grid)), bounds_(bounds), world_(world), saved_(std::move(saved)) {}

    bool fits() const {
        const auto span = [&](std::size_t axis) { return std::int64_t{bounds_[axis + 3]} - bounds_[axis] + 1; };
        return span(0) == grid_.width && span(1) == grid_.height && span(2) == grid_.levels && grid_.width != 0 && grid_.height != 0 &&
               grid_.cells.size() == std::size_t{grid_.width} * grid_.height * grid_.levels;
    }

    void followMoves() {
        std::unordered_set<std::int32_t> listed;
        for (const List& list : grid_.cells) {
            for (const std::uint32_t entry : list) {
                listed.insert(idOf(entry));
            }
        }
        std::vector<const SimObject*> moved;
        std::unordered_set<std::int32_t> movedIds;
        world_.nextAfter(0, [&](const SimObject& o) {
            // BUGFIX: older versions of NeoTS2 saved the lists as they had loaded them, so what was bought or
            // born there is in none. The original would leave it out of them for good.
            if (saved_.contains(o.id) && (world_.putSinceLoad(o) || (standing(o) && !listed.contains(o.id)))) {
                moved.push_back(&o);
                movedIds.insert(o.id);
            }
            return false;
        });
        if (moved.empty()) {
            return;
        }
        for (List& list : grid_.cells) {
            std::erase_if(list, [&](std::uint32_t entry) { return movedIds.contains(idOf(entry)); });
        }
        std::ranges::sort(moved, [](const SimObject* a, const SimObject* b) { return std::tie(a->tileOrder, a->id) < std::tie(b->tileOrder, b->id); });
        for (const SimObject* o : moved) {
            if (standing(*o)) {
                put(*o);
            }
        }
    }

    // The repair the original makes before a save.
    void repair() {
        std::set<std::int32_t> gone, laidWrong;
        for (std::size_t cell = 0; cell < grid_.cells.size(); ++cell) {
            repairTile(cell, gone, laidWrong);
        }
        takeOffFootprints(gone);
        takeOffFootprints(laidWrong);
        for (const std::int32_t id : laidWrong) {
            layFootprint(*find(id));
        }
    }

    const array3d::ListGrid& grid() const { return grid_; }

private:
    static std::uint32_t negative(std::int32_t id) { return 0U - static_cast<std::uint32_t>(id); }
    static std::int32_t idOf(std::uint32_t entry) {
        constexpr std::uint32_t kLastId = 0x7FFF;
        const std::uint32_t id = entry <= kLastId ? entry : 0U - entry;
        return id <= kLastId ? static_cast<std::int32_t>(id) : 0;
    }

    const SimObject* find(std::int32_t id) const { return id > 0 && saved_.contains(id) ? world_.find(static_cast<std::int16_t>(id)) : nullptr; }

    std::optional<std::size_t> cellAt(std::int64_t x, std::int64_t y, std::int64_t level) const {
        if (x < bounds_[0] || y < bounds_[1] || level < bounds_[2] || x > bounds_[3] || y > bounds_[4] || level > bounds_[5]) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(((level - bounds_[2]) * grid_.width + (x - bounds_[0])) * grid_.height + (y - bounds_[1]));
    }
    std::optional<std::size_t> homeOf(const SimObject& o) const {
        return o.tile ? cellAt(o.tile->y, o.tile->x, std::int64_t{o.tile->level} - 1) : std::nullopt;
    }
    bool standing(const SimObject& o) const { return homeOf(o) && !inSlot(o) && standsOnTile(o, *o.tile) && !keptOffLists(o); }

    std::vector<std::array<float, 4>> footprint(const SimObject& o) const {
        return world_.spanningFootprint() ? world_.spanningFootprint()(o) : std::vector<std::array<float, 4>>{};
    }

    void put(const SimObject& o) {
        if (spansTiles(o)) {
            layFootprint(o);
        } else {
            grid_.cells[*homeOf(o)].push_back(static_cast<std::uint32_t>(o.id));
        }
    }

    void layFootprint(const SimObject& o) {
        std::set<std::size_t> cells;
        // Clamped first, as a broken size could overflow a whole number.
        const auto tile = [](float v, std::int32_t low, std::int32_t high) {
            return static_cast<std::int32_t>(std::floor(std::clamp(v, static_cast<float>(low) - 1, static_cast<float>(high) + 1)));
        };
        for (const auto& [lowX, lowY, highX, highY] : footprint(o)) {
            if (!std::isfinite(lowX) || !std::isfinite(lowY) || !std::isfinite(highX) || !std::isfinite(highY)) {
                continue;
            }
            for (std::int32_t x = tile(lowX, bounds_[0], bounds_[3]); x <= tile(highX, bounds_[0], bounds_[3]); ++x) {
                for (std::int32_t y = tile(lowY, bounds_[1], bounds_[4]); y <= tile(highY, bounds_[1], bounds_[4]); ++y) {
                    if (const auto cell = cellAt(x, y, std::int64_t{o.level} - 1)) {
                        cells.insert(*cell);
                    }
                }
            }
        }
        for (const std::size_t cell : cells) {
            grid_.cells[cell].push_back(negative(o.id));
        }
    }

    // An object without a footprint, as when its model is missing, keeps the tiles it was saved on.
    bool covers(const SimObject& o, std::size_t cell) const {
        const std::size_t onLevel = cell % (std::size_t{grid_.width} * grid_.height);
        const float x = static_cast<float>(bounds_[0]) + static_cast<float>(onLevel / grid_.height);
        const float y = static_cast<float>(bounds_[1]) + static_cast<float>(onLevel % grid_.height);
        const auto rects = footprint(o);
        return rects.empty() || std::ranges::any_of(rects, [&](const std::array<float, 4>& r) {
            return r[0] < r[2] && r[1] < r[3] && r[0] < x + 1 && r[1] < y + 1 && r[2] > x && r[3] > y;
        });
    }

    void repairTile(std::size_t cell, std::set<std::int32_t>& gone, std::set<std::int32_t>& laidWrong) {
        std::vector<std::uint32_t> off;
        for (const std::uint32_t entry : grid_.cells[cell]) {
            const std::int32_t id = idOf(entry);
            const SimObject* o = find(id);
            if (o == nullptr) {
                off.push_back(entry);
                gone.insert(id);
            } else if (!standing(*o)) {
                off.push_back(static_cast<std::uint32_t>(id));
                gone.insert(id);
            } else if (spansTiles(*o)) {
                if (!laidWrong.contains(id) && !covers(*o, cell)) {
                    laidWrong.insert(id);
                }
            } else if (const std::size_t home = *homeOf(*o); home != cell) {
                off.push_back(static_cast<std::uint32_t>(id));
                List& there = grid_.cells[home];
                if (std::ranges::find(there, id, idOf) == there.end()) {
                    there.push_back(static_cast<std::uint32_t>(id));
                }
            }
        }
        for (const std::uint32_t entry : off) {
            List& list = grid_.cells[cell];
            if (const auto at = std::ranges::find(list, entry); at != list.end()) {
                list.erase(at);
            }
        }
    }

    void takeOffFootprints(const std::set<std::int32_t>& ids) {
        if (ids.empty()) {
            return;
        }
        for (List& list : grid_.cells) {
            std::erase_if(list, [&](std::uint32_t entry) { return entry > 0x7FFFFFFF && ids.contains(idOf(entry)); });
        }
    }

    array3d::ListGrid grid_;
    std::array<std::int32_t, 6> bounds_;  // the lowest x, y and level, then the highest
    const World& world_;
    std::unordered_set<std::int32_t> saved_;
};

std::vector<std::uint8_t> cellBytes(const array3d::ListGrid& lists) {
    std::vector<std::uint8_t> bytes;
    const auto add = [&](std::uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::uint8_t>(v >> shift));
        }
    };
    for (const auto& cell : lists.cells) {
        add(static_cast<std::uint32_t>(cell.size()));
        for (const std::uint32_t entry : cell) {
            add(entry);
        }
    }
    return bytes;
}

} // namespace

bool putTileLists(dbpf::PackageImage& package, const World& world) {
    using lot_save_detail::bodyOf;
    const auto lists = std::ranges::find_if(package.resources, [](const dbpf::StoredResource& r) {
        return r.key.type == types::kArray3D && r.key.instance == content::kListGridInstance;
    });
    const auto bounds = std::ranges::find_if(package.resources, [](const dbpf::StoredResource& r) { return r.key.type == types::kWorldDatabase; });
    if (lists == package.resources.end() || bounds == package.resources.end()) {
        return false;
    }
    try {
        const std::vector<std::uint8_t> body = bodyOf(*lists);
        auto record = lotgrid::readGrid(body);
        const auto database = worlddb::readAnyVersion(bodyOf(*bounds));
        const auto map = lot_save_detail::mapOf(package);
        if (!record || !database || !map) {
            return false;
        }
        std::unordered_set<std::int32_t> saved;
        for (const auto& [id, type] : map->objects) {
            saved.insert(id);
        }
        TileLists tiles(array3d::parseLists(body), database->values, world, std::move(saved));
        if (!tiles.fits()) {
            return false;
        }
        tiles.followMoves();
        tiles.repair();
        std::vector<std::uint8_t> cells = cellBytes(tiles.grid());
        if (cells == record->cells) {
            return false;
        }
        record->cells = std::move(cells);
        *lists = dbpf::storeResource(lists->key, lotgrid::writeGrid(*record));
        return true;
    } catch (const std::exception& ex) {
        diag::warning(std::string("save: the lists of the objects on each tile are kept as they were loaded: ") + ex.what());
        return false;
    }
}

} // namespace ts2::sim
