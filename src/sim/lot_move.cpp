#include "sim/lot_move.hpp"

#include "content/lot.hpp"
#include "formats/qfs.hpp"
#include "sim/beach_shape.hpp"
#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace ts2::sim {

using movedetail::Ground;
using movedetail::Kind;
using movedetail::ObjectRef;
using movedetail::Vertex;

namespace {

constexpr float kTile = 10.0f;
// The flag of an apartment's own lot standing in its building, left out of the neighborhood's lot
// lookups.
constexpr std::uint32_t kTenantLot = 0x10;
// What the drop sets on a moved lot (0x100, which brings 0x20 with it) and clears (1).
constexpr std::uint32_t kMovedFlags = 0x120, kClearedFlags = 0x1;
// Heights closer than this count as the same.
constexpr float kSameHeight = 0.01f;
// Objects reach into a tile only past this much of it.
constexpr float kTileReach = 0.93f;
// Object bounds and lot sides past these come only from broken files. They are cut to them so tile
// sums can't overflow.
constexpr float kMostTiles = 1.0e6f;
constexpr std::uint32_t kMostLotSide = 4096;
// A road's corners and centre lie this far over the ground.
constexpr float kRoadLift = 0.4f;
// The game's lot description type for an apartment building, whose tenants move with it.
constexpr std::uint8_t kApartmentBuilding = 8;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

float asFloat(std::uint32_t bits) { return std::bit_cast<float>(bits); }
std::uint32_t asBits(float f) { return std::bit_cast<std::uint32_t>(f); }

// A quarter turn's offset of the lot vertex (i, j) of a lot w by d tiles.
Vertex turned(int turn, std::int32_t i, std::int32_t j, std::int32_t w, std::int32_t d) {
    switch (turn) {
    case 0: return {i, j};
    case 1: return {j, w - i};
    case 2: return {w - i, d - j};
    default: return {d - j, i};
    }
}

// Facings are read as bytes, so a broken file can hold any value. The mask keeps the turn in 0 to 3.
int turnOf(std::uint8_t facing, std::uint8_t ownFacing) { return (facing - ownFacing) & 3; }

bool overlaps(const TileRect& a, const TileRect& b) { return b.x0 < a.x1 && a.x0 < b.x1 && b.y0 < a.y1 && a.y0 < b.y1; }

// Bounds in world units and a tile rect scaled to them, edges included.
bool boundsTouch(const std::array<float, 4>& b, const TileRect& r) {
    return b[0] <= static_cast<float>(r.x1) * kTile && static_cast<float>(r.x0) * kTile <= b[2] && b[1] <= static_cast<float>(r.y1) * kTile &&
           static_cast<float>(r.y0) * kTile <= b[3];
}

} // namespace

