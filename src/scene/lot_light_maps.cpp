#include "scene/lot_light_maps.hpp"

#include "scene/incidence_map.hpp"
#include "scene/light_map_texels.hpp"
#include "scene/object_lights.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <optional>
#include <span>

namespace ts2::scene::lotlightmaps {

namespace {

void put(Image& image, std::size_t x, std::size_t y, const walllight::Pixel& p) {
    if (x >= image.width || y >= image.height) return;
    auto* rgba = &image.rgba[(y * image.width + x) * 4];
    rgba[0] = p.r;
    rgba[1] = p.g;
    rgba[2] = p.b;
    rgba[3] = p.a;
}

// Rounds to the nearest whole number, halves to even, whatever the processor's rounding mode.
double roundHalfEven(double v) {
    const double down = std::floor(v);
    const double rest = v - down;
    return rest > 0.5 || (rest == 0.5 && std::fmod(down, 2.0) != 0) ? down + 1 : down;
}

// How much a surface faces the sun, as a texel's alpha.
std::uint8_t facingSun(const lightmaptexels::Outdoor& outdoor, const std::array<float, 3>& n) {
    if (outdoor.lights.empty()) {
        return 0;
    }
    const auto& d = outdoor.lights.front().direction;
    return static_cast<std::uint8_t>(std::lround(255 * std::clamp(n[0] * d[0] + n[1] * d[1] + n[2] * d[2], 0.0f, 1.0f)));
}

// The sun on a floor texel of a level: under the shadow it fades, and the game keeps how much
// reaches the texel in its alpha (the square root of it, as a byte).
lightmaptexels::OutdoorTexel floorTexel(const Sunlight& sun, int level, int tx, int ty, int i, int k) {
    lightmaptexels::OutdoorTexel out;
    if (sun.apart) {
        if (level == 0 && sun.terrain && sun.terrain(tx, ty) && sun.terrainNormal) {
            out.normal = sun.terrainNormal(static_cast<float>(tx) + i / 8.0f, static_cast<float>(ty) + k / 8.0f);
        }
        return out;
    }
    const int sx = lotshadow::kSamplesPerTile * tx + i, sy = lotshadow::kSamplesPerTile * ty + k;
    const auto& grid = *sun.shadow;
    if (sx < 0 || sy < 0 || sx >= grid.width || sy >= grid.height) return out;
    const bool terrain = level == 0 && sun.terrain && sun.terrain(tx, ty);
    float ground;
    if (terrain) {
        ground = grid.groundAt(sx, sy);
        if (sun.terrainNormal) out.normal = sun.terrainNormal(static_cast<float>(tx) + i / 8.0f, static_cast<float>(ty) + k / 8.0f);
    } else {
        ground = sun.lot->corner ? sun.lot->corner(tx, ty, level) : 0;
    }
    const float depth = grid.shadow[static_cast<std::size_t>(sy) * static_cast<std::size_t>(grid.width) + static_cast<std::size_t>(sx)] - ground;
    out.sun = lotshadow::sunVisible(depth, sun.zone);
    if (depth > 0) {
        out.alpha = static_cast<std::uint8_t>(std::clamp(roundHalfEven(256.0 * std::sqrt(std::max(1.0 - static_cast<double>(depth) * sun.zone, 0.0))), 0.0, 255.0));
    }
    return out;
}

// A wall face turned to the sun: each texel's point on the face, an eighth of a tile out from it,
// against the shadow. The bottom of the face is at the lower of its ends' floors, its height whole
// metres up to the floor above, or `metres` where it reaches a roof instead.
void shadeWall(std::span<walllight::Pixel> texels, lightmaptexels::Size size, const Sunlight& sun, const lightmaptexels::Outdoor& outdoor,
               int level, const walllight::Segment& seg, const std::array<float, 3>& n, std::optional<int> metres) {
    const auto& lot = *sun.lot;
    const float bottom = std::min(lotshadow::elevation(lot, seg.x0, seg.y0, level), lotshadow::elevation(lot, seg.x1, seg.y1, level));
    const float top = std::max(lotshadow::elevation(lot, seg.x0, seg.y0, level + 1), lotshadow::elevation(lot, seg.x1, seg.y1, level + 1));
    const float height = metres ? static_cast<float>(*metres) : std::ceil(top - bottom);
    const bool small = size.width == 4 && size.height == 8;
    const float u0 = small ? -0.25f : 0.0f, du = small ? 0.5f : static_cast<float>(1.0 / (size.width - 1));
    const float v0 = small ? -1.0f / 12 : 0.0f, dv = small ? 1.0f / 6 : static_cast<float>(1.0 / (size.height - 1));
    float v = v0;
    for (int row = 0; row < size.height; ++row) {
        float u = u0;
        for (int x = 0; x < size.width; ++x) {
            const float px = seg.x0 + (seg.x1 - seg.x0) * u + n[0] * lotshadow::kCell;
            const float py = seg.y0 + (seg.y1 - seg.y0) * u + n[1] * lotshadow::kCell;
            const float pz = bottom + height * v;
            const float depth = sun.shadow->shadowAt(px, py) - pz;
            auto& t = texels[static_cast<std::size_t>(row * size.width + x)];
            const auto add = lightmaptexels::outdoorAdd(outdoor, n, lotshadow::sunVisible(depth, sun.zone));
            t = {static_cast<std::uint8_t>(std::min(255, t.b + add.b)), static_cast<std::uint8_t>(std::min(255, t.g + add.g)),
                 static_cast<std::uint8_t>(std::min(255, t.r + add.r)), t.a};
            u += du;
        }
        v += dv;
    }
}

int brightness(const std::uint8_t* rgb) {
    return rgb[0] + rgb[1] + rgb[2];
}

// What the lamps and windows give of a texel's light: red, green and blue added up.
std::uint16_t lampPart(const walllight::Pixel& lit, const walllight::Pixel& unlit) {
    return static_cast<std::uint16_t>(std::max(lit.r + lit.g + lit.b - unlit.r - unlit.g - unlit.b, 0));
}

constexpr std::uint16_t kNoFace = 0xFFFF;  // a texel no wall face uses

// Writes a light map's incidence map into its image when the sizes agree. Its alpha, which the game leaves
// full, holds the lamps' and windows' share of the light in `whole` for Lamp Shadows.
void putIncidence(Image* target, const Image& lightMap, const lotlighting::Settings& settings, float heightClamp,
                  const std::vector<std::uint16_t>& lamps, const Image& whole) {
    if (!target) return;
    Image incidence = incidenceMap(lightMap, settings.incidenceScale, heightClamp);
    if (incidence.width == target->width && incidence.height == target->height) {
        const std::size_t width = whole.width;
        if (width / 2 == incidence.width && whole.height / 2 == incidence.height && lamps.size() == width * whole.height &&
            whole.rgba.size() == lamps.size() * 4) {
            std::vector<std::uint8_t> used(static_cast<std::size_t>(incidence.width) * incidence.height);
            for (std::size_t y = 0; y < incidence.height; ++y) {
                for (std::size_t x = 0; x < incidence.width; ++x) {
                    int lit = 0, all = 0;
                    for (const std::size_t at : {2 * y * width + 2 * x, 2 * y * width + 2 * x + 1, (2 * y + 1) * width + 2 * x, (2 * y + 1) * width + 2 * x + 1}) {
                        if (lamps[at] != kNoFace) {
                            lit += lamps[at];
                            all += brightness(&whole.rgba[at * 4]);
                            used[y * incidence.width + x] = 1;
                        }
                    }
                    incidence.rgba[(y * incidence.width + x) * 4 + 3] = static_cast<std::uint8_t>(all > 0 ? std::min(255, 255 * lit / all) : 0);
                }
            }
            // The texels around a face take its edge's share, as a face's edge is blended with them.
            const auto share = [&](std::size_t x, std::size_t y) { return incidence.rgba[(y * incidence.width + x) * 4 + 3]; };
            const auto isUsed = [&](std::size_t x, std::size_t y) { return x < incidence.width && y < incidence.height && used[y * incidence.width + x] != 0; };
            for (std::size_t y = 0; y < incidence.height; ++y) {
                for (std::size_t x = 0; x < incidence.width; ++x) {
                    if (!isUsed(x, y)) {
                        auto& alpha = incidence.rgba[(y * incidence.width + x) * 4 + 3];
                        alpha = isUsed(x, y + 1) ? share(x, y + 1) : isUsed(x, y - 1) ? share(x, y - 1) : isUsed(x - 1, y) ? share(x - 1, y) : std::uint8_t{0};
                    }
                }
            }
        }
        *target = std::move(incidence);
    }
}

// Lights the curved pool walls from the straight ones behind them. A point of the curve takes the light
// of the two sides it bulges into, straight behind it on each, by how far it faces them.
// BUGFIX: the original means each quarter of the curve to show the wall behind it, but its model asks for
// the first wall all along, so the light breaks off where the curve ends.
void lightCurvedWalls(const LightMaps& maps, Image& image) {
    for (const auto& curved : maps.curvedWalls) {
        std::array<const LightMaps::Rect*, 4> faces{};
        for (std::size_t k = 0; k < faces.size(); ++k) {
            const auto at = maps.wallRects.find(curved.faces[k]);
            faces[k] = at != maps.wallRects.end() ? &at->second : nullptr;
        }
        if (std::ranges::find(faces, nullptr) != faces.end()) {
            continue;
        }
        const auto& r = curved.rect;
        const auto inside = [&](const LightMaps::Rect& b) {
            return b.x0 >= 0 && b.y0 >= 0 && b.x1 - b.x0 > 2 && b.x1 <= static_cast<int>(image.width) && b.y1 <= static_cast<int>(image.height) &&
                   b.y1 - b.y0 == r.y1 - r.y0;
        };
        if (!inside(r) || !std::ranges::all_of(faces, [&](const auto* f) { return inside(*f); })) {
            continue;
        }
        // The light `tiles` along the two faces from `first` on.
        const auto along = [&](std::size_t first, float tiles, int row, std::size_t channel) {
            const std::size_t face = tiles < 1 ? first : first + 1;
            const auto& f = *faces[face];
            const float x = 0.5f + std::clamp(tiles - static_cast<float>(face - first), 0.0f, 1.0f) * static_cast<float>(f.x1 - f.x0 - 2);
            const int left = std::min(static_cast<int>(x), f.x1 - f.x0 - 2);
            const auto texel = [&](int dx) {
                return static_cast<float>(image.rgba[(static_cast<std::size_t>(f.y0 + row) * image.width + static_cast<std::size_t>(f.x0 + left + dx)) * 4 + channel]);
            };
            return std::lerp(texel(0), texel(1), x - static_cast<float>(left));
        };
        const float length = static_cast<float>(r.x1 - r.x0 - 2);
        for (int x = r.x0; x < r.x1; ++x) {
            const float part = std::clamp((static_cast<float>(x - r.x0) - 0.5f) / length, 0.0f, 1.0f);
            const float angle = part * std::numbers::pi_v<float> / 2, s = std::sin(angle), c = std::cos(angle);
            for (int y = r.y0; y < r.y1; ++y) {
                for (std::size_t k = 0; k < 4; ++k) {
                    const float light = along(0, 2 * s, y - r.y0, k) * c * c + along(2, 2 * (1 - c), y - r.y0, k) * s * s;
                    image.rgba[(static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4 + k] = static_cast<std::uint8_t>(std::lround(light));
                }
            }
        }
    }
}

} // namespace

GroundNormals groundNormals(const lotshadow::Inputs& lot) {
    constexpr int kMaxTiles = 256;
    GroundNormals out;
    if (!lot.corner || lot.levels <= 0 || lot.width <= 0 || lot.height <= 0 || lot.width > kMaxTiles || lot.height > kMaxTiles) {
        return out;
    }
    const int w = lot.width, h = lot.height;
    out.width = w;
    out.height = h;
    out.corners.assign(static_cast<std::size_t>(w + 1) * static_cast<std::size_t>(h + 1), {0, 0, 0});
    auto corner = [&](int x, int y) -> std::array<float, 3>& {
        return out.corners[static_cast<std::size_t>(y) * static_cast<std::size_t>(w + 1) + static_cast<std::size_t>(x)];
    };
    auto add = [](std::array<float, 3>& to, const std::array<float, 3>& n) {
        for (std::size_t c = 0; c < 3; ++c) to[c] += n[c];
    };
    auto unit = [](std::array<float, 3> n) {
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        return len > 0 && std::isfinite(len) ? std::array<float, 3>{n[0] / len, n[1] / len, n[2] / len} : std::array<float, 3>{0, 0, 1};
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float h00 = lot.corner(x, y, 0);
            const float d10 = lot.corner(x + 1, y, 0) - h00, d01 = lot.corner(x, y + 1, 0) - h00, d11 = lot.corner(x + 1, y + 1, 0) - h00;
            // Triangle (x, y) (x + 1, y) (x + 1, y + 1), then (x, y) (x + 1, y + 1) (x, y + 1).
            const auto lower = unit({-d10, d10 - d11, 1});
            const auto upper = unit({d01 - d11, -d01, 1});
            add(corner(x, y), lower);
            add(corner(x + 1, y), lower);
            add(corner(x + 1, y + 1), lower);
            add(corner(x, y), upper);
            add(corner(x + 1, y + 1), upper);
            add(corner(x, y + 1), upper);
        }
    }
    for (auto& n : out.corners) n = unit(n);
    return out;
}

std::array<float, 3> underwaterNormal(const std::array<float, 3>& normal, float depth) {
    constexpr float kFlatDepth = 1;
    const float t = std::isfinite(depth) ? std::clamp(depth / kFlatDepth, 0.0f, 1.0f) : 0.0f;
    const std::array<float, 3> n{normal[0] * (1 - t), normal[1] * (1 - t), normal[2] * (1 - t) + t};
    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return len > 0 && std::isfinite(len) ? std::array<float, 3>{n[0] / len, n[1] / len, n[2] / len} : std::array<float, 3>{0, 0, 1};
}

GroundNormals groundNormals(const Scene::DrawnGround& drawn) {
    constexpr std::uint32_t kMaxTiles = 256, kMaxSteps = 16;
    GroundNormals out;
    const std::uint32_t steps = drawn.steps, columns = drawn.columns, rows = drawn.rows;
    if (steps == 0 || steps > kMaxSteps || columns < 2 || rows < 2 || (columns - 1) % steps != 0 || (rows - 1) % steps != 0 ||
        (columns - 1) / steps > kMaxTiles || (rows - 1) / steps > kMaxTiles ||
        drawn.heights.size() != static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows)) {
        return out;
    }
    out.width = static_cast<int>((columns - 1) / steps);
    out.height = static_cast<int>((rows - 1) / steps);
    out.steps = static_cast<int>(steps);
    out.corners.resize(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
    const auto height = [&](std::int64_t i, std::int64_t j) {
        const auto ci = static_cast<std::size_t>(std::clamp<std::int64_t>(i, 0, columns - 1));
        const auto cj = static_cast<std::size_t>(std::clamp<std::int64_t>(j, 0, rows - 1));
        return drawn.heights[ci * rows + cj];
    };
    const float step = 1.0f / static_cast<float>(steps);
    for (std::int64_t j = 0; j < rows; ++j) {
        for (std::int64_t i = 0; i < columns; ++i) {
            const float sx = (height(i + 1, j) - height(i - 1, j)) / (2 * step), sy = (height(i, j + 1) - height(i, j - 1)) / (2 * step);
            const float len = std::sqrt(sx * sx + sy * sy + 1);
            const bool usable = std::isfinite(len) && len > 0;
            const std::array<float, 3> n = usable ? std::array<float, 3>{-sx / len, -sy / len, 1 / len} : std::array<float, 3>{0, 0, 1};
            out.corners[static_cast<std::size_t>(j) * columns + static_cast<std::size_t>(i)] = underwaterNormal(n, drawn.sea - height(i, j));
        }
    }
    return out;
}

float drawnHeight(const Scene::DrawnGround& drawn, float x, float y) {
    const std::uint32_t columns = drawn.columns, rows = drawn.rows;
    if (drawn.steps == 0 || columns < 2 || rows < 2 || drawn.heights.size() != static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows) ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return 0;
    }
    const float u = std::clamp(x * static_cast<float>(drawn.steps), 0.0f, static_cast<float>(columns - 1));
    const float v = std::clamp(y * static_cast<float>(drawn.steps), 0.0f, static_cast<float>(rows - 1));
    const auto i = std::min(static_cast<std::uint32_t>(u), columns - 2), j = std::min(static_cast<std::uint32_t>(v), rows - 2);
    const float fx = u - static_cast<float>(i), fy = v - static_cast<float>(j);
    const auto at = [&](std::uint32_t c, std::uint32_t r) { return drawn.heights[static_cast<std::size_t>(c) * rows + r]; };
    return (at(i, j) * (1 - fx) + at(i + 1, j) * fx) * (1 - fy) + (at(i, j + 1) * (1 - fx) + at(i + 1, j + 1) * fx) * fy;
}

