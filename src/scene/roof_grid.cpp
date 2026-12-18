#include "scene/lot_parts.hpp"

#include "scene/pagoda_heights.hpp"
#include "scene/roof_meeting.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

// Roofs as the game builds them: heights on a grid of points half a tile apart over the roof's rectangle
// and overhang, three layers of it making a slab (shingled top, the edge board's two bands, underside).
// Cells split into two triangles with checkerboard diagonals, and each top triangle shows one of the
// roof texture's 5 x 5 pieces, chosen by what its corners touch: the ridge, the hips (diagonals rising
// from a hipped roof's corners) and other roofs meeting it at the same height. Types 1 to 6 differ only
// in heights and where ridge and hips run, and type 6 leaves its flat top open.

namespace ts2::scene {

namespace {

constexpr float kOverhang = 0.5f;
constexpr float kStep = 0.5f;                                      // grid spacing, in tiles
constexpr std::array<float, 3> kLayerDrop{0.42f, 0.5075f, 0.67f};  // below the eave line, per layer
constexpr float kSlope = 0.1f;                                     // facing threshold on a cell's slope

// The texture is addressed through a table of 10 x 10 points: u and v each run over the cell edges
// 0, 51, 51, 102, ... 255 (in 256ths, two per edge), entry 10 v + u.
std::array<float, 2> texturePoint(int entry) {
    static constexpr std::array<float, 10> edge{0, 51 / 256.f, 51 / 256.f, 102 / 256.f, 102 / 256.f, 153 / 256.f,
                                                153 / 256.f, 204 / 256.f, 204 / 256.f, 255 / 256.f};
    return {edge[static_cast<std::size_t>(entry % 10)], edge[static_cast<std::size_t>(entry / 10)]};
}

// One top triangle's corner flags.
constexpr int kRidge = kCornerRidge, kJunction = kCornerJunction;

// The four triangle kinds: corners (row, column offsets in the cell) in emitted order, the corner
// pair one test looks at, the texture corners used by facing (x down, x up, y down, y up), and
// whether a flat triangle takes its cell's piece (otherwise the plain one).
struct Kind {
    std::array<std::array<int, 2>, 3> corners;
    std::array<int, 2> pair;
    std::array<std::array<int, 3>, 4> texture;
    bool flatTakesCell;
    std::array<std::array<int, 3>, 1> under;
};

const std::array<Kind, 4> kKinds{{
    // Even cells, split along (0,0)-(1,1).
    {{{{0, 0}, {1, 1}, {1, 0}}}, {0, 1}, {{{11, 0, 10}, {0, 11, 1}, {10, 1, 0}, {1, 10, 11}}}, false, {{{0, 9, 90}}}},
    {{{{0, 0}, {0, 1}, {1, 1}}}, {0, 2}, {{{11, 1, 0}, {0, 10, 11}, {10, 11, 1}, {1, 0, 10}}}, false, {{{9, 99, 90}}}},
    // Odd cells, split along (0,1)-(1,0).
    {{{{0, 0}, {0, 1}, {1, 0}}}, {1, 2}, {{{11, 1, 10}, {0, 10, 1}, {10, 11, 0}, {1, 0, 11}}}, true, {{{0, 99, 90}}}},
    {{{{0, 1}, {1, 1}, {1, 0}}}, {0, 2}, {{{1, 0, 10}, {10, 11, 1}, {11, 1, 0}, {0, 10, 11}}}, true, {{{0, 9, 99}}}},
}};

// What a triangle's facing handler may change: its piece and whether the piece is mirrored.
struct Piece {
    int cell = 60;
    bool mirror = false;
};

// The facing handlers come in two forms. The first looks at one corner (and the junction pair).
// The second looks at one corner when one corner meets another roof, at a corner pair when two do.
// ridges: corners on the ridge. joins: corners meeting another roof. pair: the kind's pair both
// meet one. other: how many corners of the cell's other triangle meet one.
void pairHandler(Piece& p, int corner, bool singleMirror, bool pairMirror, int ridges, int joins, bool pair, int other,
                 const std::array<int, 3>& flags) {
    const bool joined = (flags[static_cast<std::size_t>(corner)] & kJunction) != 0;
    if (joins == 2 ? !pair : false) {
        return;
    }
    if (joins != 2 && !pair) {
        if (other == 2 && joined) {
            p.mirror = false;
            p.cell = ridges == 2 ? 6 : 0x2e;
            return;
        }
        if (!joined) {
            return;
        }
        p.mirror = singleMirror;
        p.cell = ridges == 2 ? 0x1a : 0x14;
        return;
    }
    p.mirror = pairMirror;
    p.cell = ridges == 2 ? 0x2a : 0x16;
}

void cornerHandler(Piece& p, int single, int first, int second, bool singleMirror, int ridges, int joins, int other,
                   const std::array<int, 3>& flags) {
    auto joined = [&](int k) { return (flags[static_cast<std::size_t>(k)] & kJunction) != 0; };
    if (joins == 1) {
        if (other == 1 && joined(single)) {
            p.cell = ridges == 1 ? 0x1a : 0x14;
            p.mirror = singleMirror;
        }
    } else if (joins == 2 && joined(first) && joined(second)) {
        p.cell = ridges == 1 ? 6 : 0x2e;
        p.mirror = false;
    }
}

// The handlers of each kind, by facing: x down, x up, y down, y up.
void handle(int kind, int facing, Piece& p, int ridges, int joins, bool pair, int other, const std::array<int, 3>& f) {
    // One row per triangle kind (the four of kKinds: 0 and 1 halve an even cell, 2 and 3 an odd
    // one), one entry per facing. Each entry is {form, a, b, c, d}. Form 0 calls pairHandler with
    // corner a, mirrored when one corner joins another roof if b, when the pair does if c. Form 1
    // calls cornerHandler with single corner a, pair corners b and c, mirrored when one joins if d.
    // Corners are numbered in the order kKinds lists them.
    struct H {
        int form, a, b, c, d;
    };
    static constexpr H table[4][4] = {
        {{1, 0, 0, 2, 1}, {0, 1, 1, 0, 0}, {0, 0, 0, 1, 0}, {1, 1, 1, 2, 0}},
        {{0, 0, 1, 0, 0}, {1, 2, 1, 2, 1}, {1, 0, 0, 1, 0}, {0, 2, 0, 1, 0}},
        {{1, 2, 0, 2, 0}, {0, 1, 0, 1, 0}, {1, 1, 0, 1, 1}, {0, 2, 1, 0, 0}},
        {{0, 2, 0, 1, 0}, {1, 0, 0, 1, 0}, {0, 0, 1, 0, 0}, {1, 2, 1, 2, 1}},
    };
    const H& h = table[kind][facing];
    if (h.form == 0) {
        pairHandler(p, h.a, h.b != 0, h.c != 0, ridges, joins, pair, other, f);
    } else {
        cornerHandler(p, h.a, h.b, h.c, h.d != 0, ridges, joins, other, f);
    }
}

// Triangles with corners on a hip have their own pieces. These are the game's rules as they stand,
// per kind. Flags as above (kHip marks a corner on a hip), the rest as for handle().
constexpr int kHip = kCornerHip;

void oneOnHip(int kind, const std::array<float, 2>& g, Piece& p, int ridges, int joins, bool pair, int other,
              const std::array<int, 3>& flags) {
    auto j = [&](int k) { return (flags[static_cast<std::size_t>(k)] & kJunction) != 0; };
    auto d = [&](int k) { return (flags[static_cast<std::size_t>(k)] & kHip) != 0; };
    const bool xd = g[0] < -kSlope, xu = g[0] > kSlope, yd = g[1] < -kSlope, yu = g[1] > kSlope;
    const int a = ridges ? 0x56 : 0x18, b = ridges ? 0x40 : 0x3e, c = ridges ? 0x2a : 0x28;
    p.cell = ridges ? 0x42 : 2;
    auto set = [&](int cell, int mirror) {
        if (cell >= 0) {
            p.cell = cell;
        }
        if (mirror >= 0) {
            p.mirror = mirror != 0;
        }
    };
    switch (kind) {
    case 0:
        if (yd) {
            if (!d(1)) return set(-1, 0);
            if (pair) return set(c, 1);
            if (joins == 1 && other == 2 && j(0)) return set(a, 1);
            if (joins == 1 && other == 1 && j(0)) return set(b, 1);
            return set(-1, 1);
        }
        if (xd) {
            if (joins == 2) return set(j(0) && j(2) ? a : -1, 0);
            if (joins != 1 || other != 1) return set(-1, 0);
            return set(j(0) ? b : -1, 0);
        }
        if (xu) {
            if (!d(0)) return set(-1, 1);
            if (pair) return set(c, 0);
            if (joins != 1) return set(-1, 0);
            if (j(1) && other == 2) return set(a, 0);
            if (other != 1) return set(-1, 0);
            return set(j(1) ? b : -1, 0);
        }
        if (yu) {
            if (joins == 2 && j(1) && j(2)) return set(a, 1);
            if (joins == 1 && other == 1 && j(1)) set(b, -1);
            return set(-1, 1);
        }
        return;
    case 1:
        if (yd) {
            if (joins == 2 && j(0) && j(1)) return set(a, 1);
            if (joins == 1 && other == 1 && j(0)) set(b, -1);
            return set(-1, 1);
        }
        if (xd) {
            if (pair) return set(c, 0);
            if (joins != 1) return set(-1, 0);
            if (j(0) && other == 2) return set(a, 0);
            if (other == 1 && j(0)) return set(b, 0);
            return set(-1, 0);
        }
        if (xu) {
            if (joins != 2) return set(joins == 1 && other == 1 && j(2) ? b : -1, 0);
            return set(j(1) && j(2) ? a : -1, 0);
        }
        if (!yu) return;
        if (d(0)) {
            if (pair) return set(c, 1);
            if (joins == 1 && other == 2 && j(2)) return set(a, 1);
            if (joins == 1 && other == 1 && j(2)) set(b, -1);
            return set(-1, 1);
        }
        return set(-1, 0);
    case 2:
        if (yd) {
            if (joins == 2) return set(j(0) && j(1) ? a : -1, 0);
            if (joins != 1 || other != 1) return set(-1, 0);
            return set(j(1) ? b : -1, 0);
        }
        if (xd) {
            if (joins == 2 && j(0) && j(2)) return set(a, 1);
            if (joins == 1 && other == 1 && j(2)) set(b, -1);
            return set(-1, 1);
        }
        if (xu) {
            if (!d(2)) {
                if (joins == 1 && other == 1 && (j(1) || j(2))) return set(b, -1);  // keeps its mirroring
                return set(-1, 0);
            }
            if (pair) return set(c, 1);
            if (joins == 1 && other == 2 && j(1)) return set(a, 1);
            if (joins == 1 && other == 1 && j(1)) return set(b, 1);
            return set(-1, 1);
        }
        if (!yu) return;
        if (!d(1)) return set(-1, 1);
        if (pair) return set(c, 0);
        if (joins != 1) return set(-1, 0);
        if (j(2) && other == 2) return set(a, 0);
        if (other != 1) return set(-1, 0);
        return set(j(2) ? b : -1, 0);
    default:
        if (yd) {
            if (pair) return set(c, 0);
            if (joins == 1 && j(0) && other == 2) return set(a, 0);
            if (joins == 1 && other == 1 && j(0)) return set(b, 0);
            return set(-1, 0);
        }
        if (xd) {
            if (!d(0)) return set(-1, 0);
            if (pair) return set(c, 1);
            if (joins == 1 && other == 2 && j(2)) return set(a, 1);
            if (joins == 1 && other == 1 && j(2)) set(b, -1);
            return set(-1, 1);
        }
        if (xu) {
            if (joins == 2 && j(0) && j(1)) return set(a, 1);
            if (joins == 1 && other == 1 && j(0)) set(b, -1);
            return set(-1, 1);
        }
        if (!yu) return;
        if (joins == 2 && j(1) && j(2)) return set(a, 0);
        if (joins == 1 && other == 1 && j(2)) set(b, -1);
        return set(-1, 0);
    }
}

void twoOnHip(int kind, const std::array<float, 2>& g, Piece& p, int joins, const std::array<int, 3>& flags) {
    auto j = [&](int k) { return (flags[static_cast<std::size_t>(k)] & kJunction) != 0; };
    const bool xd = g[0] < -kSlope, xu = g[0] > kSlope, yd = g[1] < -kSlope, yu = g[1] > kSlope;
    p.cell = 0;
    auto set = [&](int cell, bool mirror) {
        p.cell = cell;
        p.mirror = mirror;
    };
    switch (kind) {
    case 0:
        if (xd) {
            if (joins == 1 && j(0)) return set(8, false);
            if (joins == 2 && j(0) && j(2)) return set(0x2c, true);
            return set(0x52, false);
        } else if (yu) {
            if (joins == 2 && j(1) && j(2)) set(0x2c, false);
            else if (joins == 1 && j(1)) set(8, true);
        }
        return;
    case 1:
        if (yd) {
            if (joins == 2 && j(0) && j(1)) set(0x2c, false);
            else if (joins == 1 && j(0)) set(8, true);
        } else if (xu) {
            if (joins == 1 && j(2)) return set(8, false);
            if (joins == 2 && j(1) && j(2)) return set(0x2c, true);
            set(0x52, false);
        }
        return;
    case 2:
        if (yd) {
            if (joins == 1 && j(1)) return set(8, false);
            if (joins == 2 && j(0) && j(1)) return set(0x2c, true);
            return set(0x52, false);
        }
        if (xd) {
            if (joins == 2 && j(0) && j(2)) set(0x2c, false);
            else if (joins == 1 && j(2)) set(8, true);
        }
        return;
    default:
        if (xu) {
            if (joins == 2 && j(0) && j(1)) set(0x2c, false);
            else if (joins == 1 && j(0)) set(8, true);
        } else if (yu) {
            if (joins == 1 && j(2)) return set(8, false);
            if (joins == 2 && j(1) && j(2)) return set(0x2c, true);
            set(0x52, false);
        }
        return;
    }
}

// Which way a cell's triangle faces, from its slope (the downhill direction in grid steps):
// 0 x down, 1 x up, 2 y down, 3 y up, -1 flat.
int facing(const std::array<float, 2>& g) {
    if (g[0] < -kSlope) {
        return 0;
    }
    if (g[0] > kSlope) {
        return 1;
    }
    if (g[1] < -kSlope) {
        return 2;
    }
    if (g[1] > kSlope) {
        return 3;
    }
    return -1;
}

// The face bit other roofs' ridge and hip masks are tested against, from the same slope.
int facingBits(const std::array<float, 2>& g) {
    if (g[0] < -kSlope) {
        return 2;
    }
    if (g[1] < -kSlope) {
        return 8;
    }
    if (g[0] > kSlope) {
        return 1;
    }
    return g[1] > kSlope ? 4 : 0;
}

}  // namespace

bool sensibleRoof(const roofs::Roof& roof) {
    constexpr float kMost = 256, kMostSpan = 128;  // tiles, lots are at most 64 across
    for (const float v : {roof.x0, roof.y0, roof.x1, roof.y1, roof.slope}) {
        if (!std::isfinite(v) || std::abs(v) > kMost) {
            return false;
        }
    }
    return std::abs(roof.x1 - roof.x0) <= kMostSpan && std::abs(roof.y1 - roof.y0) <= kMostSpan;
}

std::uint32_t unusedRoofId(const std::vector<roofs::Roof>& roofs) {
    std::uint32_t highest = 0;
    for (const auto& r : roofs) {
        highest = std::max(highest, r.id);
    }
    if (highest != std::numeric_limits<std::uint32_t>::max()) {
        return highest + 1;
    }
    std::uint32_t id = 1;
    while (std::ranges::find(roofs, id, &roofs::Roof::id) != roofs.end()) {
        ++id;
    }
    return id;
}

std::optional<RoofGrid> RoofGrid::of(const roofs::Roof& roof, float eave, const content::PagodaTuning* pagodas) {
    RoofGrid g;
    // The pagodas keep the shape of a hip (16), a gable as type 4 (17) and a single slope (18).
    const bool pagoda = roof.type >= 16 && roof.type <= 18;
    if (pagoda && !pagodas) {
        return std::nullopt;
    }
    switch (roof.type) {
    case 1:
    case 18: g.kind = Kind::slope; break;
    case 2: g.kind = Kind::shed; break;
    case 3:
    case 4:
    case 17: g.kind = Kind::gable; break;
    case 5:
    case 16: g.kind = Kind::hip; break;
    case 6: g.kind = Kind::flatHip; break;
    default: return std::nullopt;  // not built this way yet
    }
    g.type = static_cast<int>(roof.type);
    g.id = roof.id;
    g.level = roof.level0;
    const float lx = std::min(roof.x0, roof.x1), hx = std::max(roof.x0, roof.x1);
    const float ly = std::min(roof.y0, roof.y1), hy = std::max(roof.y0, roof.y1);
    g.rectMinX = lx;
    g.rectMinY = ly;
    g.rectMaxX = hx;
    g.rectMaxY = hy;
    const float dx = std::abs(roof.x1 - roof.x0), dy = std::abs(roof.y1 - roof.y0);
    // A gable's ridge runs along the longer side (type 3: across it).
    g.ridgeAlongX = g.type == 3 ? dx < dy : dy <= dx;
    const bool sloped = g.kind == Kind::shed || g.kind == Kind::slope;
    g.lengthwise = sloped ? dx < dy : g.ridgeAlongX;
    if (sloped) {
        // High along the second corner's side, across the roof's length.
        g.high = g.lengthwise ? (roof.x1 >= roof.x0 ? 1 : 0) : (roof.y1 >= roof.y0 ? 3 : 2);
    }
    // The grid covers the rectangle and its overhang, except on the high side. A pagoda's overhang
    // is the install's setting.
    const float ox = pagoda ? pagodas->overhangX() : kOverhang, oy = pagoda ? pagodas->overhangY() : kOverhang;
    const float x0 = lx - (g.high == 0 ? 0 : ox), x1 = hx + (g.high == 1 ? 0 : ox);
    const float y0 = ly - (g.high == 2 ? 0 : oy), y1 = hy + (g.high == 3 ? 0 : oy);
    g.minX = x0;
    g.minY = y0;
    g.nx = static_cast<int>(std::lround(2 * (x1 - x0))) + 1;
    g.ny = static_cast<int>(std::lround(2 * (y1 - y0))) + 1;
    // An edited install's negative pagoda overhang can leave no grid to build.
    if (g.nx < 2 || g.ny < 2) {
        return std::nullopt;
    }
    // A flat-topped hip rises one step less than a hip would, at most 7 steps (at least 1).
    g.cap = std::max(1, std::min(std::min(g.nx >> 1, g.ny >> 1) - 1, 7));
    // The saved slope is half the tangent of the roof's angle: the rise per grid step.
    g.scale = roof.slope > 0 ? roof.slope : 0.5f;
    g.eave = eave;
    g.steps.resize(static_cast<std::size_t>(g.nx * g.ny));
    for (int r = 0; r < g.ny; ++r) {
        for (int c = 0; c < g.nx; ++c) {
            // Steps up from the sloped edges: the nearer of the two along the slope for a gable,
            // the nearest of all four for a hip, of all but the high side for a shed. A slope rises
            // from its low side alone, a little above it.
            const int fromX = std::min(g.high == 0 ? g.nx : c, g.high == 1 ? g.nx : g.nx - 1 - c);
            const int fromY = std::min(g.high == 2 ? g.ny : r, g.high == 3 ? g.ny : g.ny - 1 - r);
            float s = 0;
            switch (g.kind) {
            case Kind::gable: s = static_cast<float>(g.ridgeAlongX ? fromY : fromX); break;
            case Kind::hip:
            case Kind::shed: s = static_cast<float>(std::min(fromX, fromY)); break;
            case Kind::flatHip: s = static_cast<float>(std::min({fromX, fromY, g.cap})); break;
            case Kind::slope:
                s = static_cast<float>(g.high <= 1 ? (g.high == 1 ? c : g.nx - 1 - c) : (g.high == 3 ? r : g.ny - 1 - r)) + 0.08f;
                break;
            }
            g.steps[static_cast<std::size_t>(r * g.nx + c)] = s;
            g.peak = std::max(g.peak, s);
        }
    }
    if (pagoda) {
        g.shapeSteps = std::move(g.steps);
        switch (roof.type) {
        case 16: g.steps = pagoda::hip(g.nx, g.ny, true, false, *pagodas); break;
        case 17: g.steps = pagoda::gable(g.nx, g.ny, g.ridgeAlongX, false, *pagodas); break;
        default: g.steps = pagoda::shed(g.nx, g.ny, !g.lengthwise, g.high == 1, g.high == 3, false, *pagodas); break;
        }
        g.peak = *std::max_element(g.steps.begin(), g.steps.end());
    }
    return g;
}

int RoofGrid::parity(int row, int col) const {
    return (row + col + static_cast<int>(std::lround(2 * minX)) + static_cast<int>(std::lround(2 * minY))) & 1;
}

int RoofGrid::ridgeMask(int row, int col) const {
    const float s = steps[static_cast<std::size_t>(row * nx + col)];
    if (!(s > 0 && s == peak)) {
        return 0;
    }
    switch (kind) {
    case Kind::slope: return nx < ny ? 3 : 12;
    case Kind::flatHip:
        // The whole flat top, and on its edges the face rising to it.
        return 0x10 | (col == cap ? 2 : 0) | (row == cap ? 8 : 0) | (col == nx - cap - 1 ? 1 : 0) | (row == ny - cap - 1 ? 4 : 0);
    default: return lengthwise ? 12 : 3;
    }
}

namespace {

// Whether a point of a hip roof's grid (w x h points) lies on a hip, as the four faces it parts:
// from the corner at the low x, low y end 10, high x 9, high y 6, both high 5. The hips run m steps
// in (half the shorter side), from the far corner only under `far` steps.
int hipFrom(int i, int j, int w, int h, int m, int far) {
    if (m < i) {
        if (j <= m) {
            return j == w - i - 1 ? 9 : 0;
        }
        return w - i - 1 == h - j - 1 && w - i - 1 < far ? 5 : 0;
    }
    if (m < j) {
        return i == h - j - 1 ? 6 : 0;
    }
    return i == j ? 10 : 0;
}

int hipFrom(int i, int j, int w, int h) {
    return hipFrom(i, j, w, h, std::min(w >> 1, h >> 1), w);
}

}  // namespace

int RoofGrid::hipMask(int row, int col) const {
    switch (kind) {
    case Kind::gable:
    case Kind::slope: return 0;
    case Kind::hip: return hipFrom(col, row, nx, ny);
    case Kind::flatHip: return hipFrom(col, row, nx, ny, cap, 8);
    case Kind::shed:
        // A shed is the half of a hip twice as deep that lies on its high side's side.
        if (high <= 1) {
            return hipFrom(col + (high == 0 ? nx - 1 : 0), row, 2 * nx - 1, ny);
        }
        return hipFrom(col, row + (high == 2 ? ny - 1 : 0), nx, 2 * ny - 1);
    }
    return 0;
}

float RoofGrid::z(int row, int col, int layer) const {
    const float raise = scale < 0.499f ? 0.5f - scale : 0.0f;
    return scale * steps[static_cast<std::size_t>(row * nx + col)] + raise + eave - kLayerDrop[static_cast<std::size_t>(layer)];
}

float RoofGrid::surface(float x, float y) const {
    const float c = (x - minX) / kStep, r = (y - minY) / kStep;
    const int ci = std::clamp(static_cast<int>(std::floor(c)), 0, nx - 2), ri = std::clamp(static_cast<int>(std::floor(r)), 0, ny - 2);
    const float fc = c - static_cast<float>(ci), fr = r - static_cast<float>(ri);
    auto h = [&](int dr, int dc) { return z(ri + dr, ci + dc, 0); };
    if (parity(ri, ci) == 0) {  // split along (0,0)-(1,1)
        if (fr >= fc) {
            return h(0, 0) + (h(1, 0) - h(0, 0)) * fr + (h(1, 1) - h(1, 0)) * fc;
        }
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 1) - h(0, 1)) * fr;
    }
    if (fr + fc <= 1) {
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 0) - h(0, 0)) * fr;
    }
    return h(1, 1) + (h(1, 0) - h(1, 1)) * (1 - fc) + (h(0, 1) - h(1, 1)) * (1 - fr);
}