namespace movedetail {

Ground::Ground(MoveHood& hood)
    : hood_(hood), width_(static_cast<std::int32_t>(hood.terrain.width)), height_(static_cast<std::int32_t>(hood.terrain.height)),
      columns_(hood.terrain.heightColumns), rows_(hood.terrain.heightRows) {}

float Ground::heightAt(std::int32_t x, std::int32_t y) const {
    if (x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= columns_ || static_cast<std::uint32_t>(y) >= rows_) {
        return 0;
    }
    return hood_.terrain.heights[static_cast<std::size_t>(y) * columns_ + static_cast<std::size_t>(x)];
}

void Ground::setHeight(std::int32_t x, std::int32_t y, float h) {
    if (x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= columns_ || static_cast<std::uint32_t>(y) >= rows_) {
        return;
    }
    float& at = hood_.terrain.heights[static_cast<std::size_t>(y) * columns_ + static_cast<std::size_t>(x)];
    if (at != h) {
        at = h;
        changed_.insert({x, y});
    }
}

float Ground::groundAt(float x, float y) const {
    const float fx = x / kTile, fy = y / kTile;
    const auto i = static_cast<std::int32_t>(std::floor(fx)), j = static_cast<std::int32_t>(std::floor(fy));
    if (i < 0 || j < 0 || i >= width_ || j >= height_) {
        return 0;
    }
    const double u = fx - static_cast<float>(i), v = fy - static_cast<float>(j);
    const double h00 = heightAt(i, j), h10 = heightAt(i + 1, j), h01 = heightAt(i, j + 1), h11 = heightAt(i + 1, j + 1);
    if (u >= v) {
        return static_cast<float>(h00 + (h10 - h00) * u + (h11 - h10) * v);
    }
    return static_cast<float>(h00 + (h11 - h01) * u + (h01 - h00) * v);
}

TileRect Ground::objectTiles(const std::array<float, 4>& b) const {
    // Bounds from a broken file (not finite or far off the map) are kept where they convert to
    // whole tiles.
    const auto inTiles = [](float world) {
        const float v = world / kTile;
        return std::isfinite(v) ? std::clamp(v, -kMostTiles, kMostTiles) : 0.0f;
    };
    const auto low = [&](float world) {
        const float v = inTiles(world);
        const float f = std::floor(v);
        return static_cast<std::int32_t>(v - f <= kTileReach ? f : f + 1);
    };
    const auto high = [&](float world) {
        const float v = inTiles(world);
        const float c = std::ceil(v);
        return static_cast<std::int32_t>(c - v <= kTileReach ? c : c - 1);
    };
    return {low(b[0]), low(b[1]), high(b[2]), high(b[3])};
}

const std::array<float, 4>& Ground::boundsOf(const ObjectRef& o) const {
    switch (o.kind) {
    case kFlora: return hood_.objects.flora[o.index].bounds;
    case kRoad: return hood_.objects.roads[o.index].bounds;
    case kBridge: return hood_.objects.bridges[o.index].road.bounds;
    default: return hood_.objects.decorations[o.index].bounds;
    }
}

std::uint32_t Ground::typeOf(const ObjectRef& o) const {
    return o.kind == kFlora ? hood_.objects.flora[o.index].type : o.kind == kDecoration ? hood_.objects.decorations[o.index].type : 0;
}

std::vector<ObjectRef> Ground::objectsIn(const TileRect& rect, std::uint8_t kinds) const {
    // The game keeps the objects in blocks of 4 by 4 tiles, each object in every block its tiles
    // reach, and a query walks the blocks the rect reaches.
    const std::int32_t blocksX = (width_ + 3) / 4, blocksY = (height_ + 3) / 4;
    const auto block = [](std::int32_t tile, std::int32_t count) { return std::clamp(tile >> 2, 0, std::max(count - 1, 0)); };
    struct Entry {
        ObjectRef ref;
        TileRect tiles;
    };
    std::vector<Entry> wanted;
    const auto collect = [&](Kind kind, std::size_t count) {
        if ((kinds & kind) == 0) {
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (removed_.contains({kind, i})) {
                continue;
            }
            const ObjectRef ref{kind, i};
            const TileRect tiles = objectTiles(boundsOf(ref));
            if (overlaps(tiles, rect)) {
                wanted.push_back({ref, tiles});
            }
        }
    };
    // Record order: plants, roads, bridges, decorations.
    collect(kFlora, hood_.objects.flora.size());
    collect(kRoad, hood_.objects.roads.size());
    collect(kBridge, hood_.objects.bridges.size());
    collect(kDecoration, hood_.objects.decorations.size());
    std::vector<ObjectRef> out;
    std::set<std::pair<Kind, std::size_t>> seen;
    for (std::int32_t by = block(rect.y0, blocksY); by <= block(rect.y1, blocksY); ++by) {
        for (std::int32_t bx = block(rect.x0, blocksX); bx <= block(rect.x1, blocksX); ++bx) {
            for (const Entry& e : wanted) {
                const bool inBlock = block(e.tiles.x0, blocksX) <= bx && bx <= block(e.tiles.x1, blocksX) && block(e.tiles.y0, blocksY) <= by &&
                                     by <= block(e.tiles.y1, blocksY);
                if (inBlock && seen.insert({e.ref.kind, e.ref.index}).second) {
                    out.push_back(e.ref);
                }
            }
        }
    }
    return out;
}

TileRect Ground::lotRect(std::int32_t lot) const {
    const auto& d = hood_.lots.at(lot);
    return lotRectAt(d, {static_cast<std::int32_t>(d.x), static_cast<std::int32_t>(d.y), d.facing});
}

std::int32_t Ground::lotAt(const TileRect& rect) const {
    for (const auto& [id, d] : hood_.lots) {
        if (id != 0 && (d.own.flags & kTenantLot) == 0 && overlaps(lotRect(id), rect)) {
            return id;
        }
    }
    return 0;
}

std::vector<std::int32_t> Ground::lotsIn(const TileRect& rect) const {
    std::vector<std::int32_t> out;
    for (const auto& [id, d] : hood_.lots) {
        if (id != 0 && (d.own.flags & kTenantLot) == 0 && overlaps(lotRect(id), rect)) {
            out.push_back(id);
        }
    }
    return out;
}

bool Ground::connected(std::size_t road, int side) const { return (hood_.objects.roads[road].sides >> side & 1) != 0; }

bool Ground::turning(std::size_t road) const {
    return (connected(road, 0) || connected(road, 2)) && (connected(road, 1) || connected(road, 3));
}

std::optional<std::size_t> Ground::roadOn(std::int32_t x, std::int32_t y) const {
    const auto found = objectsIn({x, y, x + 1, y + 1}, kRoad);
    if (found.empty()) {
        return std::nullopt;
    }
    return found.front().index;
}

TileRect Ground::grown(TileRect r, std::int32_t n) const {
    r.x0 = std::max(r.x0 - n, 0);
    r.y0 = std::max(r.y0 - n, 0);
    r.x1 = std::min(r.x1 + n, width_);
    r.y1 = std::min(r.y1 + n, height_);
    return r;
}

void Ground::refitChanged() {
    std::set<std::pair<Kind, std::size_t>> done;
    for (const Vertex& v : changed_) {
        for (const ObjectRef& o : objectsIn({v.x - 1, v.y - 1, v.x + 1, v.y + 1}, kFlora | kRoad | kDecoration)) {
            if (!done.insert({o.kind, o.index}).second) {
                continue;
            }
            if (o.kind == kRoad) {
                auto& road = hood_.objects.roads[o.index];
                for (auto& c : road.corners) {
                    c[2] = groundAt(c[0], c[1]) + kRoadLift;
                }
                road.center[2] = groundAt(road.center[0], road.center[1]) + kRoadLift;
            } else {
                auto& placed = o.kind == kFlora ? hood_.objects.flora[o.index] : hood_.objects.decorations[o.index];
                placed.position[2] = groundAt(placed.position[0], placed.position[1]);
            }
        }
    }
    changed_.clear();
}

void Ground::dropRemoved() {
    const auto drop = [&](Kind kind, std::vector<nhood::PlacedRecord>& list) {
        std::vector<nhood::PlacedRecord> kept;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (!removed_.contains({kind, i})) {
                kept.push_back(list[i]);
            }
        }
        list = std::move(kept);
    };
    drop(kFlora, hood_.objects.flora);
    drop(kDecoration, hood_.objects.decorations);
    removed_.clear();
}

} // namespace movedetail

