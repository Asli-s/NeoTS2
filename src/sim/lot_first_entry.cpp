#include "sim/lot_first_entry.hpp"

#include "content/lot.hpp"
#include "formats/lot_grid.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/objm.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/stringmap.hpp"
#include "formats/terrain.hpp"
#include "formats/walllayer.hpp"
#include "formats/weather.hpp"
#include "formats/wallgraph.hpp"
#include "formats/world_db.hpp"
#include "formats/xobj.hpp"
#include "sim/beach_shape.hpp"
#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <stdexcept>
#include <string_view>

namespace ts2::sim {

namespace {

using movedetail::Ground;

// The group a lot's own resources are filed under.
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
// Lot types with templates of their own. Types 6 and 7 take the plain template even on a beach.
constexpr std::uint8_t kCommunityType = 1, kDormType = 2, kFraternityType = 3, kCommunityType2 = 10, kPlainType6 = 6, kPlainType7 = 7;
// A lot side is this many lot tiles per neighborhood tile.
constexpr std::int32_t kTilesPerHoodTile = 10;
constexpr float kHoodTileSize = 10.0f;
// The water level under the ground of every corner.
constexpr float kWaterDepth = 0.5f;
constexpr int kSmoothingPasses = 8;
constexpr std::int32_t kSmoothingReach = 2;
constexpr std::size_t kQuarters = 4;
constexpr std::size_t kDirectionField = 1;
constexpr std::int32_t kStripDepth = 10;
// A beach lot's ground goes down to the sea floor over the last rows before its sea side: the first
// rows from the sea lie this far under the sea, the next climb this much in steps up to its level, and
// the rest of the beach lies at it.

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

void replace(dbpf::StoredResource& resource, std::span<const std::uint8_t> body) { resource = dbpf::storeResource(resource.key, body); }

// A grid's cells as byte runs, in the game's order: a 3D grid by level, then x, then y, a 2D grid by
// y, then x (x over the first size in both). The list grids' cells differ in length.
struct Cells {
    lotgrid::Grid grid;
    std::vector<std::vector<std::uint8_t>> cells;

    std::size_t index(std::uint32_t level, std::uint32_t x, std::uint32_t y) const {
        return grid.threeD ? (static_cast<std::size_t>(level) * grid.width + x) * grid.height + y : static_cast<std::size_t>(y) * grid.width + x;
    }
};

std::optional<Cells> splitCells(const lotgrid::Grid& grid, std::uint32_t instance) {
    Cells out{grid, {}};
    const std::size_t count = static_cast<std::size_t>(grid.width) * grid.height * grid.levels;
    out.cells.reserve(count);
    const auto& bytes = grid.cells;
    std::size_t at = 0;
    const bool lists3D = grid.threeD && instance == content::kListGridInstance;
    const bool lists2D = !grid.threeD && instance == content::kByteListGridInstance;
    if (lists3D || lists2D) {
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t countSize = lists3D ? 4 : 1;
            if (bytes.size() - at < countSize) {
                return std::nullopt;
            }
            std::size_t n = bytes[at];
            if (lists3D) {
                n = bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | static_cast<std::size_t>(bytes[at + 3]) << 24;
            }
            const std::size_t size = countSize + n * (lists3D ? 4 : 1);
            if (n > bytes.size() || bytes.size() - at < size) {
                return std::nullopt;
            }
            out.cells.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + size));
            at += size;
        }
        return at == bytes.size() ? std::optional(out) : std::nullopt;
    }
    if (count == 0) {
        return bytes.empty() ? std::optional(out) : std::nullopt;
    }
    if (bytes.size() % count != 0) {
        return std::nullopt;
    }
    const std::size_t size = bytes.size() / count;
    for (std::size_t i = 0; i < count; ++i) {
        out.cells.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(i * size), bytes.begin() + static_cast<std::ptrdiff_t>((i + 1) * size));
    }
    return out;
}

lotgrid::Grid joined(const Cells& c) {
    lotgrid::Grid g = c.grid;
    g.cells.clear();
    for (const auto& cell : c.cells) {
        g.cells.insert(g.cells.end(), cell.begin(), cell.end());
    }
    return g;
}

// A cell (x, y) of a grid `w` by `h` moved by a quarter turn count: 1 takes it to (y, w - 1 - x).
std::pair<std::uint32_t, std::uint32_t> turned(int facing, std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    switch (facing & 3) {
    case 1: return {y, w - 1 - x};
    case 2: return {w - 1 - x, h - 1 - y};
    case 3: return {h - 1 - y, x};
    default: return {x, y};
    }
}

Cells turnedCells(const Cells& from, int facing) {
    Cells to = from;
    if (facing % 2 != 0) {
        std::swap(to.grid.width, to.grid.height);
    }
    for (std::uint32_t level = 0; level < from.grid.levels; ++level) {
        for (std::uint32_t x = 0; x < from.grid.width; ++x) {
            for (std::uint32_t y = 0; y < from.grid.height; ++y) {
                const auto [tx, ty] = turned(facing, x, y, from.grid.width, from.grid.height);
                to.cells[to.index(level, tx, ty)] = from.cells[from.index(level, x, y)];
            }
        }
    }
    return to;
}

