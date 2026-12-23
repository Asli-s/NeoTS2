#include "move_lot_tool.hpp"

#include "cursors.hpp"
#include "content/install.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>

namespace app {

namespace {

constexpr float kTile = 10;

// The ground's height at a vertex, 0 off the map or past the end of a short height list.
float vertexHeight(const ts2::scene::PaintedTerrain& g, std::int64_t x, std::int64_t y) {
    if (x < 0 || y < 0 || x >= g.columns || y >= g.rows) {
        return 0;
    }
    const std::size_t at = static_cast<std::size_t>(y) * g.columns + static_cast<std::size_t>(x);
    return at < g.heights.size() ? g.heights[at] : 0;
}

// The ground's height at a point of the world, on the two triangles each tile is split into from
// its (x, y) corner to its (x + 1, y + 1) corner. None off the map.
std::optional<float> heightAt(const ts2::scene::PaintedTerrain& g, float wx, float wy) {
    const float gx = wx / g.tileSize, gy = wy / g.tileSize;
    // Also turns away a zero tile size and points too far to fit an integer.
    if (!(gx >= 0 && gy >= 0 && gx < static_cast<float>(g.columns) && gy < static_cast<float>(g.rows))) {
        return std::nullopt;
    }
    const auto x = static_cast<std::int64_t>(std::floor(gx)), y = static_cast<std::int64_t>(std::floor(gy));
    if (x < 0 || y < 0 || x + 1 >= g.columns || y + 1 >= g.rows) {
        return std::nullopt;
    }
    const float u = gx - static_cast<float>(x), v = gy - static_cast<float>(y);
    const float h00 = vertexHeight(g, x, y), h10 = vertexHeight(g, x + 1, y), h01 = vertexHeight(g, x, y + 1), h11 = vertexHeight(g, x + 1, y + 1);
    return u >= v ? h00 + (h10 - h00) * u + (h11 - h10) * v : h00 + (h11 - h01) * u + (h01 - h00) * v;
}

// A copy of the ground over tiles [x0, x1) x [y0, y1), lifted, its texture stretched once over it
// (u along x, v along y) and turned for a road row on `side`, so that the road drawn on it runs along
// the row: 0 (u, v), 1 (v, u), 2 (1 - u, 1 - v), 3 (1 - v, 1 - u).
void addGroundCopy(ts2::scene::Primitive& p, const ts2::scene::PaintedTerrain& g, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                   float lift, int side) {
    if (x1 <= x0 || y1 <= y0 || x0 < 0 || y0 < 0 || x1 >= static_cast<std::int32_t>(g.columns) || y1 >= static_cast<std::int32_t>(g.rows) ||
        g.heights.size() < static_cast<std::size_t>(g.columns) * g.rows) {
        return;
    }
    const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
    const auto across = static_cast<std::uint32_t>(x1 - x0 + 1);
    for (std::int32_t y = y0; y <= y1; ++y) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            const std::size_t corner = static_cast<std::size_t>(y) * g.columns + static_cast<std::size_t>(x);
            p.positions.insert(p.positions.end(), {static_cast<float>(x) * g.tileSize, static_cast<float>(y) * g.tileSize, g.heights[corner] + lift});
            if (corner * 3 + 2 < g.normals.size()) {
                p.normals.insert(p.normals.end(), {g.normals[corner * 3], g.normals[corner * 3 + 1], g.normals[corner * 3 + 2]});
            } else {
                p.normals.insert(p.normals.end(), {0, 0, 1});
            }
            const float u = static_cast<float>(x - x0) / static_cast<float>(x1 - x0), v = static_cast<float>(y - y0) / static_cast<float>(y1 - y0);
            switch (side) {
            case 1: p.uvs.insert(p.uvs.end(), {v, u}); break;
            case 2: p.uvs.insert(p.uvs.end(), {1 - u, 1 - v}); break;
            case 3: p.uvs.insert(p.uvs.end(), {1 - v, 1 - u}); break;
            default: p.uvs.insert(p.uvs.end(), {u, v}); break;
            }
        }
    }
    for (std::uint32_t y = 0; y < static_cast<std::uint32_t>(y1 - y0); ++y) {
        for (std::uint32_t x = 0; x < static_cast<std::uint32_t>(x1 - x0); ++x) {
            const std::uint32_t a = first + y * across + x, b = a + 1, d = a + across, e = d + 1;
            p.indices.insert(p.indices.end(), {a, b, e, a, e, d});
        }
    }
}

} // namespace

