#include "scene/lot_shadow.hpp"

#include "diag/log.hpp"
#include "scene/lot_parts.hpp"
#include "scene/neighborhood_lighting.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ts2::scene::lotshadow {

namespace {

constexpr float kNone = -1000.0f;
constexpr float kStorey = 3.0f;
constexpr int kMaxTiles = 256;

} // namespace

float Grid::shadowAt(float x, float y) const {
    if (!std::isfinite(x) || !std::isfinite(y)) return kNone;
    const auto ix = static_cast<long long>(std::floor((static_cast<double>(x) + 0.001) * kSamplesPerTile));
    const auto iy = static_cast<long long>(std::floor((static_cast<double>(y) + 0.001) * kSamplesPerTile));
    if (ix < 0 || iy < 0 || ix >= width || iy >= height) return kNone;
    return shadow[static_cast<std::size_t>(iy * width + ix)];
}

float Grid::groundAt(int x, int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return kNone;
    return ground[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
}

float elevation(const Inputs& in, float x, float y, int level) {
    if (!in.corner || in.levels <= 0 || !(std::abs(x) < 1e6f && std::abs(y) < 1e6f)) return 0;
    if (level < 0) return elevation(in, x, y, 0) + kStorey * static_cast<float>(level);
    if (level >= in.levels) return elevation(in, x, y, in.levels - 1) + kStorey * static_cast<float>(level - in.levels + 1);
    return cornersOf(in, static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), level).at(x, y);
}

Corners cornersOf(const Inputs& in, int x, int y, int level) {
    if (!in.corner) return {};
    return {in.corner(x, y, level), in.corner(x + 1, y, level), in.corner(x, y + 1, level), in.corner(x + 1, y + 1, level)};
}

float Corners::at(float x, float y) const {
    return between(x - std::floor(x), y - std::floor(y));
}

float Corners::between(float fx, float fy) const {
    const float a = x0y0 * (1 - fx) + x1y0 * fx;
    const float b = x0y1 * (1 - fx) + x1y1 * fx;
    return a * (1 - fy) + b * fy;
}

float sunVisible(float depth, float zone) {
    if (!(depth > 0)) return 1;
    return std::max(1.0f - depth * zone, 0.0f);
}