TileRect lotRectAt(const nhood::LotDescriptionRecord& lot, const LotSpot& spot) {
    auto w = static_cast<std::int32_t>(std::min(lot.own.width, kMostLotSide));
    auto d = static_cast<std::int32_t>(std::min(lot.own.depth, kMostLotSide));
    if (turnOf(spot.facing, lot.own.ownFacing) % 2 != 0) {
        std::swap(w, d);
    }
    return {spot.x, spot.y, spot.x + w, spot.y + d};
}

std::optional<MoveHood> readMoveHood(const dbpf::PackageImage& hood, std::string& why) {
    MoveHood out;
    bool terrain = false, objects = false;
    for (const auto& resource : hood.resources) {
        if (resource.key.type == nhood::kTerrainType) {
            auto read = nhood::readTerrainRecord(bodyOf(resource));
            if (!read) {
                why = "the neighborhood's terrain is of a version NeoTS2 can't write";
                return std::nullopt;
            }
            out.terrain = std::move(*read);
            terrain = true;
        } else if (resource.key.type == nhood::kObjectsType) {
            auto read = nhood::readObjectsRecord(bodyOf(resource));
            if (!read) {
                why = "what stands on the neighborhood's terrain is of a version NeoTS2 can't write";
                return std::nullopt;
            }
            out.objects = std::move(*read);
            objects = true;
        } else if (resource.key.type == nhood::kLotDescriptionType) {
            const auto body = bodyOf(resource);
            auto read = nhood::readLotDescriptionRecord(body);
            if (!read) {
                read = nhood::readOlderLotDescriptionRecord(body);
            }
            if (!read) {
                why = "a lot's description is of a version NeoTS2 can't write";
                return std::nullopt;
            }
            out.lots[read->id] = std::move(*read);
        }
    }
    if (!terrain || !objects) {
        why = "the neighborhood's package has no terrain or objects record";
        return std::nullopt;
    }
    const std::size_t corners = static_cast<std::size_t>(out.terrain.heightColumns) * out.terrain.heightRows;
    if (out.terrain.heightColumns != out.terrain.width + 1 || out.terrain.heightRows != out.terrain.height + 1 || out.terrain.heights.size() != corners) {
        why = "the neighborhood's terrain grid doesn't match its size";
        return std::nullopt;
    }
    return out;
}