LotPlopTunables readLotPlopTunables(const std::filesystem::path& install) {
    LotPlopTunables out;
    const auto file = ts2::content::newestDataFile(ts2::content::findProducts(install), "Sys/Neighborhood.ini");
    if (!file) {
        return out;
    }
    std::ifstream in(*file);
    std::string section;
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with('[')) {
            section = line.substr(0, line.find(']') + 1);
            continue;
        }
        const auto number = [&](std::string_view wanted, std::string_view key, float& value) {
            if (section == wanted && line.starts_with(key)) {
                try {
                    value = std::stof(line.substr(key.size()));
                } catch (const std::exception&) {
                }
            }
        };
        number("[LotPlopTunables]", "MaxLotSlope=", out.maxSlope);
        number("[LotPlopTunables]", "HighlightOffsetAboveTerrain=", out.highlightOffset);
        number("[SmoothingUnderNewLot]", "SmoothingTalusAngle=", out.smoothing.talusAngle);
        float passes = static_cast<float>(out.smoothing.passes);
        number("[SmoothingUnderNewLot]", "NumberOfSmoothingPasses=", passes);
        // More passes than this only slow the placing, and a broken file could ask for billions.
        constexpr float kMostPasses = 1000;
        // "nan" reads as a number too, and is taken as no passes.
        out.smoothing.passes = passes >= 0 ? static_cast<int>(std::min(passes, kMostPasses)) : 0;
    }
    return out;
}

std::optional<std::uint8_t> facingFromDrag(float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0;
    if (std::abs(dx) + std::abs(dy) < 16) {
        return std::nullopt;
    }
    const double angle = std::atan2(static_cast<double>(dy), static_cast<double>(dx)) + std::numbers::pi;
    const auto quarter = static_cast<int>(std::floor(4.5 - angle * 2 / std::numbers::pi));
    return static_cast<std::uint8_t>(std::clamp((quarter + 4) % 4, 0, 3));
}

std::uint32_t turnCursor(std::uint8_t facing) {
    switch (facing) {
    case 0: return Cursors::kRotateNorthWest;
    case 1: return Cursors::kRotateSouthWest;
    case 2: return Cursors::kRotateSouthEast;
    default: return Cursors::kRotateNorthEast;
    }
}

ts2::scene::Transform imposterPlace(const ts2::nhood::LotDescriptionRecord& lot, const ts2::sim::LotSpot& spot, float elevation) {
    const unsigned k = (static_cast<unsigned>(spot.facing) - lot.own.ownFacing + 4) & 3;
    const auto lw = static_cast<float>(lot.own.width), ld = static_cast<float>(lot.own.depth);
    const float offsets[4][2] = {{0, 0}, {0, lw}, {lw, ld}, {ld, 0}};
    return ts2::scene::Transform::at((static_cast<float>(spot.x) + offsets[k][0]) * kTile, (static_cast<float>(spot.y) + offsets[k][1]) * kTile, elevation,
                                     -static_cast<float>(k) * std::numbers::pi_v<float> / 2);
}

std::optional<float> highestCorner(const ts2::scene::PaintedTerrain& ground, const ts2::sim::TileRect& rect) {
    if (rect.x0 < 0 || rect.y0 < 0 || rect.x1 >= static_cast<std::int32_t>(ground.columns) || rect.y1 >= static_cast<std::int32_t>(ground.rows) ||
        ground.heights.size() < static_cast<std::size_t>(ground.columns) * ground.rows) {
        return std::nullopt;
    }
    float highest = -std::numeric_limits<float>::max();
    for (std::int32_t y = rect.y0; y <= rect.y1; ++y) {
        for (std::int32_t x = rect.x0; x <= rect.x1; ++x) {
            highest = std::max(highest, ground.heights[static_cast<std::size_t>(y) * ground.columns + static_cast<std::size_t>(x)]);
        }
    }
    return highest;
}

ts2::nhood::LotDescription imposterDescription(const ts2::nhood::LotDescriptionRecord& lot) {
    ts2::nhood::LotDescription d;
    d.width = lot.own.width;
    d.depth = lot.own.depth;
    d.type = lot.own.type;
    d.roadSides = lot.own.roadSides;
    d.ownFacing = lot.own.ownFacing;
    d.flags = lot.own.flags;
    d.x = lot.x;
    d.y = lot.y;
    std::memcpy(&d.elevation, &lot.elevation, sizeof d.elevation);
    d.id = static_cast<std::uint32_t>(lot.id);
    d.facing = lot.facing;
    return d;
}

std::vector<ts2::scene::BeachLot> beachLotsOf(const ts2::sim::MoveHood& hood) {
    std::vector<ts2::scene::BeachLot> out;
    for (const auto& [id, lot] : hood.lots) {
        if (const auto beach = ts2::scene::beachLot(ts2::scene::lotFootprint(imposterDescription(lot)), kTile)) {
            out.push_back(*beach);
        }
    }
    return out;
}