// A beach template's paint map turned to the lot's own facing. The game leaves out the map's last row
// and column as it turns, so the turned map's last ones hold no paint.
Cells turnedPaintMap(const Cells& from, int facing) {
    if (facing % 4 == 0 || from.grid.width < 2 || from.grid.height < 2) {
        return from;
    }
    Cells to = from;
    if (facing % 2 != 0) {
        std::swap(to.grid.width, to.grid.height);
    }
    for (auto& cell : to.cells) {
        cell.assign(1, 0);
    }
    for (std::uint32_t x = 0; x + 1 < from.grid.width; ++x) {
        for (std::uint32_t y = 0; y + 1 < from.grid.height; ++y) {
            const auto [tx, ty] = turned(facing, x, y, from.grid.width - 1, from.grid.height - 1);
            to.cells[to.index(0, tx, ty)] = from.cells[from.index(0, x, y)];
        }
    }
    return to;
}

float floatAt(const Cells& c, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    float v = 0;
    const auto& cell = c.cells[c.index(level, x, y)];
    if (cell.size() == sizeof v) {
        std::memcpy(&v, cell.data(), sizeof v);
    }
    return v;
}

void setFloat(Cells& c, std::uint32_t level, std::uint32_t x, std::uint32_t y, float v) {
    auto& cell = c.cells[c.index(level, x, y)];
    cell.resize(sizeof v);
    std::memcpy(cell.data(), &v, sizeof v);
}

// The neighborhood terrain's height at a point in world units, as the game reads it: the tile's
// two triangles split along its diagonal, worked out from the offsets in the tile.
double hoodHeight(const nhood::TerrainRecord& t, float x, float y) {
    const std::int32_t columns = static_cast<std::int32_t>(t.heightColumns), rows = static_cast<std::int32_t>(t.heightRows);
    const auto corner = [&](std::int32_t i, std::int32_t j) -> double {
        if (i < 0 || j < 0 || i >= columns || j >= rows) {
            return 0;
        }
        return t.heights[static_cast<std::size_t>(j) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(i)];
    };
    const double inverse = 0.1f;
    // The tile: the scaled point less a half, rounded, and one up when the point lies on its edge.
    const auto tileOf = [&](float v, std::int32_t tiles) {
        const double scaled = v * inverse;
        const std::int32_t whole = std::bit_cast<std::int32_t>(static_cast<float>(scaled - 0.5 + 12582912.0)) - 0x4B400000;
        std::int32_t tile = scaled == static_cast<double>(whole + 1) ? whole + 1 : whole;
        return static_cast<std::uint32_t>(tile) >= static_cast<std::uint32_t>(tiles) ? tiles - 1 : tile;
    };
    if (x < 0 || y < 0 || x > static_cast<float>(t.width) * kHoodTileSize || y > static_cast<float>(t.height) * kHoodTileSize) {
        return 0;
    }
    const std::int32_t i = tileOf(x, static_cast<std::int32_t>(t.width)), j = tileOf(y, static_cast<std::int32_t>(t.height));
    const double dx = static_cast<float>(x - static_cast<double>(i) * kHoodTileSize);
    const double dy = static_cast<float>(y - static_cast<double>(j) * kHoodTileSize);
    const double h00 = corner(i, j), h11 = corner(i + 1, j + 1);
    if (dx > dy) {
        const double h10 = corner(i + 1, j);
        return ((h11 - h10) * dy + (h10 - h00) * dx) * inverse + h00;
    }
    const double h01 = corner(i, j + 1);
    return ((h11 - h01) * dx + (h01 - h00) * dy) * inverse + h00;
}

bool startsWithIgnoringCase(const std::string& s, std::string_view prefix) {
    return s.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), s.begin(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
           });
}

// A road strip piece: a floor pattern (0 none) and its turn.
struct Piece {
    int pattern = 0;
    int turn = 0;
};
using Row = std::array<Piece, kStripDepth>;

// A plain road's row across the strip, from the lot's edge in.
constexpr Row kPlainRow{{{5, 0}, {0, 0}, {2, 3}, {1, 0}, {3, 3}, {3, 1}, {1, 0}, {2, 1}, {0, 0}, {5, 0}}};

// A crossing's rows, by the row's place along the neighborhood tile (0 to 9) and the road piece's
// connections, a flag per side counted from the strip's side. The near sidewalk and lanes (pieces 0
// to 2), the middle (3 to 6) and the far lanes and sidewalk (7 to 9) follow the connections across
// the strip, [3] and [1], and along it, [0] for the first half of the tile and [2] for the second.
void nearPart(Row& row, int along, const std::array<bool, 4>& f) {
    const bool ahead = along < 5 ? f[0] : f[2];
    switch (along) {
    case 0:
    case 9:
        row[0] = {5, 0};
        row[1] = {5, 0};
        row[2] = ahead ? Piece{6, 3} : Piece{5, 0};
        return;
    case 1:
    case 8:
        row[0] = {5, 0};
        row[1] = {0, 0};
        row[2] = ahead ? Piece{2, 3} : Piece{0, 0};
        return;
    case 2:
        row[0] = f[3] ? Piece{6, 2} : Piece{5, 0};
        row[1] = f[3] ? Piece{2, 2} : Piece{0, 0};
        if (ahead) {
            row[2] = f[3] ? Piece{7, 2} : Piece{2, 3};
        } else {
            row[2] = f[3] ? Piece{2, 2} : Piece{8, 1};
        }
        return;
    case 7:
        row[0] = f[3] ? Piece{6, 0} : Piece{5, 0};
        row[1] = f[3] ? Piece{2, 0} : Piece{0, 0};
        if (ahead) {
            row[2] = f[3] ? Piece{7, 3} : Piece{2, 3};
        } else {
            row[2] = f[3] ? Piece{2, 0} : Piece{8, 2};
        }
        return;
    default:
        if (f[3]) {
            row[0] = {4, 0};
            row[1] = {1, 0};
            row[2] = {1, 0};
        } else {
            row[0] = {5, 0};
            row[1] = {0, 0};
            row[2] = {2, 3};
        }
        return;
    }
}