void writeMoveHood(const MoveHood& hood, dbpf::PackageImage& package) {
    for (auto& resource : package.resources) {
        if (resource.key.type == nhood::kTerrainType) {
            // The game writes the byte per corner zero (see nhood::Terrain).
            nhood::TerrainRecord terrain = hood.terrain;
            terrain.extraColumns = terrain.heightColumns;
            terrain.extraRows = terrain.heightRows;
            terrain.extra.assign(terrain.heights.size(), 0);
            resource = dbpf::storeResource(resource.key, nhood::writeTerrainRecord(terrain));
        } else if (resource.key.type == nhood::kObjectsType) {
            resource = dbpf::storeResource(resource.key, nhood::writeObjectsRecord(hood.objects));
        } else if (resource.key.type == nhood::kLotDescriptionType) {
            const auto id = static_cast<std::int32_t>(resource.key.instance);
            if (hood.changedLots.contains(id)) {
                resource = dbpf::storeResource(resource.key, nhood::writeLotDescriptionRecord(hood.lots.at(id)));
            }
        }
    }
}

bool movedetail::spotFits(const Ground& ground, std::int32_t lot, const TileRect& r, bool beach, const CatalogRules& catalog, float maxSlope,
                          std::array<bool, 4>& roadSides) {
    roadSides = {};
    // Both corners on the map.
    const auto onMap = [&](std::int32_t x, std::int32_t y) { return x >= 0 && y >= 0 && x <= ground.width() - 1 && y <= ground.height() - 1; };
    if (!onMap(r.x0, r.y0) || !onMap(r.x1, r.y1)) {
        return false;
    }
    // Other lots may share only its road tiles.
    if (ground.lotAt(r) != 0) {
        const std::int32_t inside = ground.lotAt({r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1});
        if (inside != 0 && inside != lot) {
            return false;
        }
        for (std::int32_t y = r.y0; y < r.y1; ++y) {
            for (std::int32_t x = r.x0; x < r.x1; ++x) {
                const TileRect tile{x, y, x + 1, y + 1};
                const std::int32_t other = ground.lotAt(tile);
                if (other != 0 && other != lot && !ground.anyObjectIn(tile, movedetail::kRoad)) {
                    return false;
                }
            }
        }
    }
    // Plants and decorations that may not stand on a lot.
    for (const ObjectRef& o : ground.objectsIn(r, movedetail::kFlora | movedetail::kRoad | movedetail::kBridge | movedetail::kDecoration)) {
        const bool placed = o.kind == movedetail::kFlora || o.kind == movedetail::kDecoration;
        if (placed && boundsTouch(ground.boundsOf(o), r) && catalog.allowedOnLot && !catalog.allowedOnLot(ground.typeOf(o))) {
            return false;
        }
    }
    // No corner under the sea.
    for (std::int32_t y = r.y0; !beach && y <= r.y1; ++y) {
        for (std::int32_t x = r.x0; x <= r.x1; ++x) {
            if (ground.heightAt(x, y) < ground.seaLevel()) {
                return false;
            }
        }
    }
    const auto roads = ground.objectsIn(r, movedetail::kRoad);
    if (roads.empty()) {
        return false;
    }
    // Too steep: the drop between the lowest and highest corner over their distance.
    {
        float low = std::numeric_limits<float>::max(), high = -std::numeric_limits<float>::max();
        Vertex lowAt, highAt;
        for (std::int32_t y = r.y0; y <= r.y1; ++y) {
            for (std::int32_t x = r.x0; x <= r.x1; ++x) {
                const float h = ground.heightAt(x, y);
                if (h < low) {
                    low = h;
                    lowAt = {x, y};
                }
                if (high < h) {
                    high = h;
                    highAt = {x, y};
                }
            }
        }
        const std::int32_t dx = highAt.x - lowAt.x, dy = highAt.y - lowAt.y;
        if ((dx != 0 || dy != 0) && (high - low) / (std::sqrt(static_cast<double>(dx * dx + dy * dy)) * kTile) > maxSlope) {
            return false;
        }
    }
    // Which tiles of each edge row hold road: 0 -x and 1 +y counted from the low end, 2 +x and 3 -y
    // from the high end, as the game walks the edge.
    const std::int32_t w = r.x1 - r.x0, d = r.y1 - r.y0;
    std::array<std::vector<bool>, 4> rows{std::vector<bool>(static_cast<std::size_t>(d)), std::vector<bool>(static_cast<std::size_t>(w)),
                                          std::vector<bool>(static_cast<std::size_t>(d)), std::vector<bool>(static_cast<std::size_t>(w))};
    const TileRect inner{r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1};
    for (const ObjectRef& o : roads) {
        const TileRect t = ground.roadTiles(o.index);
        const TileRect s{std::max(t.x0, r.x0), std::max(t.y0, r.y0), std::min(t.x1, r.x1), std::min(t.y1, r.y1)};
        if (s.x1 <= s.x0 || s.y1 <= s.y0) {
            continue;
        }
        // Road inside the lot past its edge rows, or a dead end on the edge, rules the spot out.
        if (overlaps(s, inner)) {
            return false;
        }
        int links = 0;
        for (int side = 0; side < 4; ++side) {
            links += ground.connected(o.index, side) ? 1 : 0;
        }
        if (links < 2) {
            return false;
        }
        const auto mark = [](std::vector<bool>& row, std::int32_t from, std::int32_t to) {
            for (std::int32_t i = from; i <= to; ++i) {
                if (i >= 0 && static_cast<std::size_t>(i) < row.size()) {
                    row[static_cast<std::size_t>(i)] = true;
                }
            }
        };
        if (s.x0 == r.x0) {
            mark(rows[0], s.y0 - r.y0, s.y1 - r.y0 - 1);
        }
        if (s.y1 == r.y1) {
            mark(rows[1], s.x0 - r.x0, s.x1 - r.x0 - 1);
        }
        if (s.x1 == r.x1) {
            mark(rows[2], r.y1 - s.y1, r.y1 - s.y0 - 1);
        }
        if (s.y0 == r.y0) {
            mark(rows[3], r.x1 - s.x1, r.x1 - s.x0 - 1);
        }
    }
    // A side is a road side when its whole row is road. A row only partly road may have it on its
    // end tiles alone, and then only where the side across that corner is a road side.
    std::array<std::size_t, 4> marked{};
    bool any = false;
    for (std::size_t side = 0; side < 4; ++side) {
        marked[side] = static_cast<std::size_t>(std::count(rows[side].begin(), rows[side].end(), true));
        if (marked[side] == rows[side].size()) {
            roadSides[side] = true;
            any = true;
        } else {
            for (std::size_t i = 1; i + 1 < rows[side].size(); ++i) {
                if (rows[side][i]) {
                    return false;
                }
            }
        }
    }
    if (!any) {
        return false;
    }
    for (std::size_t side = 0; side < 4; ++side) {
        if (marked[side] == 0 || marked[side] == rows[side].size()) {
            continue;
        }
        if (rows[side].front() && !roadSides[(side + 3) % 4]) {
            return false;
        }
        if (rows[side].back() && !roadSides[(side + 1) % 4]) {
            return false;
        }
    }
    return true;
}