std::array<float, 3> GroundNormals::at(float x, float y) const {
    if (width <= 0 || height <= 0 || steps <= 0 ||
        corners.size() != static_cast<std::size_t>(width * steps + 1) * static_cast<std::size_t>(height * steps + 1) || !std::isfinite(x) ||
        !std::isfinite(y)) {
        return {0, 0, 1};
    }
    x *= static_cast<float>(steps);
    y *= static_cast<float>(steps);
    const int across = width * steps, down = height * steps;
    const float tx = std::clamp(std::floor(x), 0.0f, static_cast<float>(across - 1)), ty = std::clamp(std::floor(y), 0.0f, static_cast<float>(down - 1));
    const float u = std::clamp(x - tx, 0.0f, 1.0f), v = std::clamp(y - ty, 0.0f, 1.0f);
    const auto at = [&](int cx, int cy) { return corners[static_cast<std::size_t>(cy) * static_cast<std::size_t>(across + 1) + static_cast<std::size_t>(cx)]; };
    const int ix = static_cast<int>(tx), iy = static_cast<int>(ty);
    const auto a = at(ix, iy), b = at(ix + 1, iy), c = at(ix, iy + 1), d = at(ix + 1, iy + 1);
    std::array<float, 3> n{};
    for (std::size_t k = 0; k < 3; ++k) {
        n[k] = a[k] * (1 - u) * (1 - v) + b[k] * u * (1 - v) + c[k] * (1 - u) * v + d[k] * u * v;
    }
    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return len > 0 && std::isfinite(len) ? std::array<float, 3>{n[0] / len, n[1] / len, n[2] / len} : std::array<float, 3>{0, 0, 1};
}