void middlePart(Row& row, int along, const std::array<bool, 4>& f) {
    const bool ahead = along < 5 ? f[0] : f[2];
    Piece fill{1, 0};
    switch (along) {
    case 0:
    case 9:
        fill = ahead ? Piece{4, 1} : Piece{5, 0};
        break;
    case 1:
    case 8:
        fill = ahead ? Piece{1, 0} : Piece{0, 0};
        break;
    case 2:
    case 7:
        if (!ahead) {
            fill = {2, along == 2 ? 2 : 0};
        }
        break;
    default:
        break;
    }
    for (int i = 3; i <= 6; ++i) {
        row[static_cast<std::size_t>(i)] = fill;
    }
}

void farPart(Row& row, int along, const std::array<bool, 4>& f) {
    const bool ahead = along < 5 ? f[0] : f[2];
    switch (along) {
    case 0:
    case 9:
        row[9] = {5, 0};
        row[8] = {5, 0};
        row[7] = ahead ? Piece{6, 1} : Piece{5, 0};
        return;
    case 1:
    case 8:
        row[9] = {5, 0};
        row[8] = {0, 0};
        row[7] = ahead ? Piece{2, 1} : Piece{0, 0};
        return;
    case 2:
        row[9] = f[1] ? Piece{6, 2} : Piece{5, 0};
        row[8] = f[1] ? Piece{2, 2} : Piece{0, 0};
        if (ahead) {
            row[7] = f[1] ? Piece{7, 1} : Piece{2, 1};
        } else {
            row[7] = f[1] ? Piece{2, 2} : Piece{8, 0};
        }
        return;
    case 7:
        row[9] = f[1] ? Piece{6, 0} : Piece{5, 0};
        row[8] = f[1] ? Piece{2, 0} : Piece{0, 0};
        if (ahead) {
            row[7] = f[1] ? Piece{7, 0} : Piece{2, 1};
        } else {
            row[7] = f[1] ? Piece{2, 0} : Piece{8, 3};
        }
        return;
    default:
        if (f[1]) {
            row[9] = {4, 0};
            row[8] = {1, 0};
            row[7] = {1, 0};
        } else {
            row[9] = {5, 0};
            row[8] = {0, 0};
            row[7] = {2, 1};
        }
        return;
    }
}

// A strip piece's floor name, its turn already counted from the side ("00" to "03").
std::string pieceName(int pattern, int turn, bool european) {
    static constexpr std::array<const char*, 4> kTurns{"00", "01", "02", "03"};
    const std::string t = kTurns[static_cast<std::size_t>(turn & 3)];
    const std::string eu = european ? "european_" : "";
    switch (pattern) {
    case 1: return "road_asphalt";
    case 2: return "road_sidelines_" + t;
    case 3: return "road_whitelines_" + t;
    case 4: return "road_crosswalk_" + eu + ((turn & 1) != 0 ? "01" : "00");
    case 5: return "sidewalk";
    case 6: return "road_crosswalkend_" + eu + t;
    case 7: return "road_corner_" + t;
    case 8: return "road_incorner_" + t;
    default: return {};
    }
}

// The lot's floors, its locked tiles and its floor pattern map, as the road strip lays them.
struct Floors {
    Cells& floors;   // four pattern ids per tile, level 0
    Cells& locked;   // a byte per tile
    std::map<std::uint16_t, stringmap::Entry> patterns;

    bool onLot(std::int32_t x, std::int32_t y) const {
        return x >= 0 && y >= 0 && static_cast<std::uint32_t>(x) < floors.grid.width && static_cast<std::uint32_t>(y) < floors.grid.height;
    }

    std::uint16_t idOf(const std::string& name) {
        for (const auto& [id, entry] : patterns) {
            if (entry.name == name) {
                return id;
            }
        }
        std::uint16_t id = 1;
        while (patterns.contains(id)) {
            ++id;
        }
        patterns.emplace(id, stringmap::Entry{name, 0});
        return id;
    }

