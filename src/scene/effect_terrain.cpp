#include "scene/effect_terrain.hpp"

#include "scene/effect_collision.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace ts2::scene {

namespace {

using Vec3 = std::array<float, 3>;

Vec3 unit(const Vec3& v) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 0 && std::isfinite(length) ? Vec3{v[0] / length, v[1] / length, v[2] / length} : Vec3{0, 0, 1};
}

// Four values at a tile's corners (0,0), (1,0), (0,1), (1,1) blended bilinearly.
float blended(float a, float b, float c, float d, float across, float up) {
    const float low = a + (b - a) * across, high = c + (d - c) * across;
    return low + (high - low) * up;
}

// A lot's ground: a tile is four triangles that meet in its middle, at the mean of its corners.
struct GroundCorners {
    const Scene& lot;
    int width, depth;

    float corner(int x, int y) const {
        const float h = lot.floorHeight(1, static_cast<float>(x), static_cast<float>(y));
        return std::isfinite(h) ? h : 0;
    }

    // The sum of the normals of a tile's two triangles at one of its corners.
    Vec3 atCorner(int tileX, int tileY, bool right, bool top) const {
        const float a = corner(tileX, tileY), b = corner(tileX + 1, tileY), c = corner(tileX, tileY + 1), d = corner(tileX + 1, tileY + 1);
        const float middle = (a + b + c + d) * 0.25f;
        const Vec3 side = right ? unit({2 * middle - b - d, b - d, 1}) : unit({a + c - 2 * middle, a - c, 1});
        const Vec3 edge = top ? unit({c - d, 2 * middle - c - d, 1}) : unit({a - b, a + b - 2 * middle, 1});
        return {side[0] + edge[0], side[1] + edge[1], side[2] + edge[2]};
    }

    // BUGFIX: for the tiles left of a corner, the original takes the triangle on their far side.
    Vec3 cornerNormal(int x, int y) const {
        Vec3 sum{};
        for (const bool right : {false, true}) {
            for (const bool top : {false, true}) {
                const int tileX = right ? x - 1 : x, tileY = top ? y - 1 : y;
                if (tileX < 0 || tileY < 0 || tileX >= width || tileY >= depth) {
                    continue;
                }
                const Vec3 n = atCorner(tileX, tileY, right, top);
                for (std::size_t i = 0; i < 3; ++i) {
                    sum[i] += n[i];
                }
            }
        }
        return unit(sum);
    }
};

// Where a point falls on the vertex grid: the tile's corner and how far across it, each 0 to 1.
struct GridPlace {
    std::size_t column = 0, row = 0;
    float across = 0, up = 0;
};

GridPlace gridPlace(const PaintedTerrain& t, float x, float y) {
    const float u = std::clamp(std::isfinite(x) ? x / t.tileSize : 0.0f, 0.0f, static_cast<float>(t.columns - 1));
    const float v = std::clamp(std::isfinite(y) ? y / t.tileSize : 0.0f, 0.0f, static_cast<float>(t.rows - 1));
    GridPlace out;
    out.column = std::min(static_cast<std::size_t>(u), static_cast<std::size_t>(t.columns - 2));
    out.row = std::min(static_cast<std::size_t>(v), static_cast<std::size_t>(t.rows - 2));
    out.across = u - static_cast<float>(out.column);
    out.up = v - static_cast<float>(out.row);
    return out;
}

} // namespace

EffectTerrain effectTerrain(const PaintedTerrain& terrain) {
    EffectTerrain out;
    const std::size_t corners = static_cast<std::size_t>(terrain.columns) * terrain.rows;
    if (terrain.columns < 2 || terrain.rows < 2 || !(terrain.tileSize > 0) || terrain.heights.size() < corners ||
        terrain.normals.size() < corners * 3) {
        return out;
    }
    out.width = static_cast<float>(terrain.columns - 1) * terrain.tileSize;
    out.depth = static_cast<float>(terrain.rows - 1) * terrain.tileSize;
    out.waterLevel = terrain.waterLevel;
    // A copy, so the functions outlive any change to the scene's terrain.
    const auto grid = std::make_shared<PaintedTerrain>();
    grid->columns = terrain.columns;
    grid->rows = terrain.rows;
    grid->tileSize = terrain.tileSize;
    grid->heights = terrain.heights;
    grid->normals = terrain.normals;
    out.height = [grid](float x, float y) {
        const PaintedTerrain& t = *grid;
        const GridPlace g = gridPlace(t, x, y);
        const std::size_t at = g.row * t.columns + g.column;
        return blended(t.heights[at], t.heights[at + 1], t.heights[at + t.columns], t.heights[at + t.columns + 1], g.across, g.up);
    };
    out.normal = [grid](float x, float y) {
        const PaintedTerrain& t = *grid;
        const GridPlace g = gridPlace(t, x, y);
        const std::size_t at = g.row * t.columns + g.column;
        std::array<float, 3> n{};
        for (std::size_t i = 0; i < 3; ++i) {
            n[i] = blended(t.normals[at * 3 + i], t.normals[(at + 1) * 3 + i], t.normals[(at + t.columns) * 3 + i],
                           t.normals[(at + t.columns + 1) * 3 + i], g.across, g.up);
        }
        return unit(n);
    };
    return out;
}