namespace {

// The heights the lot asks of the ground at a spot: its elevation plus its own height grid, turned,
// and the road corners across from changed edge corners. Empty when two wishes for a corner
// disagree, or a changed corner other than on the lot's front row touches another lot.
std::optional<std::map<Vertex, float>> fitHeights(const Ground& ground, std::int32_t lot, const LotSpot& spot, float elevation) {
    const auto& d = ground.hood().lots.at(lot);
    const auto w = static_cast<std::int32_t>(d.own.width), depth = static_cast<std::int32_t>(d.own.depth);
    if (d.own.values.size() != (std::size_t{d.own.width} + 1) * (std::size_t{d.own.depth} + 1)) {
        return std::nullopt;
    }
    std::map<Vertex, float> wanted;
    const auto want = [&](const Vertex& v, float h) {
        const auto [at, added] = wanted.emplace(v, h);
        return added || at->second == h;
    };
    // The lot's own front row (and the one inside it), whose corners may differ from the ground.
    const TileRect front = movedetail::edgeRow(d.own.ownFacing, {0, 0, w, depth});
    const int turn = turnOf(spot.facing, d.own.ownFacing);
    std::size_t index = 0;
    for (std::int32_t j = 0; j <= depth; ++j) {
        for (std::int32_t i = 0; i <= w; ++i, ++index) {
            const float h = static_cast<float>(static_cast<double>(elevation) + static_cast<double>(asFloat(d.own.values[index])));
            const Vertex offset = turned(turn, i, j, w, depth);
            const Vertex v{spot.x + offset.x, spot.y + offset.y};
            if (!want(v, h)) {
                return std::nullopt;
            }
            const bool onFront = front.x0 <= i && i <= front.x1 && front.y0 <= j && j <= front.y1;
            if (onFront || std::fabs(ground.heightAt(v.x, v.y) - h) <= kSameHeight) {
                continue;
            }
            const TileRect around{v.x - 1, v.y - 1, v.x + 1, v.y + 1};
            const std::int32_t other = ground.lotAt(around);
            if (other != 0 && other != lot) {
                return std::nullopt;
            }
            for (const ObjectRef& o : ground.objectsIn(around, movedetail::kRoad)) {
                for (const Vertex& p : movedetail::roadPartners(ground, o.index, v)) {
                    if (!want(p, h)) {
                        return std::nullopt;
                    }
                }
            }
        }
    }
    return wanted;
}

// The elevation a lot was built at, which stays with it when it moves: the first of its last bytes.
std::optional<float> builtElevation(const nhood::LotDescriptionRecord& d) {
    float elevation = 0;
    static_assert(sizeof d.own.rest >= sizeof elevation);
    std::memcpy(&elevation, d.own.rest.data(), sizeof elevation);
    return elevation;
}

// The full test, keeping the road side elevations for the drop.
SpotCheck check(Ground& ground, std::int32_t lot, const LotSpot& spot, const CatalogRules& catalog, float maxSlope, std::array<float, 4>& elevations) {
    SpotCheck out;
    const auto found = ground.hood().lots.find(lot);
    if (found == ground.hood().lots.end()) {
        return out;
    }
    const auto& d = found->second;
    const bool beach = (d.own.flags & kBeachLotFlag) != 0;
    const TileRect r = lotRectAt(d, spot);
    if (!movedetail::spotFits(ground, lot, r, beach, catalog, maxSlope, out.roadSides)) {
        return out;
    }
    if (!movedetail::roadElevations(ground, r, out.roadSides, elevations, false)) {
        return out;
    }
    if (beach && !movedetail::beachFits(ground, r, out.roadSides, elevations, builtElevation(d))) {
        return out;
    }
    // The lot's own road sides, turned to the spot, must be the spot's.
    const int turn = turnOf(spot.facing, d.own.ownFacing);
    for (int side = 0; side < 4; ++side) {
        if (((d.own.roadSides >> side & 1) != 0) != out.roadSides[static_cast<std::size_t>((turn + side) % 4)]) {
            return out;
        }
    }
    out.ok = fitHeights(ground, lot, spot, elevations[spot.facing % 4]).has_value();
    return out;
}

// The game's flattening of a lot's old spot, run before it moves: each corner of its rect that no
// other lot and no road is near goes to its old elevation.
void flattenOldSpot(Ground& ground, std::int32_t lot) {
    const auto& d = ground.hood().lots.at(lot);
    if ((d.own.flags & kBeachLotFlag) != 0) {
        return;
    }
    const TileRect r = ground.lotRect(lot);
    if (r.x0 < 0 || r.y0 < 0 || r.x1 > ground.width() || r.y1 > ground.height()) {
        return;
    }
    const float h = asFloat(d.elevation);
    for (std::int32_t y = r.y0; y <= r.y1; ++y) {
        for (std::int32_t x = r.x0; x <= r.x1; ++x) {
            const TileRect around{x - 1, y - 1, x + 1, y + 1};
            const auto lots = ground.lotsIn(around);
            if (std::any_of(lots.begin(), lots.end(), [&](std::int32_t other) { return other != lot; }) ||
                ground.anyObjectIn(around, movedetail::kRoad)) {
                continue;
            }
            ground.setHeight(x, y, h);
        }
    }
}

} // namespace