// Writes the lamps' and windows' share of the ground's light around the lot: the lit ground less the
// unlit, in the light maps' scale and texel for texel with them. The lot's own grid ends at its edge,
// so its light map holds the edge's light flat there. Past the edge the fade is scaled to start from
// the lot's own light at the nearest edge texel, so the skirt meets the lot without a step. The alpha
// is how much of the sun reaches each texel under the buildings' shadow, all of it without one.
void fillSkirtLamps(Image& target, const lotlighting::Result& light, const Sunlight* sunlight) {
    const int ground = -light.lowest;
    if (ground < 0 || static_cast<std::size_t>(ground) >= light.floors.size()) {
        return;
    }
    const auto lot = lightmaptexels::floorTexels(light.floors[static_cast<std::size_t>(ground)], {0, 0, 0, 255});
    const auto lit = lightmaptexels::floorTexels(light.around, {0, 0, 0, 255});
    const auto unlit = lightmaptexels::floorTexels(light.aroundUnlit, {0, 0, 0, 255});
    if (lot.width <= 0 || lot.height <= 0 || lit.width != unlit.width || lit.height != unlit.height || lit.width != static_cast<int>(target.width) ||
        lit.height != static_cast<int>(target.height) || lit.width < lot.width || lit.height < lot.height) {
        return;
    }
    // Where the lot's texels start in the image: the margin, as many texels on each side.
    const int x0 = (lit.width - lot.width) / 2, y0 = (lit.height - lot.height) / 2;
    const auto share = [](std::uint8_t a, std::uint8_t b) { return std::max(0, a - b); };
    const lotshadow::Grid* shadow = sunlight && sunlight->around && sunlight->around->width == lit.width && sunlight->around->height == lit.height &&
                                            sunlight->around->shadow.size() == lit.texels.size() && sunlight->around->ground.size() == lit.texels.size()
                                        ? sunlight->around
                                        : nullptr;
    for (int y = 0; y < lit.height; ++y) {
        for (int x = 0; x < lit.width; ++x) {
            // The ground beyond the image reads its outermost texels, so light or shadow there would
            // run on across the whole neighborhood.
            if (x == 0 || y == 0 || x == lit.width - 1 || y == lit.height - 1) {
                put(target, static_cast<std::size_t>(x), static_cast<std::size_t>(y), {0, 0, 0, 255});
                continue;
            }
            const int lx = std::clamp(x - x0, 0, lot.width - 1), ly = std::clamp(y - y0, 0, lot.height - 1);
            const bool inside = lx == x - x0 && ly == y - y0;
            const auto* at = lit.at(x, y);
            const auto* off = unlit.at(x, y);
            const auto* edge = lit.at(lx + x0, ly + y0);
            const auto* edgeOff = unlit.at(lx + x0, ly + y0);
            const auto* own = lot.at(lx, ly);
            const auto channel = [](const walllight::Pixel& p, std::size_t c) { return c == 0 ? p.r : c == 1 ? p.g : p.b; };
            std::array<std::uint8_t, 3> out{};
            for (std::size_t c = 0; c < 3; ++c) {
                const int ownShare = share(channel(*own, c), channel(*edgeOff, c));
                if (inside) {
                    out[c] = static_cast<std::uint8_t>(ownShare);
                    continue;
                }
                const int here = share(channel(*at, c), channel(*off, c)), atEdge = share(channel(*edge, c), channel(*edgeOff, c));
                const int scaled = atEdge > 0 ? here * ownShare / atEdge : here;
                out[c] = static_cast<std::uint8_t>(std::clamp(scaled, 0, 255));
            }
            std::uint8_t sun = 255;
            if (shadow) {
                // The shadow grid's rows run as the light map's texels do, 8 a tile.
                const std::size_t s = static_cast<std::size_t>(y) * static_cast<std::size_t>(lit.width) + static_cast<std::size_t>(x);
                const float visible = lotshadow::sunVisible(shadow->shadow[s] - shadow->ground[s], sunlight->zone);
                sun = static_cast<std::uint8_t>(std::clamp(std::lround(255.0f * visible), 0L, 255L));
            }
            put(target, static_cast<std::size_t>(x), static_cast<std::size_t>(y), {out[0], out[1], out[2], sun});
        }
    }
}