    void set(std::int32_t x, std::int32_t y, const std::string& name) {
        auto& cell = floors.cells[floors.index(0, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))];
        // The tile is cleared first, so a name it held loses its uses.
        for (std::size_t q = 0; q < kQuarters && cell.size() == 2 * kQuarters; ++q) {
            const auto old = static_cast<std::uint16_t>(cell[2 * q] | cell[2 * q + 1] << 8);
            if (const auto e = patterns.find(old); old != 0 && e != patterns.end() && e->second.uses > 0 && --e->second.uses == 0) {
                patterns.erase(e);
            }
        }
        const std::uint16_t id = name.empty() ? 0 : idOf(name);
        cell.assign(2 * kQuarters, 0);
        for (std::size_t q = 0; q < kQuarters; ++q) {
            cell[2 * q] = static_cast<std::uint8_t>(id & 0xFF);
            cell[2 * q + 1] = static_cast<std::uint8_t>(id >> 8);
        }
        if (id != 0) {
            patterns[id].uses += kQuarters;
        }
        locked.cells[locked.index(0, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))].assign(1, 1);
    }

    // Whether a tile's floor is part of a road: its name starts with "road_" or "sidewalk".
    bool road(std::int32_t x, std::int32_t y) const {
        const auto& cell = floors.cells[floors.index(0, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))];
        if (cell.size() < 2) {
            return false;
        }
        const auto id = static_cast<std::uint16_t>(cell[0] | cell[1] << 8);
        const auto e = patterns.find(id);
        return id != 0 && e != patterns.end() && (startsWithIgnoringCase(e->second.name, "road_") || startsWithIgnoringCase(e->second.name, "sidewalk"));
    }
};

// Steps along each lot side (0 -x, 1 +y, 2 +x, 3 -y) and from it into the lot, in the game's axes.
constexpr std::array<std::int32_t, 4> kAlongX{0, 1, 0, -1}, kAlongY{1, 0, -1, 0};
constexpr std::array<std::int32_t, 4> kInX{1, 0, -1, 0}, kInY{0, -1, 0, 1};

// Lays the road strip along one road side: a strip 10 tiles deep, each neighborhood road tile beside
// it giving 10 rows. A tile already laid from another side is skipped, and a crossing (a road piece
// connected along and across the side) gets crosswalks.
void layStrip(Floors& floors, int side, int turn, const TileRect& rect, Ground& ground, std::vector<bool>& done, bool european, bool& crossing,
              std::array<bool, 4>& flags) {
    const int hoodSide = (turn + side) & 3;
    const std::int32_t w = static_cast<std::int32_t>(floors.floors.grid.width), h = static_cast<std::int32_t>(floors.floors.grid.height);
    std::int32_t hx = 0, hy = 0, count = 0;
    switch (hoodSide) {
    case 0: hx = rect.x0, hy = rect.y0, count = rect.y1 - rect.y0; break;
    case 1: hx = rect.x0, hy = rect.y1 - 1, count = rect.x1 - rect.x0; break;
    case 2: hx = rect.x1 - 1, hy = rect.y1 - 1, count = rect.y1 - rect.y0; break;
    default: hx = rect.x1 - 1, hy = rect.y0, count = rect.x1 - rect.x0; break;
    }
    std::int32_t px = side >= 2 ? w - 1 : 0, py = side == 1 || side == 2 ? h - 1 : 0;
    const auto s = static_cast<std::size_t>(side), hs = static_cast<std::size_t>(hoodSide);
    for (std::int32_t k = 0; k < count; ++k) {
        const std::int32_t x = hx + kAlongX[hs] * k, y = hy + kAlongY[hs] * k;
        const std::int64_t bit = static_cast<std::int64_t>(y - rect.y0) * (rect.x1 - rect.x0) - rect.x0 + x;
        if (bit < 0 || static_cast<std::size_t>(bit) >= done.size() || done[static_cast<std::size_t>(bit)]) {
            px += kAlongX[s] * kTilesPerHoodTile;
            py += kAlongY[s] * kTilesPerHoodTile;
            continue;
        }
        done[static_cast<std::size_t>(bit)] = true;
        // A tile with no single road piece keeps the last tile's answer, as the game's does.
        const auto pieces = ground.objectsIn({x, y, x + 1, y + 1}, movedetail::kRoad);
        if (pieces.size() == 1) {
            for (int i = 0; i < 4; ++i) {
                flags[static_cast<std::size_t>(i)] = ground.connected(pieces[0].index, (3 - i + hoodSide) & 3);
            }
            crossing = (flags[0] || flags[2]) && (flags[1] || flags[3]);
        }
        for (int along = 0; along < kTilesPerHoodTile; ++along) {
            Row row = kPlainRow;
            if (crossing) {
                farPart(row, along, flags);
                middlePart(row, along, flags);
                nearPart(row, along, flags);
            }
            for (int d = 0; d < kStripDepth; ++d) {
                const std::int32_t tx = px + kInX[s] * d, ty = py + kInY[s] * d;
                if (floors.onLot(tx, ty)) {
                    const Piece& p = row[static_cast<std::size_t>(d)];
                    floors.set(tx, ty, p.pattern == 0 ? std::string() : pieceName(p.pattern, p.turn + 2 + side, european));
                }
            }
            px += kAlongX[s];
            py += kAlongY[s];
        }
    }
}