std::vector<std::array<float, 3>> ceilings(const Inputs& in, const std::function<std::int16_t(int level, float x, float y)>& roomAt,
                                           const std::function<bool(int x, int y)>& open) {
    std::vector<std::array<float, 3>> out;
    constexpr int kMaxSide = 256;
    if (!roomAt || in.width <= 0 || in.height <= 0 || in.width > kMaxSide || in.height > kMaxSide) {
        return out;
    }
    // Under the floor above, so the outer walls standing on it stay clear of it.
    constexpr float kBelow = 0.05f;
    constexpr float kQuarterMiddle = 1.0f / 3;
    for (int level = 0; level < in.levels; ++level) {
        for (int y = 0; y < in.height; ++y) {
            for (int x = 0; x < in.width; ++x) {
                const float fx = static_cast<float>(x), fy = static_cast<float>(y);
                std::optional<Corners> top;
                constexpr std::array<std::array<float, 2>, 4> kCorners{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
                constexpr std::array<std::array<float, 2>, 4> kOut{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
                for (std::size_t q = 0; q < 4; ++q) {
                    const float px = fx + 0.5f + kOut[q][0] * kQuarterMiddle, py = fy + 0.5f + kOut[q][1] * kQuarterMiddle;
                    if (roomAt(level, px, py) <= 0 || roomAt(level + 1, px, py) > 0 || (open && open(x, y))) {
                        continue;
                    }
                    if (!top) {
                        top = cornersOf(in, x, y, level + 1);
                    }
                    for (const auto& at : {kCorners[q], kCorners[(q + 1) % 4], std::array<float, 2>{0.5f, 0.5f}}) {
                        out.push_back({fx + at[0], fy + at[1], top->between(at[0], at[1]) - kBelow});
                    }
                }
            }
        }
    }
    return out;
}

Inputs around(const Inputs& in, int margin) {
    Inputs out;
    if (margin <= 0 || !in.corner || in.width <= 0 || in.height <= 0 || in.width > kMaxTiles || in.height > kMaxTiles) {
        return out;
    }
    const int w = in.width, h = in.height;
    out.width = w + 2 * margin;
    out.height = h + 2 * margin;
    out.levels = in.levels;
    out.corner = [corner = in.corner, margin, w, h](int x, int y, int level) {
        return corner(std::clamp(x - margin, 0, w), std::clamp(y - margin, 0, h), level);
    };
    if (in.floorAt) {
        out.floorAt = [floorAt = in.floorAt, margin, w, h](int x, int y, int level, int quarter) {
            x -= margin;
            y -= margin;
            return x >= 0 && y >= 0 && x < w && y < h && floorAt(x, y, level, quarter);
        };
    }
    out.roofs = in.roofs;
    out.roofShift = in.roofShift + static_cast<float>(margin);
    out.awnings = in.awnings;
    for (auto& awning : out.awnings) {
        awning.x += margin;
        awning.y += margin;
    }
    out.walls = in.walls;
    for (auto& wall : out.walls) {
        wall.x0 += margin;
        wall.y0 += margin;
        wall.x1 += margin;
        wall.y1 += margin;
    }
    if (in.drawnGround) {
        const float m = static_cast<float>(margin), fw = static_cast<float>(w), fh = static_cast<float>(h);
        out.drawnGround = [drawn = in.drawnGround, m, fw, fh](float x, float y) {
            return drawn(std::clamp(x - m, 0.0f, fw), std::clamp(y - m, 0.0f, fh));
        };
    }
    return out;
}

Grid build(const Inputs& in, const std::array<float, 3>& sun) {
    Grid g = heights(in, sun);
    sweep(g, sun);
    return g;
}

void sweep(Grid& g, const std::array<float, 3>& sun) {
    if (g.width > 0 && g.height > 0) {
        g.shadow = sunShadow(g.heights, static_cast<std::uint32_t>(g.width), static_cast<std::uint32_t>(g.height), sun, kCell);
    }
}

constexpr float kStandsOnGround = 0.01f;

void addCasters(Grid& g, int margin, const std::vector<Caster>& casters) {
    const int edge = margin * kSamplesPerTile;
    if (margin <= 0 || g.width <= 2 * edge || g.height <= 2 * edge ||
        g.heights.size() != static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height) || g.ground.size() != g.heights.size()) {
        return;
    }
    for (const Caster& caster : casters) {
        if (!caster.grid) continue;
        const Grid& from = *caster.grid;
        // Only a grid no larger than a lot may be, with all its samples.
        const std::size_t samples = static_cast<std::size_t>(std::max(from.width, 0)) * static_cast<std::size_t>(std::max(from.height, 0));
        if (from.width <= 0 || from.height <= 0 || from.width > kMaxTiles * kSamplesPerTile || from.height > kMaxTiles * kSamplesPerTile ||
            from.heights.size() != samples || from.ground.size() != samples) {
            continue;
        }
        const auto& m = caster.place;
        if (!std::all_of(m.begin(), m.end(), [](float v) { return std::isfinite(v) && std::abs(v) < 1e6f; })) continue;
        for (int r = 0; r < from.height; ++r) {
            for (int c = 0; c < from.width; ++c) {
                const float x = (static_cast<float>(c) + 0.5f) * kCell, y = (static_cast<float>(r) + 0.5f) * kCell;
                const int tc = static_cast<int>(std::floor((m[0] * x + m[1] * y + m[3]) * kSamplesPerTile)) + edge;
                const int tr = static_cast<int>(std::floor((m[4] * x + m[5] * y + m[7]) * kSamplesPerTile)) + edge;
                if (tc < 0 || tr < 0 || tc >= g.width || tr >= g.height) continue;
                if (tc >= edge && tr >= edge && tc < g.width - edge && tr < g.height - edge) continue;
                const std::size_t s = static_cast<std::size_t>(r) * static_cast<std::size_t>(from.width) + static_cast<std::size_t>(c);
                if (!(from.heights[s] > kNone) || !(from.ground[s] > kNone)) continue;
                // Bare ground stays out. The ground around the lot is its own edge carried out flat, so
                // a higher lot's ground would cast a hard line of shadow along that lot's edge.
                if (!(from.heights[s] > from.ground[s] + kStandsOnGround)) continue;
                const std::size_t t = static_cast<std::size_t>(tr) * static_cast<std::size_t>(g.width) + static_cast<std::size_t>(tc);
                g.heights[t] = from.heights[s] + m[11];
                g.ground[t] = from.ground[s] + m[11];
            }
        }
    }
}

Grid inner(const Grid& g, int margin, int keep) {
    Grid out;
    const int cut = (margin - keep) * kSamplesPerTile;
    if (keep < 0 || cut < 0 || g.width <= 2 * cut || g.height <= 2 * cut) {
        return out;
    }
    out.width = g.width - 2 * cut;
    out.height = g.height - 2 * cut;
    const std::size_t all = static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height);
    const auto part = [&](const std::vector<float>& from) {
        std::vector<float> to;
        if (from.size() != all) return to;
        to.reserve(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
        for (int r = 0; r < out.height; ++r) {
            const auto row = from.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(r + cut) * static_cast<std::size_t>(g.width) + static_cast<std::size_t>(cut));
            to.insert(to.end(), row, row + out.width);
        }
        return to;
    };
    out.heights = part(g.heights);
    out.ground = part(g.ground);
    out.shadow = part(g.shadow);
    return out;
}