std::array<float, 3> sunLight(const lightmaptexels::Outdoor& outdoor) {
    std::array<float, 3> out{};
    if (!outdoor.lights.empty()) {
        // The skylight gives way to a light by its strength, as outdoorAdd has it.
        const auto& sun = outdoor.lights.front();
        for (std::size_t k = 0; k < 3; ++k) {
            out[k] = (sun.color[k] - outdoor.skylight[k]) * sun.strength * 0.5f * outdoor.strength;
        }
    }
    return out;
}

void fill(Scene& scene, const lotlighting::Result& light, const lotlighting::Settings& settings, const Sunlight* sunlight) {
    if (!scene.lightMaps) {
        return;
    }
    const auto& maps = *scene.lightMaps;
    auto image = [&](int index) -> Image* {
        return index >= 0 && static_cast<std::size_t>(index) < scene.images.size() ? &scene.images[static_cast<std::size_t>(index)] : nullptr;
    };
    if (Image* skirt = image(maps.skirtLamps)) {
        fillSkirtLamps(*skirt, light, sunlight);
    }
    auto roomAdd = [&](std::int16_t room) {
        const auto it = light.rooms.find(room);
        return room <= 0 || it == light.rooms.end() ? walllight::Pixel{} : lightmaptexels::roomAdd(settings.unlit.color, it->second.unlitShare);
    };

    const bool apart = sunlight && sunlight->shadow && sunlight->lot && sunlight->apart;
    // Floors, level by level (`level` counts from the ground storey).
    for (std::size_t i = 0; i < light.floors.size(); ++i) {
        const int level = light.lowest + static_cast<int>(i);
        const int m = level - maps.lowest;
        if (m < 0 || static_cast<std::size_t>(m) >= maps.floors.size()) {
            continue;
        }
        Image* target = image(maps.floors[static_cast<std::size_t>(m)]);
        const auto& grid = light.floors[i];
        auto texels = lightmaptexels::floorTexels(grid, {128, 128, 128, 255});
        if (!target || texels.width != static_cast<int>(target->width) || texels.height != static_cast<int>(target->height)) {
            continue;
        }
        std::vector<std::uint16_t> lamps(texels.texels.size());
        lightmaptexels::FloorImage unlit{texels.width, texels.height, std::vector<walllight::Pixel>(texels.texels.size())};
        const auto inside = walllight::pack(grid.insideAmbient);
        lightmaptexels::addRoomLight(unlit, grid, [&](std::int16_t room) { return room > 0 ? inside : walllight::Pixel{}; });
        for (std::size_t t = 0; t < lamps.size(); ++t) {
            lamps[t] = lampPart(texels.texels[t], unlit.texels[t]);
        }
        lightmaptexels::addRoomLight(texels, grid, roomAdd);
        // As the game: the incidence map from the light before the sunlight outdoors is added.
        Image before;
        if (static_cast<std::size_t>(m) < maps.floorIncidence.size()) {
            before = {target->width, target->height, std::vector<std::uint8_t>(target->rgba.size())};
            for (int y = 0; y < texels.height; ++y) {
                for (int x = 0; x < texels.width; ++x) {
                    put(before, static_cast<std::size_t>(x), static_cast<std::size_t>(y), *texels.at(x, y));
                }
            }
        }
        lightmaptexels::OutdoorAt at;
        if (sunlight && sunlight->shadow && sunlight->lot) {
            at = [&, level](int tx, int ty, int i, int k) {
                auto texel = floorTexel(*sunlight, level, tx, ty, i, k);
                if (apart) {
                    texel.alpha = facingSun(settings.outdoor, texel.normal);
                }
                return texel;
            };
        }
        if (apart) {
            for (auto& t : texels.texels) {
                t.a = 0;
            }
        }
        lightmaptexels::addOutdoorLight(texels, grid, settings.outdoor, at);
        for (int y = 0; y < texels.height; ++y) {
            for (int x = 0; x < texels.width; ++x) {
                put(*target, static_cast<std::size_t>(x), static_cast<std::size_t>(y), *texels.at(x, y));
            }
        }
        if (!before.rgba.empty()) {
            putIncidence(image(maps.floorIncidence[static_cast<std::size_t>(m)]), before, settings, settings.incidenceHeightClamp, lamps, *target);
        }
    }

    // Wall faces, each into its rect, the bottom of the wall at the rect's bottom.
    Image* walls = image(maps.walls);
    if (!walls) {
        return;
    }
    Image before = *walls;  // the wall light before the sunlight outdoors, for the incidence map
    std::vector<std::uint16_t> lamps(static_cast<std::size_t>(walls->width) * walls->height, kNoFace);
    const auto keepLamps = [&](const LightMaps::Rect& r, lightmaptexels::Size size, std::span<const walllight::Pixel> texels, const walllight::Pixel& unlit) {
        for (int row = 0; row < size.height; ++row) {
            for (int x = 0; x < size.width; ++x) {
                const std::size_t across = static_cast<std::size_t>(r.x0 + x), down = static_cast<std::size_t>(r.y1 - 1 - row);
                if (across < walls->width && down < walls->height) {
                    lamps[down * walls->width + across] = lampPart(texels[static_cast<std::size_t>(row * size.width + x)], unlit);
                }
            }
        }
    };
    const auto halved = [](const std::array<float, 3>& c) { return walllight::pack({c[0] * 0.5f, c[1] * 0.5f, c[2] * 0.5f}); };
    if (apart) {
        for (std::size_t i = 3; i < walls->rgba.size(); i += 4) {
            walls->rgba[i] = 0;
        }
    }
    for (const auto& run : light.walls.runs) {
        for (const auto& seg : run.segments) {
            const std::array<int, 5> key{run.level, static_cast<int>(std::lround(seg.x0)), static_cast<int>(std::lround(seg.y0)),
                                         static_cast<int>(std::lround(seg.x1)), static_cast<int>(std::lround(seg.y1))};
            const auto rect = maps.wallRects.find(key);
            if (rect == maps.wallRects.end()) continue;
            const auto& r = rect->second;
            const lightmaptexels::Size size{r.x1 - r.x0, r.y1 - r.y0};
            const auto& ambient = run.room == 0 ? light.walls.outsideAmbient : std::array<float, 3>{0, 0, 0};
            const auto attic = maps.atticFaces.find(key);
            const std::optional<int> metres = attic != maps.atticFaces.end() ? std::optional(attic->second) : std::nullopt;
            const bool inAttic = metres && run.room != 0;
            auto texels = lightmaptexels::panelTexels(seg.texels, size, ambient, 0.5f, inAttic, light.walls.falloffScale, true);
            if (texels.size() != static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height)) continue;
            // A foundation's side goes on with the light at the foot of the wall on it. The outer side of a
            // half wall takes no lamp light, so none shows under it either.
            const bool above = seg.up.run >= 0 && static_cast<std::size_t>(seg.up.run) < light.walls.runs.size() && seg.up.segment >= 0 &&
                               static_cast<std::size_t>(seg.up.segment) < light.walls.runs[static_cast<std::size_t>(seg.up.run)].segments.size();
            if (light.walls.pastStoreys && above && run.room == 0 && !metres && size.height < 3 * size.width) {
                const auto& over = light.walls.runs[static_cast<std::size_t>(seg.up.run)];
                const auto foot = lightmaptexels::panelTexels(over.segments[static_cast<std::size_t>(seg.up.segment)].texels, {size.width, 3 * size.width},
                                                              ambient, 0.5f, false, light.walls.falloffScale, true);
                for (std::size_t t = 0; over.room == 0 && t < texels.size() && foot.size() >= static_cast<std::size_t>(size.width); ++t) {
                    const auto& from = foot[t % static_cast<std::size_t>(size.width)];
                    texels[t] = {std::max(texels[t].b, from.b), std::max(texels[t].g, from.g), std::max(texels[t].r, from.r), texels[t].a};
                }
            }
            const std::array<int, 5> onTop{key[0] + 1, key[1], key[2], key[3], key[4]};
            if (light.walls.pastStoreys && run.room == 0 && !metres && size.height < 3 * size.width &&
                std::find(maps.outdoorFaces.begin(), maps.outdoorFaces.end(), onTop) != maps.outdoorFaces.end()) {
                for (auto& t : texels) {
                    t = {0, 0, 0, t.a};
                }
            }
            keepLamps(r, size, texels, run.room == 0 ? walllight::Pixel{} : halved(light.walls.insideAmbient));
            auto keep = [&] {
                for (int row = 0; row < size.height; ++row) {
                    for (int x = 0; x < size.width; ++x) {
                        put(before, static_cast<std::size_t>(r.x0 + x), static_cast<std::size_t>(r.y1 - 1 - row),
                            texels[static_cast<std::size_t>(row * size.width + x)]);
                    }
                }
            };
            if (run.room > 0) {
                lightmaptexels::addRoomLight(texels, roomAdd(run.room));
            }
            keep();
            if (apart) {
                for (auto& t : texels) {
                    t.a = 0;
                }
            }
            // The sun and the sky light the faces outdoors, and in an attic the part above a storey's height.
            const int litFrom = run.room > 0 ? 3 * size.width : 0;
            if (run.room == 0 || (inAttic && size.height > litFrom)) {
                const lightmaptexels::Size lit{size.width, size.height - litFrom};
                const auto part = std::span(texels).subspan(static_cast<std::size_t>(litFrom) * static_cast<std::size_t>(size.width));
                const float dx = seg.x1 - seg.x0, dy = seg.y1 - seg.y0, len = std::sqrt(dx * dx + dy * dy);
                if (len > 0) {
                    const std::array<float, 3> n{dy / len, -dx / len, 0};
                    const auto& sunDir = settings.outdoor.lights.empty() ? std::array<float, 3>{0, 0, 1} : settings.outdoor.lights.front().direction;
                    if (!apart && sunlight && sunlight->shadow && sunlight->lot && n[0] * sunDir[0] + n[1] * sunDir[1] > 0) {
                        shadeWall(part, lit, *sunlight, settings.outdoor, run.level, seg, n, metres);
                    } else {
                        lightmaptexels::addRoomLight(part, lightmaptexels::outdoorAdd(settings.outdoor, n));
                        for (auto& t : part) {
                            t.a = apart ? std::max<std::uint8_t>(facingSun(settings.outdoor, n), 1) : t.a;
                        }
                    }
                }
            }
            for (int row = 0; row < size.height; ++row) {
                for (int x = 0; x < size.width; ++x) {
                    put(*walls, static_cast<std::size_t>(r.x0 + x), static_cast<std::size_t>(r.y1 - 1 - row),
                        texels[static_cast<std::size_t>(row * size.width + x)]);
                }
            }
        }
    }
    // The lamps' light on half walls outdoors, which the original leaves out.
    std::map<std::array<int, 5>, std::vector<walllight::Pixel>> lampsOutdoors;
    // A half wall's face looking into a room takes the foot of an ordinary wall face's light there.
    for (const auto& run : light.halfWalls.runs) {
        for (const auto& seg : run.segments) {
            const std::array<int, 5> key{run.level, static_cast<int>(std::lround(seg.x0)), static_cast<int>(std::lround(seg.y0)),
                                         static_cast<int>(std::lround(seg.x1)), static_cast<int>(std::lround(seg.y1))};
            const auto rect = maps.wallRects.find(key);
            if (rect == maps.wallRects.end()) continue;
            const auto& r = rect->second;
            const lightmaptexels::Size size{r.x1 - r.x0, r.y1 - r.y0};
            if (run.room <= 0) {
                if (run.room == 0 && objectlights::lightsByType()) {
                    lampsOutdoors[key] = lightmaptexels::panelTexels(seg.texels, size, light.halfWalls.outsideAmbient, 0.5f, false,
                                                                    light.halfWalls.falloffScale, true);
                }
                continue;
            }
            auto texels = lightmaptexels::panelTexels(seg.texels, size, {0, 0, 0}, 0.5f, false, light.halfWalls.falloffScale, true);
            if (texels.size() != static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height)) continue;
            keepLamps(r, size, texels, halved(light.halfWalls.insideAmbient));
            lightmaptexels::addRoomLight(texels, roomAdd(run.room));
            if (apart) {
                for (auto& t : texels) {
                    t.a = 0;
                }
            }
            for (int row = 0; row < size.height; ++row) {
                for (int x = 0; x < size.width; ++x) {
                    put(*walls, static_cast<std::size_t>(r.x0 + x), static_cast<std::size_t>(r.y1 - 1 - row),
                        texels[static_cast<std::size_t>(row * size.width + x)]);
                }
            }
        }
    }
    for (const auto& key : maps.outdoorFaces) {
        const auto rect = maps.wallRects.find(key);
        const float dx = static_cast<float>(key[3] - key[1]), dy = static_cast<float>(key[4] - key[2]);
        const float len = std::sqrt(dx * dx + dy * dy);
        if (rect == maps.wallRects.end() || len <= 0) continue;
        // Outdoors where the half tile in front of the face's middle is (a quarter tile out).
        const float nx = dy / len, ny = -dx / len;
        const float px = (key[1] + key[3]) / 2.0f + nx / 4, py = (key[2] + key[4]) / 2.0f + ny / 4;
        const int level = key[0] - light.lowest;
        if (level < 0 || static_cast<std::size_t>(level) >= light.floors.size()) continue;
        const auto* cell = light.floors[static_cast<std::size_t>(level)].at(static_cast<int>(std::floor(2 * px)), static_cast<int>(std::floor(2 * py)));
        if (cell == nullptr || !cell->halves[0].outside) continue;
        auto add = lightmaptexels::outdoorAdd(settings.outdoor, {nx, ny, 0});
        add.a = apart ? std::max<std::uint8_t>(facingSun(settings.outdoor, {nx, ny, 0}), 1) : 255;
        const auto& r = rect->second;
        const auto& grid = light.floors[static_cast<std::size_t>(level)];
        const std::size_t tile = static_cast<std::size_t>(std::floor(py)) * static_cast<std::size_t>(grid.width) + static_cast<std::size_t>(std::floor(px));
        // Only the side with a floor before it, as light creeps round the ends of the wall to the other.
        const bool onFloor = tile < grid.tiles.size() && grid.tiles[tile].floor;
        if (const auto lit = lampsOutdoors.find(key); onFloor && lit != lampsOutdoors.end()) {
            const lightmaptexels::Size size{r.x1 - r.x0, r.y1 - r.y0};
            auto& texels = lit->second;
            if (texels.size() == static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height)) {
                keepLamps(r, size, texels, {});
                lightmaptexels::addRoomLight(texels, add);
                for (std::size_t t = 0; t < texels.size(); ++t) {
                    texels[t].a = add.a;
                    put(*walls, static_cast<std::size_t>(r.x0) + t % static_cast<std::size_t>(size.width),
                        static_cast<std::size_t>(r.y1 - 1) - t / static_cast<std::size_t>(size.width), texels[t]);
                }
                continue;
            }
        }
        for (int y = r.y0; y < r.y1; ++y) {
            for (int x = r.x0; x < r.x1; ++x) {
                put(*walls, static_cast<std::size_t>(x), static_cast<std::size_t>(y), add);
                const std::size_t across = static_cast<std::size_t>(x), down = static_cast<std::size_t>(y);
                if (across < walls->width && down < walls->height) {
                    lamps[down * walls->width + across] = 0;
                }
            }
        }
    }
    // The incidence map below keeps the light as it was, as in the game.
    blendCurvedCorners(maps, *walls);
    lightCurvedWalls(maps, *walls);
    lightCurvedWalls(maps, before);
    // Walls take 0.8 for the height clamp.
    putIncidence(image(maps.wallIncidence), before, settings, 0.8f, lamps, *walls);
}