ts2::scene::Mesh lotGhost(const ts2::scene::PaintedTerrain& ground, const ts2::sim::TileRect& rect, const std::array<bool, 4>& roadSides,
                          std::uint8_t facing, float lift, int house, int road, int arrow) {
    ts2::scene::Mesh mesh;
    mesh.name = "lot move ghost";
    ts2::scene::Primitive h, r;
    h.material = house;
    r.material = road;
    // Sides: 0 -x, 1 +y, 2 +x, 3 -y.
    const std::int32_t a = roadSides[0] ? 1 : 0, b = roadSides[1] ? 1 : 0, c = roadSides[2] ? 1 : 0, d = roadSides[3] ? 1 : 0;
    addGroundCopy(h, ground, rect.x0 + a, rect.y0 + d, rect.x1 - c, rect.y1 - b, lift, 0);
    if (roadSides[0]) {
        addGroundCopy(r, ground, rect.x0, rect.y0 + d, rect.x0 + 1, rect.y1 - b, lift, 0);
    }
    if (roadSides[1]) {
        addGroundCopy(r, ground, rect.x0 + a, rect.y1 - 1, rect.x1 - c, rect.y1, lift, 1);
    }
    if (roadSides[2]) {
        addGroundCopy(r, ground, rect.x1 - 1, rect.y0 + d, rect.x1, rect.y1 - b, lift, 2);
    }
    if (roadSides[3]) {
        addGroundCopy(r, ground, rect.x0 + a, rect.y0, rect.x1 - c, rect.y0 + 1, lift, 3);
    }
    if (house >= 0 && !h.indices.empty()) {
        mesh.primitives.push_back(std::move(h));
    }
    if (road >= 0 && !r.indices.empty()) {
        mesh.primitives.push_back(std::move(r));
    }
    // The front arrow: a 10 by 30 quad turned by (5 - facing) quarters, at the middle of the facing
    // side on the ground.
    if (arrow >= 0 && facing < 4) {
        const float x0 = static_cast<float>(rect.x0) * kTile, y0 = static_cast<float>(rect.y0) * kTile;
        const float x1 = static_cast<float>(rect.x1) * kTile, y1 = static_cast<float>(rect.y1) * kTile;
        const float mids[4][2] = {{x0, (y0 + y1) / 2}, {(x0 + x1) / 2, y1}, {x1, (y0 + y1) / 2}, {(x0 + x1) / 2, y0}};
        const float cx = mids[facing][0], cy = mids[facing][1];
        const float cz = heightAt(ground, cx, cy).value_or(0);
        const float turn = static_cast<float>((5 - facing) % 4) * std::numbers::pi_v<float> / 2;
        const float cs = std::cos(turn), sn = std::sin(turn);
        ts2::scene::Primitive p;
        p.material = arrow;
        const float corners[4][4] = {{-5, -15, 0, 0}, {-5, 15, 0, 1}, {5, 15, 1, 1}, {5, -15, 1, 0}};
        for (const auto& k : corners) {
            p.positions.insert(p.positions.end(), {cx + k[0] * cs - k[1] * sn, cy + k[0] * sn + k[1] * cs, cz});
            p.normals.insert(p.normals.end(), {0, 0, 1});
            p.uvs.insert(p.uvs.end(), {k[2], k[3]});
        }
        p.indices = {0, 2, 1, 0, 3, 2};
        mesh.primitives.push_back(std::move(p));
    }
    return mesh;
}

std::optional<std::array<float, 3>> hoodGroundHit(const ts2::scene::PaintedTerrain& ground, const std::array<float, 3>& eye, const std::array<float, 3>& ray) {
    const float length = std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]);
    if (length < 1e-6f || ground.columns < 2 || ground.rows < 2) {
        return std::nullopt;
    }
    const std::array<float, 3> d{ray[0] / length, ray[1] / length, ray[2] / length};
    const auto at = [&](float t) { return std::array<float, 3>{eye[0] + d[0] * t, eye[1] + d[1] * t, eye[2] + d[2] * t}; };
    const auto below = [&](float t) {
        const auto p = at(t);
        const auto h = heightAt(ground, p[0], p[1]);
        return h && p[2] <= *h;
    };
    // Steps of a fifth of a tile, as far as the map reaches from the eye, then halved down to the crossing.
    const float reach = std::hypot(static_cast<float>(ground.columns), static_cast<float>(ground.rows)) * ground.tileSize * 2;
    const float step = ground.tileSize / 5;
    for (float t = step; t < reach; t += step) {
        if (!below(t)) {
            continue;
        }
        float lo = t - step, hi = t;
        for (int i = 0; i < 24; ++i) {
            const float mid = (lo + hi) / 2;
            (below(mid) ? hi : lo) = mid;
        }
        return at(hi);
    }
    return std::nullopt;
}

} // namespace app