Vertex movedetail::lotCornerAt(const nhood::LotDescriptionRecord& d, std::int32_t i, std::int32_t j) {
    const Vertex offset = turned(turnOf(d.facing, d.own.ownFacing), i, j, static_cast<std::int32_t>(d.own.width), static_cast<std::int32_t>(d.own.depth));
    return {static_cast<std::int32_t>(d.x) + offset.x, static_cast<std::int32_t>(d.y) + offset.y};
}

void movedetail::clearPlants(Ground& ground, const TileRect& r, const CatalogRules& catalog) {
    for (const ObjectRef& o : ground.objectsIn(r, movedetail::kFlora | movedetail::kDecoration)) {
        if (boundsTouch(ground.boundsOf(o), r) && catalog.removedByLot && catalog.removedByLot(ground.typeOf(o))) {
            ground.removeObject(o);
        }
    }
}

namespace {

void placeAt(nhood::LotDescriptionRecord& d, const LotSpot& spot, float elevation) {
    d.x = static_cast<std::uint32_t>(spot.x);
    d.y = static_cast<std::uint32_t>(spot.y);
    d.facing = spot.facing;
    d.elevation = asBits(elevation);
    d.own.flags |= kMovedFlags;
}

} // namespace

SpotCheck checkLotSpot(const MoveHood& hood, std::int32_t lot, const LotSpot& spot, const CatalogRules& catalog, float maxSlope) {
    // The check changes nothing, but works on the ground the drop uses.
    MoveHood copy = hood;
    Ground ground(copy);
    std::array<float, 4> elevations{};
    return check(ground, lot, spot, catalog, maxSlope, elevations);
}