void blendCurvedCorners(const LightMaps& maps, Image& walls) {
    const auto inside = [&](const LightMaps::Rect& r) {
        return r.x0 >= 0 && r.y0 >= 0 && r.x1 > r.x0 && r.y1 > r.y0 && r.x1 <= static_cast<int>(walls.width) && r.y1 <= static_cast<int>(walls.height);
    };
    for (const auto& curved : maps.curvedWalls) {
        std::array<LightMaps::Rect, 4> faces;
        bool whole = true;
        for (std::size_t k = 0; k < faces.size(); ++k) {
            const auto at = maps.wallRects.find(curved.faces[k]);
            whole = whole && at != maps.wallRects.end() && inside(at->second);
            if (whole) faces[k] = at->second;
            whole = whole && faces[k].y1 - faces[k].y0 == faces[0].y1 - faces[0].y0;
        }
        if (!whole) {
            continue;
        }
        const auto texel = [&](const LightMaps::Rect& r, int x, int row) {
            return &walls.rgba[(static_cast<std::size_t>(r.y0 + row) * walls.width + static_cast<std::size_t>(r.x0 + x)) * 4];
        };
        for (int row = 0; row < faces[0].y1 - faces[0].y0; ++row) {
            const auto* from = texel(faces[0], faces[0].x1 - faces[0].x0 - 1, row);
            const auto* to = texel(faces[3], 0, row);
            for (const int half : {0, 1}) {
                const auto& face = faces[static_cast<std::size_t>(half + 1)];
                const int width = face.x1 - face.x0;
                const double step = 1.0 / (2 * width - 1);
                for (int x = 0; x < width; ++x) {
                    const double part = (x + half * width) * step;
                    for (std::size_t c = 0; c < 4; ++c) {
                        const float a = static_cast<float>(from[c]) / 255, b = static_cast<float>(to[c]) / 255;
                        // The game turns a light of 1 into 256 steps here, not 255.
                        texel(face, x, row)[c] = static_cast<std::uint8_t>(std::min(255L, std::lrint((a + (b - a) * part) * 256)));
                    }
                }
            }
        }
    }
}