// The ground heights from the neighborhood terrain under the lot, less the lot's elevation: the edge
// corners exactly, the inner ones rounded to the height step. Then 8 smoothing passes over the inner
// corners that touch no road, each a weighted mean of the corners within 2 (weights e^(-d^2 / 2)),
// worked in place row by row and rounded to the step.
void buildHeights(Cells& heights, const Floors& floors, const nhood::LotDescriptionRecord& desc, const nhood::TerrainRecord& terrain) {
    const std::uint32_t w = heights.grid.width - 1, h = heights.grid.height - 1;  // tiles
    const float elevation = std::bit_cast<float>(desc.elevation);
    const float cornerX = static_cast<float>(desc.x) * kHoodTileSize, cornerY = static_cast<float>(desc.y) * kHoodTileSize;
    for (std::uint32_t y = 0; y <= h; ++y) {
        for (std::uint32_t x = 0; x <= w; ++x) {
            const auto v = static_cast<float>(hoodHeight(terrain, static_cast<float>(x) + cornerX, static_cast<float>(y) + cornerY) - elevation);
            const bool edge = x == 0 || y == 0 || x == w || y == h;
            setFloat(heights, 0, x, y, edge ? v : movedetail::roundCorner(v));
        }
    }
    std::vector<bool> fixed(static_cast<std::size_t>(w + 1) * (h + 1));
    for (std::uint32_t y = 0; y <= h; ++y) {
        for (std::uint32_t x = 0; x <= w; ++x) {
            bool f = x == 0 || y == 0 || x == w || y == h;
            for (std::uint32_t ty = y - 1; !f && ty <= std::min(y, h - 1); ++ty) {
                for (std::uint32_t tx = x - 1; !f && tx <= std::min(x, w - 1); ++tx) {
                    f = floors.road(static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty));
                }
            }
            fixed[static_cast<std::size_t>(y) * (w + 1) + x] = f;
        }
    }
    std::array<float, 9> weights{};
    for (int dy = 0; dy < 3; ++dy) {
        for (int dx = 0; dx < 3; ++dx) {
            weights[static_cast<std::size_t>(dy * 3 + dx)] = static_cast<float>(std::exp(-0.5 * (dx * dx + dy * dy)));
        }
    }
    for (int pass = 0; pass < kSmoothingPasses; ++pass) {
        for (std::uint32_t y = 0; y <= h; ++y) {
            for (std::uint32_t x = 0; x <= w; ++x) {
                if (fixed[static_cast<std::size_t>(y) * (w + 1) + x]) {
                    continue;
                }
                const std::int32_t xi = static_cast<std::int32_t>(x), yi = static_cast<std::int32_t>(y);
                const std::int32_t x0 = std::max(xi - kSmoothingReach, 0), x1 = std::min(xi + kSmoothingReach, static_cast<std::int32_t>(w));
                const std::int32_t y0 = std::max(yi - kSmoothingReach, 0), y1 = std::min(yi + kSmoothingReach, static_cast<std::int32_t>(h));
                float sum = 0, total = 0;
                for (std::int32_t ny = y0; ny <= y1; ++ny) {
                    for (std::int32_t nx = x0; nx <= x1; ++nx) {
                        const float weight = weights[static_cast<std::size_t>(std::abs(nx - xi) + 3 * std::abs(ny - yi))];
                        sum = static_cast<float>(static_cast<double>(floatAt(heights, 0, static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny))) * weight + sum);
                        total += weight;
                    }
                }
                setFloat(heights, 0, x, y, movedetail::roundCorner(sum / total));
            }
        }
    }
}

// An object's direction (object data 0x01, in eighths) turned with the lot by a quarter turn count.
std::int16_t turnedDirection(std::int16_t direction, int facing) {
    return static_cast<std::int16_t>((direction + 2 * (facing & 3)) & 7);
}

// Turns the template's objects with the lot: each one's location (a float pair, the game's y then x)
// and its direction.
void turnObjects(dbpf::PackageImage& package, int facing, std::uint32_t width, std::uint32_t depth, std::string& why) {
    if ((facing & 3) == 0) {
        return;
    }
    std::optional<std::uint32_t> version;
    for (const auto& r : package.resources) {
        if (r.key.type == types::kObjectMap && r.key.instance == 1) {
            version = objm::parse(bodyOf(r)).version;
        }
    }
    if (!version) {
        why = "the template's object map can't be read";
        return;
    }
    const float a = static_cast<float>(width), b = static_cast<float>(depth);
    for (auto& r : package.resources) {
        if (r.key.type != types::kSavedObject && r.key.type != types::kSavedObjectWithMaterial) {
            continue;
        }
        auto body = bodyOf(r);
        const auto places = xobj::placesOf(body, *version);
        if (!places) {
            why = "an object of the template can't be read";
            return;
        }
        float location[2];
        std::memcpy(location, body.data() + places->location, sizeof location);
        const float x = location[1], y = location[0];
        float tx = x, ty = y;
        switch (facing & 3) {
        case 1: tx = y, ty = a - x; break;
        case 2: tx = a - x, ty = b - y; break;
        default: tx = b - y, ty = x; break;
        }
        location[0] = ty;
        location[1] = tx;
        std::memcpy(body.data() + places->location, location, sizeof location);
        const std::size_t at = places->data + 2 * kDirectionField;
        const auto direction = static_cast<std::int16_t>(body[at] | body[at + 1] << 8);
        const auto d = static_cast<std::uint16_t>(turnedDirection(direction, facing));
        body[at] = static_cast<std::uint8_t>(d & 0xFF);
        body[at + 1] = static_cast<std::uint8_t>(d >> 8);
        replace(r, body);
    }
}

// The world record (cWorldDB) of any version, its six numbers (first tile and level, then last tile
// and level, on each axis) turned with the lot, to be written at the version the game writes.
std::optional<worlddb::Record> worldBounds(std::span<const std::uint8_t> data, int facing) {
    auto record = worlddb::readAnyVersion(data);
    if (record && facing % 2 != 0) {
        std::swap(record->values[3], record->values[4]);
    }
    return record;
}