void placeLot(MoveHood& hood, std::int32_t lot, const LotSpot& spot, const CatalogRules& catalog) {
    Ground ground(hood);
    const auto found = hood.lots.find(lot);
    if (found == hood.lots.end()) {
        return;
    }
    const TileRect r = lotRectAt(found->second, spot);
    // The road sides as the last check found them, before anything changes.
    std::array<float, 4> elevations{};
    const SpotCheck at = check(ground, lot, spot, catalog, std::numeric_limits<float>::max(), elevations);
    flattenOldSpot(ground, lot);
    movedetail::clearPlants(ground, r, catalog);
    movedetail::roadElevations(ground, r, at.roadSides, elevations, true);
    movedetail::gradeRoadsAround(ground, r);
    const float elevation = elevations[spot.facing % 4];
    auto& d = hood.lots.at(lot);
    placeAt(d, spot, elevation);
    d.own.flags &= ~kClearedFlags;
    hood.changedLots.insert(lot);
    if (const auto heights = fitHeights(ground, lot, spot, elevation)) {
        for (const auto& [v, h] : *heights) {
            ground.setHeight(v.x, v.y, h);
        }
    }
    if ((d.own.flags & kBeachLotFlag) != 0) {
        movedetail::shapeBeachUnder(ground, r, spot.facing);
    }
    if (d.own.type == kApartmentBuilding) {
        for (const auto& tenant : d.entries) {
            const auto t = hood.lots.find(static_cast<std::int32_t>(tenant[0]));
            if (t != hood.lots.end()) {
                placeAt(t->second, spot, elevation);
                hood.changedLots.insert(t->first);
            }
        }
    }
    ground.refitChanged();
    ground.dropRemoved();
}