void addSkirtLamps(Scene& scene) {
    if (!scene.lightMaps || scene.lightMaps->skirtLamps >= 0) {
        return;
    }
    auto& maps = *scene.lightMaps;
    const int ground = -maps.lowest;
    if (ground < 0 || static_cast<std::size_t>(ground) >= maps.floors.size()) {
        return;
    }
    const int index = maps.floors[static_cast<std::size_t>(ground)];
    if (index < 0 || static_cast<std::size_t>(index) >= scene.images.size()) {
        return;
    }
    // The floor light maps hold 8 texels a tile.
    const int width = static_cast<int>(scene.images[static_cast<std::size_t>(index)].width / 8);
    const int height = static_cast<int>(scene.images[static_cast<std::size_t>(index)].height / 8);
    const int margin = lotlighting::aroundMargin(width, height);
    if (margin <= 0) {
        return;
    }
    Image lamps;
    lamps.width = static_cast<std::uint32_t>(8 * (width + 2 * margin));
    lamps.height = static_cast<std::uint32_t>(8 * (height + 2 * margin));
    lamps.rgba.assign(static_cast<std::size_t>(lamps.width) * lamps.height * 4, 0);
    maps.skirtLamps = static_cast<int>(scene.images.size());
    maps.skirtMargin = margin;
    scene.images.push_back(std::move(lamps));
}