void addResource(dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance, std::span<const std::uint8_t> body,
                 std::uint32_t instanceHigh = 0) {
    package.resources.push_back(dbpf::storeResource({type, kLocalGroup, instance, instanceHigh}, body));
    package.dataOrder.push_back(package.resources.size() - 1);
}

bool holds(const dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance) {
    return std::ranges::any_of(package.resources, [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == instance; });
}

// A grid the older templates lack, which the game's lot holds from its first entry with every cell
// set to `fill`: elementSize bytes per tile of the ground storey.
struct ClearedGrid {
    std::uint32_t instance;
    std::size_t elementSize;
    std::uint8_t fill;
};
// Grid 0x1B is the terrain pieces (-1 for none) and 0x20 the floor turns (nibble 1, no turn, for
// each quarter). What 0x5D01 and 0x5D02 hold is not known yet.
constexpr ClearedGrid kClearedGrids[] = {{0x1B, 8, 0xFF}, {content::kFloorTurnGridInstance, 2, 0x11}, {0x5D01, 8, 0x00}, {0x5D02, 2, 0x11}};
// Older roofs and house records, written again at the game's versions when they hold nothing.
constexpr std::uint32_t kRoofsVersion = 3, kEmptyRoofsCount = 0;
// Record 0xCD8B6498 as every shipped lot holds it. What it holds is not known yet.
constexpr std::uint8_t kUnknownRecordCD8B6498[] = {1, 0, 1, 0, 0, 0};
constexpr std::uint32_t kUnknownRecordCD8B6498Type = 0xCD8B6498;
// The pair table of each floor the lot uses and the floor shown in its place when its pack is
// missing, which is always the plywood foundation.
constexpr std::uint32_t kFloorProxyInstance = 0;
constexpr std::string_view kFloorProxy = "floor_plywoodfoundation";
// The table's number. The game's own saves hold many values here, and its first saves of new
// lots hold 1.
constexpr std::uint32_t kFloorProxyNumber = 1;
// A lot's weather record is filed under instance 1, high word 2. The neighborhood's is under high
// word 1.
constexpr std::uint32_t kWeatherInstance = 1, kWeatherInstanceHigh = 2;
constexpr std::int32_t kSeasonWithOneDay = 1, kSeasonOfFiveDays = 3, kSeasonLength = 5;

// The records the game writes when it first saves a lot built from a template, as its lot holds
// them from the start: every wall graph sized by the lot's corners, the stage walls' empty layers,
// the grids and tables older templates lack, and the roofs and house records at the versions the
// game writes.
// Fails for a template with walls, which the size templates never have.
void addFirstSaveRecords(dbpf::PackageImage& package, std::uint32_t width, std::uint32_t depth, std::string& why) {
    std::optional<wallgraph::WallGraph> empty;
    for (auto& r : package.resources) {
        if (r.key.type == types::kWallGraph) {
            wallgraph::WallGraph graph = wallgraph::parse(bodyOf(r));
            if (!graph.points.empty() || !graph.walls.empty()) {
                why = "the template has walls, which can't be turned yet";
                return;
            }
            graph.width = static_cast<std::int32_t>(width) + 1;
            graph.height = static_cast<std::int32_t>(depth) + 1;
            replace(r, wallgraph::write(graph));
            empty = graph;
        } else if (r.key.type == types::kRoofs) {
            const auto body = bodyOf(r);
            std::uint32_t count = 1;
            if (body.size() == 64 + 3 * sizeof(std::uint32_t)) {
                std::memcpy(&count, body.data() + 64 + 2 * sizeof(std::uint32_t), sizeof count);
            }
            if (count == kEmptyRoofsCount) {
                std::vector<std::uint8_t> written = body;
                std::memcpy(written.data() + 64 + sizeof(std::uint32_t), &kRoofsVersion, sizeof kRoofsVersion);
                replace(r, written);
            }
        } else if (r.key.type == lotrecords::kHouseType) {
            const auto body = bodyOf(r);
            const auto house = lotrecords::writeHouse({});
            // The empty record of any older version, which differs only in its version.
            if (body.size() == house.size() && std::equal(body.begin(), body.begin() + 68, house.begin()) &&
                std::equal(body.begin() + 72, body.end(), house.begin() + 72)) {
                replace(r, house);
            }
        }
    }
    if (!empty) {
        why = "the template has no wall graph";
        return;
    }
    empty->counters = {};
    empty->rooms = {0};
    for (const std::uint32_t instance : content::kWallLayerInstances) {
        if (!holds(package, types::kWallGraph, instance)) {
            addResource(package, types::kWallGraph, instance, wallgraph::write(*empty));
        }
    }
    if (!holds(package, types::kWallLayer, content::kStageWallLayerInstance)) {
        addResource(package, types::kWallLayer, content::kStageWallLayerInstance, walllayer::write({}));
    }
    if (!holds(package, types::kPatternMap, content::kStageWallPatternMapInstance)) {
        addResource(package, types::kPatternMap, content::kStageWallPatternMapInstance, stringmap::write({}));
    }
    for (const ClearedGrid& g : kClearedGrids) {
        if (!holds(package, lotgrid::k3DType, g.instance)) {
            lotgrid::Grid grid{true, width, depth, 1, std::vector<std::uint8_t>(std::size_t{width} * depth * g.elementSize, g.fill)};
            addResource(package, lotgrid::k3DType, g.instance, lotgrid::writeGrid(grid));
        }
    }
    if (!holds(package, lotrecords::kFourWordTableType, 0)) {
        addResource(package, lotrecords::kFourWordTableType, 0, lotrecords::writeWordTable({lotrecords::kFourWordTableType, {}}));
    }
    if (!holds(package, kUnknownRecordCD8B6498Type, 0)) {
        addResource(package, kUnknownRecordCD8B6498Type, 0, kUnknownRecordCD8B6498);
    }
}