Grid heights(const Inputs& in, const std::array<float, 3>& sun) {
    Grid g;
    if (in.width <= 0 || in.height <= 0 || in.width > kMaxTiles || in.height > kMaxTiles || in.levels <= 0 || in.levels > 16 || !in.corner) {
        if (in.width > kMaxTiles || in.height > kMaxTiles || in.levels > 16) {
            diag::warnOnce("lot shadow: a lot larger than 256 tiles or 16 levels casts no shadows");
        }
        return g;
    }
    g.width = in.width * kSamplesPerTile;
    g.height = in.height * kSamplesPerTile;
    const std::size_t n = static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height);
    g.heights.assign(n, kNone);
    g.ground.assign(n, kNone);
    auto at = [&](int c, int r) { return static_cast<std::size_t>(r) * static_cast<std::size_t>(g.width) + static_cast<std::size_t>(c); };

    // Floors: each quarter tile at its topmost floor, the ground below it kept as well.
    for (int ty = 0; ty < in.height; ++ty) {
        for (int tx = 0; tx < in.width; ++tx) {
            const Corners groundCorners = cornersOf(in, tx, ty, 0);
            for (int q = 0; q < 4; ++q) {
                const int triangle = q ^ (q >> 1);
                for (int level = in.levels - 1; level >= 0; --level) {
                    if (level != 0 && !(in.floorAt && in.floorAt(tx, ty, level, q))) continue;
                    const Corners floorCorners = level == 0 ? groundCorners : cornersOf(in, tx, ty, level);
                    for (int r = 0; r < kSamplesPerTile; ++r) {
                        for (int c = 0; c < kSamplesPerTile; ++c) {
                            if (((c + r >= 7 ? 1 : 0) | (c >= r ? 2 : 0)) != triangle) continue;
                            const float px = (static_cast<float>(kSamplesPerTile * tx + c) + 0.5f) * kCell;
                            const float py = (static_cast<float>(kSamplesPerTile * ty + r) + 0.5f) * kCell;
                            const std::size_t s = at(kSamplesPerTile * tx + c, kSamplesPerTile * ty + r);
                            const float groundHere = in.drawnGround ? in.drawnGround(px, py) : groundCorners.at(px, py);
                            g.heights[s] = level == 0 ? groundHere : floorCorners.at(px, py);
                            g.ground[s] = groundHere;
                        }
                    }
                    break;
                }
            }
        }
    }

    // Walls: the top of each, written into the line of samples on its side away from the sun.
    const int W = g.width, H = g.height;
    auto put = [&](int c, int r, float v) {
        if (c >= 0 && r >= 0 && c < W && r < H) g.heights[at(c, r)] = v;
    };
    for (const auto& w : in.walls) {
        if (w.level < 0) continue;
        if (std::max({std::abs(w.x0), std::abs(w.y0), std::abs(w.x1), std::abs(w.y1)}) > kMaxTiles) {
            diag::warnOnce("lot shadow: a wall more than 256 tiles out casts no shadow");
            continue;
        }
        float h0, h1;
        if (w.fence) {
            h0 = in.corner(w.x0, w.y0, w.level) + w.fenceHeight;
            h1 = in.corner(w.x1, w.y1, w.level) + w.fenceHeight;
        } else if (w.level >= in.levels - 1) {
            h0 = in.corner(w.x0, w.y0, w.level) + kStorey;
            h1 = in.corner(w.x1, w.y1, w.level) + kStorey;
        } else {
            h0 = in.corner(w.x0, w.y0, w.level + 1);
            h1 = in.corner(w.x1, w.y1, w.level + 1);
        }
        auto value = [&](double t) { return static_cast<float>((static_cast<double>(h1) - h0) * t + h0); };
        int x0 = w.x0 * kSamplesPerTile, y0 = w.y0 * kSamplesPerTile, x1 = w.x1 * kSamplesPerTile, y1 = w.y1 * kSamplesPerTile;
        if (x0 == x1 && y0 == y1) continue;
        if (x0 == x1) {  // along y
            const double step0 = 1.0 / (y1 - y0);
            double t0 = 0.5 * step0, step = step0;
            if (y1 < y0) {
                t0 = 1.0 - t0;
                std::swap(y0, y1);
            }
            int r0 = y0, r1 = y1;
            if (r0 > 0 && sun[1] >= 0) --r0;
            if (r1 >= H || sun[1] > 0) --r1;
            if (x0 < W && sun[0] <= 0) for (int r = r0; r <= r1; ++r) put(x0, r, value(t0 + (r - r0) * step));
            if (x0 > 0 && sun[0] >= 0) for (int r = r0; r <= r1; ++r) put(x0 - 1, r, value(t0 + (r - r0) * step));
        } else if (y0 == y1) {  // along x
            const double step0 = 1.0 / (x1 - x0);
            double t0 = 0.5 * step0, step = step0;
            if (x1 < x0) {
                t0 = 1.0 - t0;
                std::swap(x0, x1);
            }
            int c0 = x0, c1 = x1;
            if (c0 > 0 && sun[0] >= 0) --c0;
            if (c1 >= W || sun[0] > 0) --c1;
            if (y0 < H && sun[1] <= 0) for (int c = c0; c <= c1; ++c) put(c, y0, value(t0 + (c - c0) * step));
            if (y0 > 0 && sun[1] >= 0) for (int c = c0; c <= c1; ++c) put(c, y0 - 1, value(t0 + (c - c0) * step));
        } else {  // a diagonal
            const double step0 = 1.0 / (x1 - x0);
            double t0 = 0.5 * step0, step = step0;
            if (x1 < x0) {
                t0 = 1.0 - t0;
                std::swap(x0, x1);
                std::swap(y0, y1);
            }
            const int d = y1 > y0 ? 1 : -1;
            const int r0 = y1 > y0 ? y0 : y0 - 1;
            const int count = x1 - x0;
            for (int k = 0; k < count; ++k) put(x0 + k, r0 + k * d, value(t0 + k * step));
            const bool a = d * sun[1] - sun[0] <= 0, b = d * sun[1] - sun[0] >= 0;
            if (b) for (int k = 0; k + 1 < count; ++k) put(x0 + 1 + k, r0 + k * d, value(t0 + k * step));
            if (a) for (int k = 0; k + 1 < count; ++k) put(x0 + k, r0 + (k + 1) * d, value(t0 + k * step));
            if (a && x0 > 0) put(x0 - 1, r0, value(t0));
            if (b && x1 < W) put(x1, r0 + (count - 1) * d, value(1 - t0));
            if (const int r = r0 + count * d; a && r >= 0 && r < H) put(x1 - 1, r, value(1 - t0));
            if (const int r = r0 - d; b && r >= 0 && r < H) put(x0, r, value(t0));
        }
    }

    // Each roof in turn writes its top over the samples of the tiles it stands on, whatever was there,
    // read at the cells' corners. A grid roof covers its saved rectangle, a diagonal one its tiles. A round
    // one covers the rectangle round it (a spire's reaches a tile past the saved one).
    if (in.roofs) {
        const int shift = static_cast<int>(in.roofShift);
        for (const auto& shadowRoof : *in.roofs) {
            if (shadowRoof.diagonal) {
                const auto& roof = *shadowRoof.diagonal;
                for (const auto& [tx, ty] : roof.tiles) {
                    for (int r = (ty + shift) * kSamplesPerTile; r < (ty + shift + 1) * kSamplesPerTile; ++r) {
                        for (int c = (tx + shift) * kSamplesPerTile; c < (tx + shift + 1) * kSamplesPerTile; ++c) {
                            if (c >= 0 && r >= 0 && c < W && r < H) {
                                g.heights[at(c, r)] = roof.height(static_cast<float>(c) * kCell - in.roofShift, static_cast<float>(r) * kCell - in.roofShift);
                            }
                        }
                    }
                }
                continue;
            }
            if (!shadowRoof.grid && !shadowRoof.round) {
                continue;
            }
            const auto rect = shadowRoof.grid ? std::array{shadowRoof.grid->rectMinX, shadowRoof.grid->rectMinY, shadowRoof.grid->rectMaxX, shadowRoof.grid->rectMaxY}
                                              : shadowRoof.round->withoutOverhang();
            const auto heightAt = [&shadowRoof](float x, float y) {
                return shadowRoof.grid ? shadowRoof.grid->heightFrom(x, y, shadowRoof.grid->level) : shadowRoof.round->heightFrom(x, y, shadowRoof.round->level);
            };
            const float x0 = rect[0] + in.roofShift, x1 = rect[2] + in.roofShift;
            const float y0 = rect[1] + in.roofShift, y1 = rect[3] + in.roofShift;
            const float k = static_cast<float>(kSamplesPerTile);
            if (!(std::abs(x0) <= kMaxTiles && std::abs(x1) <= kMaxTiles && std::abs(y0) <= kMaxTiles && std::abs(y1) <= kMaxTiles)) {
                continue;
            }
            const int c0 = std::max(0, static_cast<int>(std::floor(k * x0))), c1 = std::min(W, static_cast<int>(std::ceil(k * x1)));
            const int r0 = std::max(0, static_cast<int>(std::floor(k * y0))), r1 = std::min(H, static_cast<int>(std::ceil(k * y1)));
            for (int r = r0; r < r1; ++r) {
                for (int c = c0; c < c1; ++c) {
                    g.heights[at(c, r)] = heightAt(static_cast<float>(c) * kCell - in.roofShift, static_cast<float>(r) * kCell - in.roofShift);
                }
            }
        }
    }

    // An awning casts from 1 above its storey's floor, over all of its tile and whatever was there.
    constexpr float kAwningHeight = 1;
    for (const auto& awning : in.awnings) {
        if (awning.x < 0 || awning.y < 0 || awning.x >= in.width || awning.y >= in.height) {
            continue;
        }
        const float top = in.corner(awning.x, awning.y, awning.level) + kAwningHeight;
        for (int r = 0; r < kSamplesPerTile; ++r) {
            for (int c = 0; c < kSamplesPerTile; ++c) {
                g.heights[at(awning.x * kSamplesPerTile + c, awning.y * kSamplesPerTile + r)] = top;
            }
        }
    }
    return g;
}

} // namespace ts2::scene::lotshadow