bool putCornerHeights(dbpf::PackageImage& package, const content::Lot& lot) {
    constexpr std::uint32_t kLotTiles = 10;  // lot tiles along a neighborhood tile
    const auto grid = lot.grids.find(content::kFloorHeightGridInstance);
    if (grid == lot.grids.end() || grid->second.elementSize != 4) {
        return false;
    }
    const std::int32_t level = content::groundGridLevel(lot);
    bool changed = false;
    for (auto& r : package.resources) {
        if (r.key.type != nhood::kLotInfoType) {
            continue;
        }
        auto info = nhood::readLotInfo(bodyOf(r));
        if (!info || info->width > kMostLotSide || info->depth > kMostLotSide || grid->second.width != info->width * kLotTiles + 1 ||
            grid->second.height != info->depth * kLotTiles + 1) {
            continue;
        }
        std::vector<std::uint32_t> heights;
        heights.reserve((std::size_t{info->width} + 1) * (std::size_t{info->depth} + 1));
        for (std::uint32_t y = 0; y <= info->depth; ++y) {
            for (std::uint32_t x = 0; x <= info->width; ++x) {
                heights.push_back(std::bit_cast<std::uint32_t>(
                    grid->second.f32(level, static_cast<std::int32_t>(x * kLotTiles), static_cast<std::int32_t>(y * kLotTiles), 0)));
            }
        }
        if (heights != info->values) {
            info->values = std::move(heights);
            r = dbpf::storeResource(r.key, nhood::writeLotInfo(*info));
            changed = true;
        }
    }
    return changed;
}

} // namespace ts2::sim