float RoofGrid::maxX() const { return minX + static_cast<float>(nx - 1) * kStep; }
float RoofGrid::maxY() const { return minY + static_cast<float>(ny - 1) * kStep; }

std::optional<float> RoofGrid::pointHeight(float x, float y) const {
    const float c = (x - minX) / kStep, r = (y - minY) / kStep;
    if (c < 0 || r < 0 || c > static_cast<float>(nx - 1) || r > static_cast<float>(ny - 1)) {
        return std::nullopt;
    }
    const float ci = std::round(c), ri = std::round(r);
    if (std::abs(c - ci) > 1e-3f || std::abs(r - ri) > 1e-3f) {
        return std::nullopt;
    }
    return z(static_cast<int>(ri), static_cast<int>(ci), 0);
}

float RoofGrid::heightFrom(float x, float y, int fromLevel) const {
    const float lo = fromLevel < level ? kOverhang : 0.0f;
    if (!(minX + lo <= x && x <= maxX() - lo && minY + lo <= y && y <= maxY() - lo)) {
        return std::numeric_limits<float>::lowest();
    }
    // The game splits each cell by its row and column from the grid's corner, not always as the roof
    // is drawn. Points past the last row or column read 0.
    const float c = (x - minX) / kStep, r = (y - minY) / kStep;
    const int ci = static_cast<int>(std::floor(c)), ri = static_cast<int>(std::floor(r));
    const float fc = c - static_cast<float>(ci), fr = r - static_cast<float>(ri);
    auto h = [&](int dr, int dc) {
        const int row = ri + dr, col = ci + dc;
        return row >= 0 && col >= 0 && row < ny && col < nx ? z(row, col, 0) : 0.0f;
    };
    if (((ri + ci) & 1) == 0) {  // split along (0,0)-(1,1)
        if (fr >= fc) {
            return h(0, 0) + (h(1, 0) - h(0, 0)) * fr + (h(1, 1) - h(1, 0)) * fc;
        }
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 1) - h(0, 1)) * fr;
    }
    if (fr + fc <= 1) {
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 0) - h(0, 0)) * fr;
    }
    return h(1, 1) + (h(1, 0) - h(1, 1)) * (1 - fc) + (h(0, 1) - h(1, 1)) * (1 - fr);
}