// The floor pair table for the floor pattern map, in name order as the game keeps it.
std::vector<std::uint8_t> floorProxies(const std::map<std::uint16_t, stringmap::Entry>& patterns) {
    lotrecords::PairTable table;
    table.texts = true;
    table.value = kFloorProxyNumber;
    for (const auto& [id, entry] : patterns) {
        table.textPairs.emplace_back(entry.name, std::string(kFloorProxy));
    }
    std::ranges::sort(table.textPairs);
    return lotrecords::writePairTable(table);
}

// A new lot's weather record, as the game makes it the first time the lot's weather is asked for:
// season 1, quadrant 0, and its days 1 when the neighborhood's season of quadrant 0 is 1, else
// that season's length from Controller - Climate's tuning, 5 for season 3. Which tuning table the
// game reads is not known yet, so for seasons 0 and 2 none is made.
std::optional<std::vector<std::uint8_t>> newLotWeather(const std::string& lotName, std::int32_t season) {
    std::int32_t days = 0;
    if (season == kSeasonWithOneDay) {
        days = 1;
    } else if (season == kSeasonOfFiveDays) {
        days = kSeasonLength;
    } else {
        return std::nullopt;
    }
    weather::Weather w;
    w.values.fill(0);
    w.values[weather::Weather::kSeason] = 1;
    w.values[weather::Weather::kSeasonDaysStandard] = days;
    w.name = "WeatherInfo for lot " + lotName;
    return weather::write(w);
}

} // namespace

bool neverEntered(const dbpf::PackageImage& lot) {
    return std::none_of(lot.resources.begin(), lot.resources.end(), [](const dbpf::StoredResource& r) { return r.key.type == worlddb::kType; });
}

std::string lotTemplateName(const nhood::LotInfoRecord& own) {
    const bool beach = (own.flags & kBeachLotFlag) != 0;
    std::string kind = beach ? "BeachLotTemplate" : "LotTemplate";
    switch (own.type) {
    case kCommunityType: kind = beach ? "BeachCommunityLotTemplate" : "CommunityLotTemplate"; break;
    case kCommunityType2: kind = "CommunityLotTemplate"; break;
    case kDormType: kind = "DormTemplate"; break;
    case kFraternityType: kind = "FraternityTemplate"; break;
    case kPlainType6:
    case kPlainType7: kind = "LotTemplate"; break;
    default: break;
    }
    std::uint32_t w = own.width * kTilesPerHoodTile, d = own.depth * kTilesPerHoodTile;
    if (own.ownFacing % 2 != 0) {
        std::swap(w, d);
    }
    return std::format("{}{}x{}", kind, w, d);
}

std::optional<std::filesystem::path> findLotTemplate(const std::vector<content::Product>& products, const std::string& name) {
    return content::newestDataFile(products, std::filesystem::path("Res") / "LotTemplates" / (name + ".package"));
}

std::optional<std::int32_t> firstQuadrantSeason(const dbpf::PackageImage& hood) {
    for (const auto& r : hood.resources) {
        if (r.key.type == nhoodid::kType) {
            return nhoodid::parse(bodyOf(r)).seasons[0];
        }
    }
    return std::nullopt;
}