EffectTerrain effectTerrain(const Scene& lot, const EmitterPlace& place) {
    constexpr float kMostTiles = 256;
    EffectTerrain out;
    if (!lot.floorHeight || !(lot.lotSize[0] >= 1) || !(lot.lotSize[1] >= 1) || lot.lotSize[0] > kMostTiles || lot.lotSize[1] > kMostTiles) {
        return out;
    }
    const GroundCorners ground{lot, static_cast<int>(lot.lotSize[0]), static_cast<int>(lot.lotSize[1])};
    out.width = static_cast<float>(ground.width);
    out.depth = static_cast<float>(ground.depth);
    out.place = place;
    out.waterLevel = place.position[2];
    EffectTerrain corner;
    corner.place = place;
    const auto tileAt = [](float at, int tiles, float& across) {
        const float on = std::clamp(std::isfinite(at) ? at : 0.0f, 0.0f, static_cast<float>(tiles));
        const int tile = std::min(static_cast<int>(on), tiles - 1);
        across = on - static_cast<float>(tile);
        return tile;
    };
    out.height = [ground, tileAt, corner](float x, float y) {
        const auto at = corner.fromCorner(x, y);
        float across = 0, up = 0;
        const int tx = tileAt(at[0], ground.width, across), ty = tileAt(at[1], ground.depth, up);
        return corner.place.position[2] + blended(ground.corner(tx, ty), ground.corner(tx + 1, ty), ground.corner(tx, ty + 1), ground.corner(tx + 1, ty + 1), across, up);
    };
    out.normal = [ground, tileAt, corner](float x, float y) {
        const auto at = corner.fromCorner(x, y);
        float across = 0, up = 0;
        const int tx = tileAt(at[0], ground.width, across), ty = tileAt(at[1], ground.depth, up);
        const Vec3 a = ground.cornerNormal(tx, ty), b = ground.cornerNormal(tx + 1, ty);
        const Vec3 c = ground.cornerNormal(tx, ty + 1), d = ground.cornerNormal(tx + 1, ty + 1);
        Vec3 n{};
        for (std::size_t i = 0; i < 3; ++i) {
            n[i] = blended(a[i], b[i], c[i], d[i], across, up);
        }
        const auto& r = corner.place.rotation;
        return unit({r[0] * n[0] + r[1] * n[1] + r[2] * n[2], r[3] * n[0] + r[4] * n[1] + r[5] * n[2], r[6] * n[0] + r[7] * n[1] + r[8] * n[2]});
    };
    return out;
}

Vec3 pointAhead(const TerrainMeeting& meeting, const Vec3& position, const Vec3& velocity) {
    const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    const float k = meeting.lookAhead * (speed > 10 ? 1 / speed : 0.1f);
    return {position[0] + velocity[0] * k, position[1] + velocity[1] * k, position[2] + velocity[2] * k};
}

bool pushFromGround(const EffectTerrain& terrain, const TerrainMeeting& meeting, const Vec3& ahead, float seconds,
                    const std::array<float, 9>& rotation, Vec3& push) {
    push = {};
    // Off the terrain there is nothing ahead to steer from.
    if (!terrain.holds(ahead[0], ahead[1])) {
        return true;
    }
    const float clear = ahead[2] - terrain.height(ahead[0], ahead[1]);
    if (clear < meeting.deathHeight) {
        return false;
    }
    if (clear < meeting.avoidHeight) {
        const Vec3 n = terrain.normal(ahead[0], ahead[1]);
        const float strength = (meeting.avoidHeight - clear) * (meeting.avoidHeight - clear) * seconds * meeting.avoidStrength;
        push = turnedBack({n[0] * strength, n[1] * strength, n[2] * meeting.avoidUpward * strength}, rotation);
    }
    return true;
}

bool meetGround(const EffectTerrain& terrain, const TerrainMeeting& meeting, const Vec3& at, const std::array<float, 9>& rotation,
                const std::function<float()>& chance, Vec3& velocity) {
    const Vec3 normal = turnedBack(terrain.normal(at[0], at[1]), rotation);
    const float into = velocity[0] * normal[0] + velocity[1] * normal[1] + velocity[2] * normal[2];
    if (meeting.bounce == 0 && !(into < 0)) {
        return true;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        velocity[i] -= normal[i] * (1 + meeting.bounce) * into;
    }
    return meeting.bounce == 0 || !(meeting.bounceDeath > 0) || !(chance() < meeting.bounceDeath);
}

} // namespace ts2::scene