bool RoofGrid::inGrid(float x, float y) const {
    return minX <= x && x <= maxX() && minY <= y && y <= maxY();
}

bool RoofGrid::inOverhang(float x, float y) const {
    return inGrid(x, y) && !(rectMinX <= x && x <= rectMaxX && rectMinY <= y && y <= rectMaxY);
}

bool roofWithinReach(int level, int otherLevel, int lowestLevel) {
    const std::int64_t from = std::int64_t{level} - lowestLevel;
    return otherLevel >= std::max<std::int64_t>(from - 1, 0) && otherLevel <= from + 2;
}

namespace {

// A grid roof for buildRoofMesh, with the roofs that cover and meet it.
struct GridSource {
    const RoofGrid& roof;
    std::vector<const RoofGrid*> roofs;  // within reach, this one included
    const std::vector<const RoofGrid*>& others;

    int nx() const { return roof.nx; }
    int ny() const { return roof.ny; }
    float step(int r, int c) const { return roof.steps[static_cast<std::size_t>(r * roof.nx + c)]; }
    float shapeStep(int r, int c) const {
        return roof.shapeSteps.empty() ? step(r, c) : roof.shapeSteps[static_cast<std::size_t>(r * roof.nx + c)];
    }
    int parity(int r, int c) const { return roof.parity(r, c); }
    bool flatTop() const { return roof.kind == RoofGrid::Kind::flatHip; }
    std::array<float, 2> at(int r, int c) const {
        return {roof.minX + static_cast<float>(c) * kStep, roof.minY + static_cast<float>(r) * kStep};
    }
    float z(int r, int c, int layer) const { return roof.z(r, c, layer); }
    bool covered(float x, float y) const { return roofCoveredAt(roof, x, y, roof.level, roofs); }
    // A triangle's corners: its own ridge and hip flags, and the other roofs at the same height
    // there with their ridge and hip masks at the point.
    TriangleCorners corners(const std::array<std::array<int, 2>, 3>& pts) const {
        TriangleCorners t;
        for (std::size_t i = 0; i < 3; ++i) {
            const int r = pts[i][0], c = pts[i][1];
            const auto p = at(r, c);
            const float h0 = roof.z(r, c, 0);
            t.flags[i] = (roof.ridgeMask(r, c) ? kRidge : 0) | (roof.hipMask(r, c) ? kHip : 0);
            for (const auto* o : others) {
                const auto h = o->pointHeight(p[0], p[1]);
                if (h && std::abs(*h - h0) < 1e-4f) {
                    const int oc = static_cast<int>(std::lround((p[0] - o->minX) / kStep));
                    const int orow = static_cast<int>(std::lround((p[1] - o->minY) / kStep));
                    t.meeting[i].push_back({o, o->ridgeMask(orow, oc), o->hipMask(orow, oc)});
                    t.flags[i] |= kJunction;
                }
            }
        }
        return t;
    }
    bool leftOut(TriangleCorners& t, int face, std::array<float, 2> centre) const {
        return settleMeeting(t, roof, face, centre, roofs);
    }
};

// A diagonal roof for buildRoofMesh. Covering and meeting other roofs is not ported yet, so it is
// built alone.
struct DiagonalSource {
    const DiagonalRoof& roof;