std::optional<dbpf::PackageImage> firstEntryPackage(const dbpf::PackageImage& lotTemplate, std::int32_t lot, const MoveHood& hood, bool europeanRoads,
                                                    std::optional<std::int32_t> firstSeason, std::string& why) {
    const auto found = hood.lots.find(lot);
    if (found == hood.lots.end()) {
        why = "the lot has no description";
        return std::nullopt;
    }
    const nhood::LotDescriptionRecord& desc = found->second;
    const int facing = desc.own.ownFacing & 3;
    const bool beach = (desc.own.flags & kBeachLotFlag) != 0;
    dbpf::PackageImage package = lotTemplate;
    try {
        // Every grid turned. The floors, their pattern map, the heights and the water are made anew below.
        std::map<std::uint32_t, Cells> grids3D, grids2D;
        for (auto& r : package.resources) {
            if (r.key.type != lotgrid::k3DType && r.key.type != lotgrid::k2DType) {
                continue;
            }
            const auto grid = lotgrid::readGrid(bodyOf(r));
            const auto cells = grid ? splitCells(*grid, r.key.instance) : std::nullopt;
            if (!cells) {
                why = std::format("grid {:X} of the template can't be read", r.key.instance);
                return std::nullopt;
            }
            const bool paintMap = beach && !grid->threeD && r.key.instance >= content::kFirstPaintMapInstance && r.key.instance <= content::kByteListGridInstance;
            (grid->threeD ? grids3D : grids2D).insert_or_assign(r.key.instance, paintMap ? turnedPaintMap(*cells, facing) : turnedCells(*cells, facing));
        }
        const auto floorsAt = grids3D.find(content::kFloorGridInstance), lockedAt = grids3D.find(content::kLockedTileGridInstance),
                   heightsAt = grids3D.find(content::kFloorHeightGridInstance);
        const auto waterAt = grids2D.find(content::kWaterHeightGridInstance);
        if (floorsAt == grids3D.end() || lockedAt == grids3D.end() || heightsAt == grids3D.end() || waterAt == grids2D.end()) {
            why = "the template lacks its floor, locked tile, height or water grid";
            return std::nullopt;
        }
        Cells& heights = heightsAt->second;
        if (heights.grid.levels != 1 || floorsAt->second.grid.levels != 1 || heights.grid.width != floorsAt->second.grid.width + 1 ||
            heights.grid.height != floorsAt->second.grid.height + 1 || lockedAt->second.grid.width != floorsAt->second.grid.width ||
            lockedAt->second.grid.height != floorsAt->second.grid.height) {
            why = "the template's grids don't match in size";
            return std::nullopt;
        }
        Floors floors{floorsAt->second, lockedAt->second, {}};
        for (auto& cell : floors.floors.cells) {
            cell.assign(2 * kQuarters, 0);
        }
        // The road strips, a neighborhood tile laid once over all sides.
        MoveHood ground = hood;
        Ground g(ground);
        const TileRect rect = lotRectAt(desc, {static_cast<std::int32_t>(desc.x), static_cast<std::int32_t>(desc.y), desc.facing});
        std::vector<bool> done(static_cast<std::size_t>(std::max(0, rect.x1 - rect.x0)) * static_cast<std::size_t>(std::max(0, rect.y1 - rect.y0)));
        const int turn = (desc.facing - desc.own.ownFacing) & 3;
        bool crossing = false;
        std::array<bool, 4> flags{};
        for (int side = 0; side < 4; ++side) {
            if ((desc.own.roadSides >> side & 1) != 0) {
                layStrip(floors, side, turn, rect, g, done, europeanRoads, crossing, flags);
            }
        }
        buildHeights(heights, floors, desc, hood.terrain);
        if (beach) {
            shapeBeach(desc.own.ownFacing, static_cast<std::int32_t>(heights.grid.width) - 1, static_cast<std::int32_t>(heights.grid.height) - 1,
                       hood.terrain.seaLevel - std::bit_cast<float>(desc.elevation), [&](std::int32_t x, std::int32_t y, float height) {
                           setFloat(heights, 0, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), height);
                       });
        }
        Cells& water = waterAt->second;
        if (water.grid.width != heights.grid.width || water.grid.height != heights.grid.height) {
            why = "the template's water grid doesn't match its heights";
            return std::nullopt;
        }
        for (std::uint32_t x = 0; x < heights.grid.width; ++x) {
            for (std::uint32_t y = 0; y < heights.grid.height; ++y) {
                setFloat(water, 0, x, y, floatAt(heights, 0, x, y) - kWaterDepth);
            }
        }
        const std::uint32_t width = floors.floors.grid.width, depth = floors.floors.grid.height;
        const std::uint32_t templateWidth = facing % 2 != 0 ? depth : width, templateDepth = facing % 2 != 0 ? width : depth;
        for (auto& r : package.resources) {
            if (r.key.type == lotgrid::k3DType || r.key.type == lotgrid::k2DType) {
                const auto& grids = r.key.type == lotgrid::k3DType ? grids3D : grids2D;
                replace(r, lotgrid::writeGrid(joined(grids.at(r.key.instance))));
            } else if (r.key.type == stringmap::kType && r.key.instance == content::kFloorPatternMapInstance) {
                replace(r, stringmap::write(floors.patterns));
            } else if (r.key.type == lotrecords::kPairTableType && r.key.instance == kFloorProxyInstance) {
                replace(r, floorProxies(floors.patterns));
            } else if (r.key.type == nhood::kLotInfoType) {
                replace(r, nhood::writeLotInfo(desc.own));
            } else if (r.key.type == types::kLotTexture) {
                terrain::LotTexture texture = terrain::parseLotTexture(bodyOf(r));
                texture.canvas = desc.texture;
                if (facing % 2 != 0) {
                    std::swap(texture.width, texture.height);
                }
                replace(r, terrain::writeLotTexture(texture));
            } else if (r.key.type == worlddb::kType) {
                const auto record = worldBounds(bodyOf(r), facing);
                if (!record) {
                    why = "the template's world record can't be read";
                    return std::nullopt;
                }
                replace(r, worlddb::writeRecord(*record));
            }
        }
        turnObjects(package, facing, templateWidth, templateDepth, why);
        if (!why.empty()) {
            return std::nullopt;
        }
        addFirstSaveRecords(package, width, depth, why);
        if (!why.empty()) {
            return std::nullopt;
        }
        if (firstSeason && !holds(package, weather::kType, kWeatherInstance)) {
            if (const auto record = newLotWeather(desc.own.name, *firstSeason)) {
                addResource(package, weather::kType, kWeatherInstance, *record, kWeatherInstanceHigh);
            }
        }
    } catch (const std::exception& ex) {
        why = std::string("the template can't be built: ") + ex.what();
        return std::nullopt;
    }
    return package;
}

} // namespace ts2::sim