void linkSkirtLamps(Scene& scene, const Transform& place) {
    if (!scene.lightMaps || scene.lightMaps->skirtLamps < 0 || static_cast<std::size_t>(scene.lightMaps->skirtLamps) >= scene.images.size()) {
        return;
    }
    const auto& maps = *scene.lightMaps;
    const auto& image = scene.images[static_cast<std::size_t>(maps.skirtLamps)];
    if (image.width == 0 || image.height == 0) {
        return;
    }
    // From the scene to the lot (tiles), moved by the margin and scaled to the image.
    const float margin = static_cast<float>(maps.skirtMargin);
    const Transform toLot = place.rigidInverse();
    const std::array<float, 2> scale{8.0f / static_cast<float>(image.width), 8.0f / static_cast<float>(image.height)};
    std::array<std::array<float, 4>, 2> rows{};
    for (std::size_t r = 0; r < 2; ++r) {
        for (std::size_t c = 0; c < 4; ++c) {
            rows[r][c] = toLot.m[r * 4 + c] * scale[r];
        }
        rows[r][3] += margin * scale[r];
    }
    for (auto& instance : scene.instances) {
        if (instance.part != Part::Skirt || instance.name == "lot skirt sea") {
            continue;
        }
        instance.lightMap = maps.skirtLamps;
        instance.skirtLampMap = rows;
        // As the lot's terrain takes its light map: times twice the material's diffuse (half its
        // skirt ambient), the ground's 0.9 and the roads' 1.
        instance.skirtLampGain = instance.skirtAmbient / 2;
    }
}

} // namespace ts2::scene::lotlightmaps