    int nx() const { return roof.nx; }
    int ny() const { return roof.ny; }
    float step(int r, int c) const { return roof.steps[static_cast<std::size_t>(r * roof.nx + c)]; }
    float shapeStep(int r, int c) const {
        return roof.shapeSteps.empty() ? step(r, c) : roof.shapeSteps[static_cast<std::size_t>(r * roof.nx + c)];
    }
    // The saved corners lie on whole tiles, so the split follows the grid's own checkerboard.
    int parity(int r, int c) const { return (r + c) & 1; }
    bool flatTop() const { return false; }
    std::array<float, 2> at(int r, int c) const { return roof.at(c, r); }
    float z(int r, int c, int layer) const { return roof.z(c, r, layer); }
    bool covered(float, float) const { return false; }
    TriangleCorners corners(const std::array<std::array<int, 2>, 3>& pts) const {
        TriangleCorners t;
        for (std::size_t i = 0; i < 3; ++i) {
            const int r = pts[i][0], c = pts[i][1];
            t.flags[i] = (roof.ridgeMask(c, r) ? kRidge : 0) | (roof.hipMask(c, r) ? kHip : 0);
        }
        return t;
    }
    bool leftOut(TriangleCorners&, int, std::array<float, 2>) const { return false; }
};

// Builds a roof's top, underside and edge board, the same for grid and diagonal roofs. Cells and
// pieces go by grid row and column, wherever the points lie.
template <class Source>
void buildRoofMesh(Surfaces& surfaces, const Source& roof, const RoofLook& look) {
    const int nx = roof.nx(), ny = roof.ny();
    auto at = [&](int r, int c) { return roof.at(r, c); };
    auto position = [&](int r, int c, int layer) {
        const auto p = at(r, c);
        return std::array<float, 3>{p[0], p[1], roof.z(r, c, layer)};
    };
    auto covered = [&](float x, float y) { return roof.covered(x, y); };
    auto triangle = [&](Primitive& prim, const std::array<std::array<float, 3>, 3>& v, const std::array<std::array<float, 2>, 3>& uv) {
        const std::array<float, 3> a{v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]};
        const std::array<float, 3> b{v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
        std::array<float, 3> n{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 0) {
            n = {n[0] / len, n[1] / len, n[2] / len};
        }
        for (std::size_t k = 0; k < 3; ++k) {
            addVertex(prim, v[k], n, uv[k]);
        }
    };

    for (int r = 0; r + 1 < ny; ++r) {
        for (int c = 0; c + 1 < nx; ++c) {
            const int first = roof.parity(r, c) == 0 ? 0 : 2;
            struct Tri {
                int kind;
                std::array<float, 2> slope;  // downhill, in grid steps, as the kind measures it
                std::array<float, 2> shapeSlope;  // the same from the heights the hip pieces go by
                std::array<int, 3> flags;
                int joins;
                bool keep;
            };
            std::array<Tri, 2> tris{};
            for (int t = 0; t < 2; ++t) {
                const Kind& k = kKinds[static_cast<std::size_t>(first + t)];
                Tri& tri = tris[static_cast<std::size_t>(t)];
                tri.kind = first + t;
                std::array<std::array<int, 2>, 3> pts{};
                float cx = 0, cy = 0;
                for (std::size_t i = 0; i < 3; ++i) {
                    pts[i] = {r + k.corners[i][0], c + k.corners[i][1]};
                    const auto p = at(pts[i][0], pts[i][1]);
                    cx += p[0] / 3;
                    cy += p[1] / 3;
                }
                auto slopeOf = [&](auto&& height) -> std::array<float, 2> {
                    auto h = [&](int dr, int dc) { return height(r + dr, c + dc); };
                    switch (tri.kind) {
                    case 0: return {(h(1, 0) - h(0, 0)) - (h(1, 1) - h(0, 0)), -(h(1, 0) - h(0, 0))};
                    case 1: return {-(h(0, 1) - h(0, 0)), (h(0, 1) - h(0, 0)) - (h(1, 1) - h(0, 0))};
                    case 2: return {-(h(0, 1) - h(0, 0)), -(h(1, 0) - h(0, 0))};
                    default: return {-(h(1, 1) - h(1, 0)), (h(0, 1) - h(1, 0)) - (h(1, 1) - h(1, 0))};
                    }
                };
                tri.slope = slopeOf([&](int rr, int cc) { return roof.step(rr, cc); });
                tri.shapeSlope = slopeOf([&](int rr, int cc) { return roof.shapeStep(rr, cc); });
                // A covered triangle has no corner flags, and counts as joining nothing for its
                // neighbour's piece.
                if (covered(cx, cy)) {
                    continue;
                }
                TriangleCorners corners = roof.corners(pts);
                const bool leftOut = roof.leftOut(corners, facingBits(tri.shapeSlope), {cx, cy});
                tri.flags = corners.flags;
                for (const int f : tri.flags) {
                    tri.joins += (f & kJunction) ? 1 : 0;
                }
                // A flat-topped hip leaves its flat top open.
                tri.keep = !leftOut && !(roof.flatTop() && facing(tri.slope) < 0);
            }
            for (int t = 0; t < 2; ++t) {
                const Tri& tri = tris[static_cast<std::size_t>(t)];
                if (!tri.keep) {
                    continue;
                }
                const Kind& k = kKinds[static_cast<std::size_t>(tri.kind)];
                int ridges = 0, hips = 0;
                for (const int f : tri.flags) {
                    ridges += (f & kRidge) ? 1 : 0;
                    hips += (f & kHip) ? 1 : 0;
                }
                const bool pair = (tri.flags[static_cast<std::size_t>(k.pair[0])] & kJunction) &&
                                  (tri.flags[static_cast<std::size_t>(k.pair[1])] & kJunction);
                const int other = tris[static_cast<std::size_t>(1 - t)].joins;
                Piece piece;
                // Meeting pieces follow the drawn slope. The texture's turn and hip pieces follow the
                // plain shape's slope, which differs only on a pagoda.
                const int face = facing(tri.slope);
                const int textureFace = facing(tri.shapeSlope);
                if (hips == 2) {
                    twoOnHip(tri.kind, tri.shapeSlope, piece, tri.joins, tri.flags);
                } else if (hips == 1) {
                    oneOnHip(tri.kind, tri.shapeSlope, piece, ridges, tri.joins, pair, other, tri.flags);
                } else {
                    piece.cell = ridges ? 4 : 60;
                    if (tri.joins >= 1 && tri.joins <= 2 && face >= 0) {
                        handle(tri.kind, face, piece, ridges, tri.joins, pair, other, tri.flags);
                    }
                }
                std::array<int, 3> entries{};
                if (textureFace < 0) {
                    const int e = k.flatTakesCell ? piece.cell : 60;
                    entries = {e, e, e};
                } else {
                    for (std::size_t i = 0; i < 3; ++i) {
                        int corner = k.texture[static_cast<std::size_t>(textureFace)][i];
                        if (piece.mirror) {
                            corner = corner == 0 ? 1 : corner == 1 ? 0 : corner == 10 ? 11 : 10;
                        }
                        entries[i] = piece.cell + corner;
                    }
                }
                std::array<std::array<float, 3>, 3> top{}, under{};
                std::array<std::array<float, 2>, 3> uv{}, underUv{};
                for (std::size_t i = 0; i < 3; ++i) {
                    top[i] = position(r + k.corners[i][0], c + k.corners[i][1], 0);
                    under[2 - i] = position(r + k.corners[i][0], c + k.corners[i][1], 2);
                    uv[i] = texturePoint(entries[i]);
                    underUv[i] = texturePoint(k.under[0][i]);  // in emitted (reversed) order
                }
                if (look.top >= 0) {
                    triangle(surfaces[look.top], top, uv);
                }
                if (look.under >= 0) {
                    triangle(surfaces[look.under], under, underUv);
                }
            }
        }
    }

    // The edge board: a quad per grid step along the four sides, between layers 0 and 1 (the edges
    // material) and 1 and 2 (the trim), unless another roof covers the step's middle. Its texture is
    // the top row of the material's texture. Each quad's corners go in the game's order for its side,
    // a and b being the step's ends (upper layer u, lower l): a u, b u, b l, a l on the low x and high
    // y sides, a u, a l, b l, b u on the others. It is split from its first corner.
    auto strip = [&](int r0, int c0, int r1, int c1, bool down) {
        const auto a = at(r0, c0), b = at(r1, c1);
        if (covered((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)) {
            return;
        }
        static const std::array<std::array<float, 2>, 4> uv{texturePoint(0), texturePoint(1), texturePoint(9), texturePoint(8)};
        for (const auto& [u, material] : {std::pair{0, look.edges}, std::pair{1, look.trim}}) {
            if (material < 0) {
                continue;
            }
            std::array<std::array<float, 3>, 4> q{position(r0, c0, u), position(r1, c1, u), position(r1, c1, u + 1), position(r0, c0, u + 1)};
            if (down) {
                q = {position(r0, c0, u), position(r0, c0, u + 1), position(r1, c1, u + 1), position(r1, c1, u)};
            }
            triangle(surfaces[material], {q[0], q[1], q[2]}, {uv[0], uv[1], uv[2]});
            triangle(surfaces[material], {q[0], q[2], q[3]}, {uv[0], uv[2], uv[3]});
        }
    };
    for (int r = 0; r + 1 < ny; ++r) {
        strip(r, 0, r + 1, 0, false);
        strip(r, nx - 1, r + 1, nx - 1, true);
    }
    for (int c = 0; c + 1 < nx; ++c) {
        strip(0, c, 0, c + 1, true);
        strip(ny - 1, c, ny - 1, c + 1, false);
    }
    // A flat-topped hip big enough to rise 7 steps is edged around its top too.
    if (roof.flatTop()) {
        for (int r = 7; r < ny - 8; ++r) {
            strip(r, nx - 8, r + 1, nx - 8, false);
            strip(r, 7, r + 1, 7, true);
        }
        for (int c = 7; c < nx - 8; ++c) {
            strip(ny - 8, c, ny - 8, c + 1, true);
            strip(7, c, 7, c + 1, false);
        }
    }
}

}  // namespace

void addRoofGrid(Surfaces& surfaces, const RoofGrid& roof, const std::vector<const RoofGrid*>& others, const RoofLook& look) {
    GridSource source{roof, others, others};
    source.roofs.push_back(&roof);
    buildRoofMesh(surfaces, source, look);
}

void addDiagonalRoof(Surfaces& surfaces, const DiagonalRoof& roof, const RoofLook& look) {
    buildRoofMesh(surfaces, DiagonalSource{roof}, look);
}

namespace {

// The game rounds these to the nearest whole number, ties to even.
int nearestEven(float v) { return static_cast<int>(std::nearbyint(v)); }

// The part of t past its last half step, in [0, 0.5).
float pastHalf(float t) {
    float f = t - std::floor(t);
    if (f >= 0.5f) {
        f -= 0.5f;
    }
    return f;
}

// Whether a point lies in the diamond with corners left, bottom, right and top, edges included.
bool inDiamond(const std::array<std::array<float, 2>, 4>& q, float x, float y) {
    auto side = [&](const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& from) {
        const float ex = b[0] - a[0], ey = b[1] - a[1], dx = x - from[0], dy = y - from[1];
        return ey * dx - ex * dy;
    };
    if (side(q[0], q[2], q[0]) > 0) {
        return side(q[0], q[1], q[1]) <= 0 && side(q[1], q[2], q[1]) <= 0;
    }
    return side(q[2], q[3], q[3]) <= 0 && side(q[3], q[0], q[3]) <= 0;
}

// The diamond a little larger, so that points on its edges count as inside.
std::array<std::array<float, 2>, 4> withEdge(std::array<std::array<float, 2>, 4> q) {
    constexpr float kEdge = 0.01f;
    q[0][0] -= kEdge;
    q[1][1] -= kEdge;
    q[2][0] += kEdge;
    q[3][1] += kEdge;
    return q;
}

// The weights of a triangle's three corners at a point, none when the point is outside it.
std::optional<std::array<float, 3>> weights(const std::array<std::array<float, 2>, 3>& p, float u, float v) {
    std::array<std::array<float, 2>, 3> e, n;
    for (std::size_t k = 0; k < 3; ++k) {
        const auto& a = p[k];
        const auto& b = p[(k + 1) % 3];
        e[k] = {b[0] - a[0], b[1] - a[1]};
        n[k] = {e[k][1], -e[k][0]};
    }
    std::array<float, 3> s;
    for (std::size_t k = 0; k < 3; ++k) {
        s[k] = n[k][0] * (u - p[k][0]) + n[k][1] * (v - p[k][1]);
        if (s[k] > 0) {
            return std::nullopt;
        }
    }
    auto dot = [](const std::array<float, 2>& a, const std::array<float, 2>& b) { return a[0] * b[0] + a[1] * b[1]; };
    return std::array<float, 3>{-1.0f / dot(n[1], e[0]) * s[1], -1.0f / dot(n[2], e[1]) * s[2], -1.0f / dot(n[0], e[2]) * s[0]};
}

}  // namespace

std::optional<DiagonalRoof> DiagonalRoof::of(const roofs::Roof& roof, float base, const content::PagodaTuning& tuning) {
    if (!hasType(roof.type)) {
        return std::nullopt;
    }
    DiagonalRoof d;
    d.type = static_cast<int>(roof.type);
    d.id = roof.id;
    d.level = roof.level0;
    d.base = base;
    d.scale = roof.slope > 0 ? roof.slope : 0.5f;
    // The saved corners are opposite corners of the diamond: left and right when it is longer
    // along x, bottom and top when longer along y. The first is the lower one along the longer axis.
    const std::array<float, 2> p0{roof.x0, roof.y0}, p1{roof.x1, roof.y1};
    const bool alongX = std::abs(p0[1] - p1[1]) <= std::abs(p0[0] - p1[0]);
    const bool p0First = alongX ? p0[0] < p1[0] : p0[1] < p1[1];
    const auto& f = p0First ? p0 : p1;
    const auto& s = p0First ? p1 : p0;
    const std::array<float, 2> q{(f[0] + f[1] + s[0] - s[1]) / 2, (f[0] + f[1] - s[0] + s[1]) / 2};
    const std::array<float, 2> p{(f[0] - f[1] + s[0] + s[1]) / 2, (f[1] - f[0] + s[0] + s[1]) / 2};
    auto& c = d.corners;
    if (s[1] - f[1] <= s[0] - f[0]) {
        c = {f, q, s, p};
    } else {
        c = {q, f, p, s};
    }
    d.walls = c;
    const bool pagoda = d.type >= 19;
    const int shape = d.shape();
    constexpr float kHalfRoot2 = 0.70710677f;
    // Grid steps along (1, 1) and (-1, 1) from the bottom corner to the right and left ones.
    auto spans = [&](const std::array<std::array<float, 2>, 4>& k) {
        auto span = [&](const std::array<float, 2>& a) {
            const float dx = a[0] - k[1][0], dy = a[1] - k[1][1];
            return nearestEven(static_cast<float>(std::sqrt(dx * dx + dy * dy) * kHalfRoot2));
        };
        return std::array<int, 2>{span(k[2]), span(k[0])};
    };
    // Moves the diamond's corners out along the axes by twice the overhang.
    auto grown = [&](float x, float y) {
        auto k = d.walls;
        k[0][0] -= 2 * x;
        k[2][0] += 2 * x;
        k[3][1] += 2 * y;
        k[1][1] -= 2 * y;
        return k;
    };
    // The ridge's direction comes from the plain layout, the corners' directions from the saved ones.
    const auto plain = spans(grown(kOverhang, kOverhang));
    const bool across = shape == 11 || shape == 14 ? plain[0] < plain[1] : plain[0] >= plain[1];
    const float rx = roof.x1 - roof.x0, ry = roof.y1 - roof.y0;
    const bool upRight = (rx + ry) * 0.5f >= 0, upLeft = (-rx + ry) * 0.5f >= 0;
    d.lengthwise = across;
    d.upRight = upRight;
    d.upLeft = upLeft;
    if (!pagoda) {
        c = grown(kOverhang, kOverhang);
    } else if (d.type != 21) {
        // A pagoda reaches twice its eave settings past its walls.
        c = grown(tuning.diagonalOverhangX(), tuning.diagonalOverhangY());
    } else {
        // A pagoda shed reaches twice its settings at the corners of its low side and once, both
        // ways, at the other two.
        const float a = tuning.diagonalOverhangX(), b = tuning.diagonalOverhangY();
        c = d.walls;
        if (across && upLeft) {
            c[2][0] += 2 * a, c[1][1] -= 2 * b, c[0][0] -= a, c[0][1] -= a, c[3][0] += b, c[3][1] += b;
        } else if (across) {
            c[0][0] -= 2 * a, c[3][1] += 2 * b, c[2][0] += a, c[2][1] += b, c[1][0] -= a, c[1][1] -= b;
        } else if (upRight) {
            c[0][0] -= 2 * a, c[1][1] -= 2 * b, c[2][0] += a, c[2][1] -= b, c[3][0] -= a, c[3][1] += b;
        } else {
            c[2][0] += 2 * a, c[3][1] += 2 * b, c[0][0] -= a, c[0][1] += b, c[1][0] += a, c[1][1] -= b;
        }
    }
    const auto [d0, d4] = spans(c);
    constexpr int kMaxSpan = 1024;  // grid steps, far more than a lot holds
    if (d0 < 0 || d4 < 0 || d0 > kMaxSpan || d4 > kMaxSpan) {
        return std::nullopt;
    }
    d.nx = 4 * d0 + 1;
    d.ny = 4 * d4 + 1;
    const int nx = d.nx, ny = d.ny;
    auto hip = [](int i, int j, int w, int h) { return std::min({i, w - 1 - i, j, h - 1 - j}); };
    d.steps.resize(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny));
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            float h = 0;
            switch (shape) {
            case 10:  // a gable, as type 4
            case 11:  // a gable, as type 3
                h = static_cast<float>(across ? std::min(j, ny - 1 - j) : std::min(i, nx - 1 - i));
                break;
            case 12: h = static_cast<float>(hip(i, j, nx, ny)); break;  // a hip, as type 5
            case 13:  // a single slope, as type 1, a little above its low side
                h = static_cast<float>(across ? (upLeft ? j : ny - 1 - j) : (upRight ? i : nx - 1 - i)) + 0.08f;
                break;
            case 14: {  // the half of a hip twice as long that lies toward the second saved corner
                const int w = across ? 2 * nx - 1 : nx, ht = across ? ny : 2 * ny - 1;
                const int ox = across && !upRight ? w >> 1 : 0, oy = !across && !upLeft ? ht >> 1 : 0;
                h = static_cast<float>(hip(ox + i, oy + j, w, ht));
                break;
            }
            default: break;
            }
            d.steps[static_cast<std::size_t>(j * nx + i)] = h;
        }
    }
    // A pagoda is drawn with its curved heights and takes its pieces from the plain ones.
    if (pagoda) {
        d.shapeSteps = std::move(d.steps);
        switch (d.type) {
        case 19: d.steps = pagoda::hip(nx, ny, d.overhang, true, tuning); break;
        case 20: d.steps = pagoda::gable(nx, ny, across, true, tuning); break;
        default: d.steps = pagoda::shed(nx, ny, across, upRight, upLeft, true, tuning); break;
        }
    }
    // The tiles under the saved diamond, column by column from its left corner, each column upward.
    // A pagoda's corners are first moved half a tile in.
    const float in = pagoda ? 0.5f : 0.0f;
    const int ax = static_cast<int>(f[0] + in), ay = static_cast<int>(f[1] + in), bx = static_cast<int>(s[0] - in), by = static_cast<int>(s[1] - in);
    const std::array<int, 2> qa{nearestEven(static_cast<float>(ax - by + ay + bx) * 0.5f), nearestEven(static_cast<float>(ax - bx + ay + by) * 0.5f)};
    const std::array<int, 2> pa{nearestEven(static_cast<float>(ax - ay + bx + by) * 0.5f), nearestEven(static_cast<float>(ay - ax + bx + by) * 0.5f)};
    const bool fromQ = bx - ax < by - ay;
    const std::array<int, 2> start = fromQ ? qa : std::array<int, 2>{ax, ay};
    const int loTurn = fromQ ? ax : qa[0], hiTurn = fromQ ? bx : pa[0];
    constexpr std::size_t kMaxTiles = 256 * 256;  // more than a lot holds is a broken file
    int x = start[0], lo = start[1], hi = start[1];
    while (hi >= lo && d.tiles.size() < kMaxTiles) {
        for (int y = lo; y <= hi && d.tiles.size() < kMaxTiles; ++y) {
            d.tiles.push_back({x, y});
        }
        ++x;
        lo += x > loTurn ? 1 : -1;
        hi += x > hiTurn ? -1 : 1;
    }
    return d;
}

int DiagonalRoof::shape() const {
    switch (type) {
    case 19: return 12;
    case 20: return 10;
    case 21: return 13;
    default: return type;
    }
}

float DiagonalRoof::z(int i, int j) const {
    if (i < 0 || j < 0 || i >= nx || j >= ny) {
        return 0.0f;
    }
    const float raise = scale < 0.499f ? 0.5f - scale : 0.0f;
    const float t = steps[static_cast<std::size_t>(j * nx + i)] * scale * 0.70710677f;
    return ((t + (overhang ? -kLayerDrop[0] : kLayerDrop[0])) + raise) + base;
}

float DiagonalRoof::surface(float x, float y) const {
    if (nx < 2 || ny < 2) {
        return z(0, 0, 0);
    }
    // Grid steps along (1, 1) and (-1, 1) from the bottom corner.
    const float dx = x - corners[1][0], dy = y - corners[1][1];
    const float c = (dx + dy) * 2, r = (dy - dx) * 2;
    const int ci = std::clamp(static_cast<int>(std::floor(c)), 0, nx - 2), ri = std::clamp(static_cast<int>(std::floor(r)), 0, ny - 2);
    const float fc = c - static_cast<float>(ci), fr = r - static_cast<float>(ri);
    auto h = [&](int dr, int dc) { return z(ci + dc, ri + dr, 0); };
    if (((ri + ci) & 1) == 0) {  // split along (0,0)-(1,1), as the mesh is
        if (fr >= fc) {
            return h(0, 0) + (h(1, 0) - h(0, 0)) * fr + (h(1, 1) - h(1, 0)) * fc;
        }
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 1) - h(0, 1)) * fr;
    }
    if (fr + fc <= 1) {
        return h(0, 0) + (h(0, 1) - h(0, 0)) * fc + (h(1, 0) - h(0, 0)) * fr;
    }
    return h(1, 1) + (h(1, 0) - h(1, 1)) * (1 - fc) + (h(0, 1) - h(1, 1)) * (1 - fr);
}

std::vector<float> DiagonalRoof::bends(const std::array<float, 2>& p, const std::array<float, 2>& q) const {
    std::vector<float> ts{0, 1};
    // The top bends where the way crosses a grid line or a cell's split, lines on which one of these
    // measures in grid steps is whole.
    auto measures = [&](const std::array<float, 2>& a) {
        const float dx = a[0] - corners[1][0], dy = a[1] - corners[1][1];
        const float c = (dx + dy) * 2, r = (dy - dx) * 2;
        return std::array<float, 4>{c, r, c + r, c - r};
    };
    const auto mp = measures(p), mq = measures(q);
    constexpr float kMaxCrossings = 4096;  // more than a lot's roofs need, against broken numbers
    for (std::size_t k = 0; k < 4; ++k) {
        const float a = mp[k], b = mq[k];
        if (std::abs(b - a) < 1e-6f || std::abs(b - a) > kMaxCrossings) {
            continue;
        }
        for (float n = std::ceil(std::min(a, b)); n < std::max(a, b); n += 1) {
            const float t = (n - a) / (b - a);
            if (t > 1e-4f && t < 1 - 1e-4f) {
                ts.push_back(t);
            }
        }
    }
    std::sort(ts.begin(), ts.end());
    return ts;
}

std::array<float, 2> DiagonalRoof::at(int i, int j) const {
    const float fi = static_cast<float>(i), fj = static_cast<float>(j);
    return {fj * -0.25f + fi * 0.25f + corners[1][0], fj * 0.25f + fi * 0.25f + corners[1][1]};
}

float DiagonalRoof::z(int i, int j, int layer) const {
    if (i < 0 || j < 0 || i >= nx || j >= ny || layer < 0 || layer > 2) {
        return 0.0f;
    }
    // Unlike its shadow, the drawn roof is not raised when shallower than 45 degrees.
    const float rise = scale * 0.70710677f;
    const float drop = kLayerDrop[static_cast<std::size_t>(layer)] - base;
    return static_cast<float>(static_cast<double>(rise) * steps[static_cast<std::size_t>(j * nx + i)] - drop);
}

// The highest the game takes the roof to reach, with the eave drop: half the grid across the ridge
// for gables and hips. A single slope's is its shorter side less one step, and a hipped shed's is
// the smaller of that and the half, at twice the slope.
float DiagonalRoof::top() const {
    float count = 0, rise = 0.70710677f;
    switch (shape()) {
    case 13: count = static_cast<float>(std::min(nx, ny)) - 1.0f; break;
    case 14:
        count = std::min(static_cast<float>(std::min(nx, ny)) - 1.0f, static_cast<float>(std::min(ny >> 1, nx >> 1)));
        rise = 1.4142135f;
        break;
    default: count = static_cast<float>((lengthwise ? ny : nx) >> 1); break;
    }
    const float raise = scale < 0.499f ? 0.5f - scale : 0.0f;
    return (((overhang ? -kLayerDrop[0] : kLayerDrop[0]) + count * scale * rise) + raise) + base;
}

namespace {

// Floats as integers that count in order, so that close floats are close integers.
std::int32_t ordered(float f) {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, sizeof u);
    const std::uint32_t sign = u >> 31;
    return static_cast<std::int32_t>(((0u - sign) >> 1) ^ u) + static_cast<std::int32_t>(sign);
}

}  // namespace

int DiagonalRoof::ridgeMask(int i, int j) const {
    const float h = z(i, j);
    if (!(h > 0)) {
        return 0;
    }
    // Within 32 float steps of the top, as the game tests it.
    const std::int64_t d = std::int64_t{ordered(top())} - ordered(h);
    if (d < -32 || d > 31) {
        return 0;
    }
    if (shape() == 13) {
        return nx < ny ? 3 : 12;
    }
    return lengthwise ? 12 : 3;
}

int DiagonalRoof::hipMask(int i, int j) const {
    switch (shape()) {
    case 12: return hipFrom(i, j, nx, ny);
    case 14:
        // The half of a hip twice as long that lies toward the second saved corner.
        if (nx < ny) {
            const int w = 2 * nx - 1;
            return upRight ? hipFrom(i, j, w, ny) : hipFrom(i + (w >> 1), j, w, ny);
        } else {
            const int h = 2 * ny - 1;
            return hipFrom(i, upLeft ? j : j + (h >> 1), nx, h);
        }
    default: return 0;
    }
}

bool DiagonalRoof::inGrid(float x, float y) const { return inDiamond(withEdge(corners), x, y); }

bool DiagonalRoof::inWalls(float x, float y) const { return inDiamond(withEdge(walls), x, y); }

float DiagonalRoof::heightFrom(float x, float y, int fromLevel) const {
    if (!(fromLevel < level ? inDiamond(corners, x, y) : inGrid(x, y))) {
        return std::numeric_limits<float>::lowest();
    }
    const float dx = x - corners[1][0], dy = y - corners[1][1];
    const float u = (dx + dy) * 0.5f, v = -dx * 0.5f + dy * 0.5f;
    const int i = static_cast<int>(std::floor(u * 4)), j = static_cast<int>(std::floor(v * 4));
    const float h00 = z(i, j), h10 = z(i + 1, j), h11 = z(i + 1, j + 1), h01 = z(i, j + 1);
    // The game picks the cell's triangle by u and v past their last half step, though the cells are
    // a quarter step apart.
    const float pu = pastHalf(u), pv = pastHalf(v);
    using Tri = std::array<std::array<float, 2>, 3>;
    if (((i + j) & 1) == 0) {
        if (const auto w = weights(Tri{{{0, 0}, {0.5f, 0.5f}, {0, 0.5f}}}, pu, pv)) return ((*w)[2] * h01 + (*w)[1] * h11) + (*w)[0] * h00;
        if (const auto w = weights(Tri{{{0, 0}, {0.5f, 0}, {0.5f, 0.5f}}}, pu, pv)) return ((*w)[2] * h11 + (*w)[1] * h10) + (*w)[0] * h00;
    } else {
        if (const auto w = weights(Tri{{{0, 0}, {0.5f, 0}, {0, 0.5f}}}, pu, pv)) return ((*w)[2] * h01 + (*w)[1] * h10) + (*w)[0] * h00;
        if (const auto w = weights(Tri{{{0.5f, 0}, {0.5f, 0.5f}, {0, 0.5f}}}, pu, pv)) return ((*w)[2] * h01 + (*w)[1] * h11) + (*w)[0] * h10;
    }
    return 0.0f;
}

} // namespace ts2::scene
