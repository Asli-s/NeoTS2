#include "scene/lot_parts.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <optional>
#include <regex>
#include <string_view>

namespace ts2::scene {

namespace {

// Where the side line of one wall (offset `h` along normal n, running along d) meets that of
// another (normal m, along e), both starting from the same point. Square when they are parallel.
std::array<float, 2> meet(float px, float py, float dx, float dy, float nx, float ny, float ex, float ey, float mx,
                          float my, float h) {
    const float rx = h * (mx - nx), ry = h * (my - ny);
    const float cross = dx * ey - dy * ex;
    float s = 0;
    if (std::abs(cross) > 1e-4f) {
        s = std::clamp((rx * ey - ry * ex) / cross, -4 * h, 4 * h);
    }
    return {px + h * nx + s * dx, py + h * ny + s * dy};
}

// A face material's wall mask (see Material::mask), read in the face's own direction.
struct FaceMask {
    const Image* image = nullptr;
    bool mirrored = false;

    int width() const { return static_cast<int>(image->width); }
    int height() const { return static_cast<int>(image->height); }
    // Whether column c (counted along the face) at row r is a hole.
    bool hole(int c, int r) const {
        const int x = mirrored ? width() - 1 - c : c;
        return image->rgba[(static_cast<std::size_t>(r) * image->width + static_cast<std::size_t>(x)) * 4 + 3] < 128;
    }
};

std::optional<FaceMask> faceMask(SceneBuilder& builder, const std::string& material) {
    const int m = material.empty() ? -1 : builder.material(material);
    if (m < 0) {
        return std::nullopt;
    }
    const auto& mat = builder.scene().materials[static_cast<std::size_t>(m)];
    if (mat.mask < 0) {
        return std::nullopt;
    }
    const Image* image = builder.imageWithPixels(mat.mask);
    if (image == nullptr) {
        return std::nullopt;
    }
    return FaceMask{image, mat.maskMirrored};
}

// The spans of a face (as fractions of the segment across its texture) where its material's mask is a
// hole all the way from texture row v0 down to v1: a doorway through a cut-down wall.
std::vector<std::array<float, 2>> holes(SceneBuilder& builder, const std::string& material, float v0, float v1) {
    std::vector<std::array<float, 2>> spans;
    const auto mask = faceMask(builder, material);
    if (!mask) {
        return spans;
    }
    const int w = mask->width(), h = mask->height();
    const int r0 = std::clamp(static_cast<int>(v0 * static_cast<float>(h)), 0, h - 1);
    const int r1 = std::clamp(static_cast<int>(std::ceil(v1 * static_cast<float>(h))) - 1, r0, h - 1);
    int start = -1;
    for (int c = 0; c <= w; ++c) {
        bool hole = c < w;
        for (int r = r0; hole && r <= r1; ++r) {
            hole = mask->hole(c, r);
        }
        if (hole && start < 0) {
            start = c;
        } else if (!hole && start >= 0) {
            spans.push_back({static_cast<float>(start) / static_cast<float>(w), static_cast<float>(c) / static_cast<float>(w)});
            start = -1;
        }
    }
    return spans;
}

// Whether a face's mask has a hole below a height over the foot of a storey-high wall: a door or an arch,
// or a window going down that far.
bool holeBelow(SceneBuilder& builder, const std::string& material, float height) {
    const auto mask = faceMask(builder, material);
    if (!mask) {
        return false;
    }
    const int h = mask->height();
    for (int r = std::clamp(static_cast<int>((1 - height / kLevelHeight) * static_cast<float>(h)), 0, h - 1); r < h; ++r) {
        for (int c = 0; c < mask->width(); ++c) {
            if (mask->hole(c, r)) {
                return true;
            }
        }
    }
    return false;
}

// The rows (as fractions down the texture) where a face's mask is a hole in its first or last
// column: a window or door running on past that end of the segment into the next.
std::vector<std::array<float, 2>> endHoles(SceneBuilder& builder, const std::string& material, bool last) {
    std::vector<std::array<float, 2>> spans;
    const auto mask = faceMask(builder, material);
    if (!mask) {
        return spans;
    }
    const int c = last ? mask->width() - 1 : 0;
    const int h = mask->height();
    int start = -1;
    for (int r = 0; r <= h; ++r) {
        const bool hole = r < h && mask->hole(c, r);
        if (hole && start < 0) {
            start = r;
        } else if (!hole && start >= 0) {
            spans.push_back({static_cast<float>(start) / static_cast<float>(h), static_cast<float>(r) / static_cast<float>(h)});
            start = -1;
        }
    }
    return spans;
}

} // namespace

std::vector<std::array<float, 2>> hidesWithWalls(std::int16_t flags, std::int16_t wallPlacement) {
    constexpr std::int16_t kWindowLike = 0x400, kLeftOut = 0x1000;
    std::vector<std::array<float, 2>> out;
    if ((flags & kWindowLike) == 0 || (wallPlacement & kLeftOut) != 0) {
        return out;
    }
    // A diagonal wall runs through the tile's middle.
    constexpr std::array<std::pair<std::int16_t, std::array<float, 2>>, 6> kEdges{{
        {0x1, {0, 0.5f}}, {0x2, {-0.5f, 0}}, {0x4, {0, -0.5f}}, {0x8, {0.5f, 0}}, {0x10, {0, 0}}, {0x40, {0, 0}},
    }};
    for (const auto& [bit, middle] : kEdges) {
        if ((wallPlacement & bit) != 0) {
            out.push_back(middle);
        }
    }
    return out;
}

std::vector<std::array<float, 2>> doorwayEdges(std::int16_t wallCutouts) {
    // Bit 0x8 names the edge in front again, as in the game.
    constexpr std::array<std::pair<std::int16_t, std::array<float, 2>>, 4> kEdges{{
        {0x1 | 0x8, {0, 0.5f}}, {0x2, {-0.5f, 0}}, {0x4, {0, -0.5f}}, {0x10 | 0x20 | 0x40 | 0x80, {0, 0}},
    }};
    std::vector<std::array<float, 2>> out;
    for (const auto& [bits, middle] : kEdges) {
        if ((wallCutouts & bits) != 0) {
            out.push_back(middle);
        }
    }
    return out;
}

std::optional<float> topCrossing(float above0, float above1) {
    constexpr float kEps = 1e-4f;
    if ((above0 < -kEps && above1 > kEps) || (above0 > kEps && above1 < -kEps)) {
        return above0 / (above0 - above1);
    }
    return std::nullopt;
}

std::array<float, 2> floorPoint(float x, float y, std::int32_t direction, std::int16_t wallPlacement) {
    constexpr std::int16_t kWallBehind = 0x4;
    if ((wallPlacement & kWallBehind) == 0) {
        return {x, y};
    }
    // Direction d faces 180 - 45d degrees, so the wall behind lies at -45d degrees.
    const float behind = -static_cast<float>(direction) * kPi / 4;
    return {x + 0.5f * std::cos(behind), y + 0.5f * std::sin(behind)};
}

std::optional<float> savedHeight(const content::Lot& lot, const content::LotObject& object) {
    const auto saved = lot.savedPositions.find(object.id);
    if (saved == lot.savedPositions.end()) {
        return std::nullopt;
    }
    // Within a hundredth of a tile of where it stands now.
    constexpr float kSameSpot = 0.01f;
    const auto& [x, y, z] = saved->second;
    const auto& h = object.state.header;
    if (std::fabs(x - h.location[1]) > kSameSpot || std::fabs(y - h.location[0]) > kSameSpot) {
        return std::nullopt;
    }
    return z;
}

std::map<std::string, std::vector<WallMask>> wallMasks(const std::vector<std::string>& materialNames) {
    // Up to 5 digits, so the numbers always fit an int.
    const std::regex pattern(R"(^(.+)_(0|\d{1,5}[ew])_(0|\d{1,5}[ns])_(\d{1,5})_(n|s|e|w|ne|nw|se|sw)_wallmask_txmt$)",
                             std::regex::icase);
    auto offset = [](const std::string& t, char positive) {
        const int n = std::stoi(t);
        return t.size() > 1 && std::tolower(static_cast<unsigned char>(t.back())) != positive ? -n : n;
    };
    std::map<std::string, std::vector<WallMask>> masks;
    constexpr std::string_view kEnding = "_wallmask_txmt";
    const auto isMask = [&](const std::string& name) {
        return name.size() > kEnding.size() && std::equal(kEnding.begin(), kEnding.end(), name.end() - static_cast<std::ptrdiff_t>(kEnding.size()),
                                                          [](char a, char b) { return a == std::tolower(static_cast<unsigned char>(b)); });
    };
    for (const auto& name : materialNames) {
        if (!isMask(name)) {
            continue;
        }
        std::smatch m;
        if (std::regex_match(name, m, pattern)) {
            const std::string material = name.substr(0, name.size() - 5);  // without "_txmt"
            masks[lower(m[1].str())].push_back(
                {offset(m[2].str(), 'e'), offset(m[3].str(), 's'), std::stoi(m[4].str()), lower(m[5].str()), material});
        }
    }
    return masks;
}

std::string wallMaskName(const std::string& model, const WallMask& tile) {
    auto offset = [](int n, char positive, char negative) {
        return n == 0 ? std::string("0") : std::to_string(n < 0 ? -n : n) + (n < 0 ? negative : positive);
    };
    return model + "_" + offset(tile.east, 'e', 'w') + "_" + offset(tile.south, 's', 'n') + "_" + std::to_string(tile.level) + "_" +
           tile.face + "_wallmask";
}

std::vector<WallCut> wallCuts(const std::vector<ThickWall>& walls, const std::vector<WallMask>& masks, const Transform& place, int level) {
    std::vector<WallCut> cuts;
    // Wall segment middles, doubled so they are whole numbers.
    auto key = [](float x, float y) { return std::array<long, 2>{std::lround(x), std::lround(y)}; };
    for (const auto& m : masks) {
        // n is the object's front (+y) and e its +x.
        const float fx = m.face.ends_with('e') ? 1.0f : m.face.ends_with('w') ? -1.0f : 0.0f;
        const float fy = m.face.starts_with('n') ? 1.0f : m.face.starts_with('s') ? -1.0f : 0.0f;
        if (fx == 0 && fy == 0) {
            continue;
        }
        const bool diagonal = fx != 0 && fy != 0;
        float mid[3] = {static_cast<float>(m.east) - (diagonal ? 0 : fx / 2), static_cast<float>(-m.south) - (diagonal ? 0 : fy / 2), 0};
        float facing[3] = {fx, fy, 0};
        place.apply(mid, true);
        place.apply(facing, false);
        const auto at = key(mid[0] * 2, mid[1] * 2);
        for (std::size_t i = 0; i < walls.size(); ++i) {
            const auto& w = walls[i];
            if (w.level != level + m.level || key(w.q.x0 + w.q.x1, w.q.y0 + w.q.y1) != at) {
                continue;
            }
            const float dx = w.q.x1 - w.q.x0, dy = w.q.y1 - w.q.y0;
            cuts.push_back({i, facing[0] * dy - facing[1] * dx > 0, m.material});
            break;
        }
    }
    return cuts;
}

std::vector<WallHub> joinWalls(std::vector<ThickWall>& walls) {
    std::vector<WallHub> hubs;
    std::map<std::int32_t, std::vector<std::pair<std::size_t, int>>> atPoint;
    for (std::size_t i = 0; i < walls.size(); ++i) {
        auto& w = walls[i];
        if (!w.thick) {
            w.leftA = w.rightA = {w.q.x0, w.q.y0};
            w.leftB = w.rightB = {w.q.x1, w.q.y1};
            continue;
        }
        atPoint[w.points[0]].push_back({i, 0});
        atPoint[w.points[1]].push_back({i, 1});
    }
    struct Arm {
        std::size_t wall;
        int end;
        float dx, dy, angle;
    };
    // Walls meet only others of their sort. Where two sorts share a corner, each keeps the end it would have
    // alone, so a half wall runs square into the middle of a full wall.
    enum class Sort { Full, ToRoof, Half, HalfOnStage, StageSide };
    const auto sortOf = [](const ThickWall& w) {
        return w.stageSide ? Sort::StageSide : w.halfWall ? (w.onStage ? Sort::HalfOnStage : Sort::Half) : w.toRoof ? Sort::ToRoof : Sort::Full;
    };
    for (const auto& [point, all] : atPoint) {
        for (const Sort sort : {Sort::Full, Sort::ToRoof, Sort::Half, Sort::HalfOnStage, Sort::StageSide}) {
            std::vector<std::pair<std::size_t, int>> list;
            std::copy_if(all.begin(), all.end(), std::back_inserter(list), [&](const auto& arm) { return sortOf(walls[arm.first]) == sort; });
            std::vector<Arm> arms;
            for (const auto& [i, end] : list) {
                const auto& q = walls[i].q;
                float dx = q.x1 - q.x0, dy = q.y1 - q.y0;
                const float len = std::sqrt(dx * dx + dy * dy);
                if (!(len > 0)) {
                    continue;
                }
                dx = (end == 0 ? dx : -dx) / len;
                dy = (end == 0 ? dy : -dy) / len;
                arms.push_back({i, end, dx, dy, std::atan2(dy, dx)});
            }
            std::sort(arms.begin(), arms.end(), [](const Arm& x, const Arm& y) { return x.angle < y.angle; });
            WallHub hub;
            for (std::size_t k = 0; k < arms.size(); ++k) {
                const Arm& a = arms[k];
                const Arm& next = arms[(k + 1) % arms.size()];
                const Arm& prev = arms[(k + arms.size() - 1) % arms.size()];
                ThickWall& w = walls[a.wall];
                const float h = w.halfThickness;
                w.joined[static_cast<std::size_t>(a.end)] = arms.size() > 1;
                const float px = a.end == 0 ? w.q.x0 : w.q.x1, py = a.end == 0 ? w.q.y0 : w.q.y1;
                // The counterclockwise side of an arm is the wall's right side at its start and its
                // left side at its end.
                const auto ccw = meet(px, py, a.dx, a.dy, -a.dy, a.dx, next.dx, next.dy, next.dy, -next.dx, h);
                const auto cw = meet(px, py, a.dx, a.dy, a.dy, -a.dx, prev.dx, prev.dy, -prev.dy, prev.dx, h);
                if (a.end == 0) {
                    w.rightA = ccw;
                    w.leftA = cw;
                } else {
                    w.leftB = ccw;
                    w.rightB = cw;
                }
                hub.x = px;
                hub.y = py;
                hub.bottom = a.end == 0 ? w.q.bottom0 : w.q.bottom1;
                const auto topAt = [&](float x, float y) { return std::max(hub.bottom, w.ceiling.at(x, y, a.end == 0 ? w.q.top0 : w.q.top1)); };
                hub.top = topAt(px, py);
                hub.tops.push_back(topAt(cw[0], cw[1]));
                hub.tops.push_back(topAt(ccw[0], ccw[1]));
                hub.walls.push_back(a.wall);
                hub.corners.push_back(cw);
                hub.corners.push_back(ccw);
            }
            if (hub.walls.size() >= 3) {
                hubs.push_back(std::move(hub));
            }
        }
    }
    return hubs;
}

std::vector<std::array<std::array<float, 3>, 4>> hubEndFaces(const WallHub& hub) {
    std::vector<std::array<std::array<float, 3>, 4>> faces;
    // Each wall gives the hub its clockwise and counterclockwise end corners, in that order.
    for (std::size_t k = 0; k + 1 < std::min(hub.corners.size(), hub.tops.size()); k += 2) {
        const auto& cw = hub.corners[k];
        const auto& ccw = hub.corners[k + 1];
        faces.push_back({{{cw[0], cw[1], hub.bottom}, {ccw[0], ccw[1], hub.bottom}, {ccw[0], ccw[1], hub.tops[k + 1]}, {cw[0], cw[1], hub.tops[k]}}});
    }
    return faces;
}

float WallCeiling::at(float x, float y, float top) const {
    if (gables.empty()) {
        return top;
    }
    // Closing the gable ends of two roofs (a cross gable meeting the main roof's end), it reaches the
    // higher underside, so neither gable is left open.
    float z = -1e9f;
    for (const auto* g : gables) {
        z = std::max(z, g->height(x, y) - g->thickness);
    }
    return z;
}

std::vector<float> WallCeiling::bends(const std::array<float, 2>& p, const std::array<float, 2>& q) const {
    std::vector<float> ts{0, 1};
    for (const auto* r : gables) {
        const auto more = r->bends(p, q);
        ts.insert(ts.end(), more.begin(), more.end());
    }
    std::sort(ts.begin(), ts.end());
    ts.erase(std::unique(ts.begin(), ts.end(), [](float a, float b) { return b - a < 1e-4f; }), ts.end());
    return ts;
}

namespace {

// Whole metres, rounded up, with room for heights a hair over one.
int wholeMetres(float height) { return static_cast<int>(std::ceil(std::clamp(height, 0.0f, 1000.0f) - 1e-3f)); }

} // namespace

int metresHigh(const ThickWall& w) {
    const auto& q = w.q;
    const float top0 = w.toRoof ? w.ceiling.at(q.x0, q.y0, q.top0) : q.top0;
    const float top1 = w.toRoof ? w.ceiling.at(q.x1, q.y1, q.top1) : q.top1;
    return wholeMetres(std::max(top0, top1) - std::min(q.bottom0, q.bottom1));
}

int lightMetres(const ThickWall& w) {
    return w.toRoof || w.foundation ? std::clamp(metresHigh(w), 1, 4) : 3;
}

// Coverings run left to right as seen from their side, once along each segment (a tile, or a tile's
// diagonal) and once over a full storey down from the wall's own top, so short walls such as a
// deck's skirt show the top of it, and the covering carries on where the wall is cut down or raised.
// Walls marked coveringFromBottom (a stage's sides, attic walls) run it up from their bottom instead.
void addThickWall(SceneBuilder& builder, Surfaces& surfaces, const ThickWall& w, int topMaterial, float cutHeight,
                  const std::array<std::optional<LightRect>, 2>* lightRects, int loweredEnds) {
    // BUGFIX: in deep snow walls are cut down above some window sills, and the original leaves the foot of
    // the hidden window's hole in them. Only holes the usual cut height shows, such as doorways, stay here.
    if (loweredEnds == 3 && cutHeight > kCutWallHeight && !(w.leftMask.empty() && w.rightMask.empty()) &&
        !holeBelow(builder, w.left, kCutWallHeight) && !holeBelow(builder, w.right, kCutWallHeight)) {
        ThickWall whole = w;
        whole.left = w.leftCovering;
        whole.right = w.rightCovering;
        whole.leftMask.clear();
        whole.rightMask.clear();
        addThickWall(builder, surfaces, whole, topMaterial, cutHeight, lightRects, loweredEnds);
        return;
    }
    const WallQuad& q = w.q;
    const float dx = q.x1 - q.x0, dy = q.y1 - q.y0, len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0) {
        return;
    }
    const float ux = dx / len, uy = dy / len;
    const float h = w.halfThickness;
    auto along = [&](const std::array<float, 2>& c) { return (c[0] - q.x0) * ux + (c[1] - q.y0) * uy; };
    auto across = [&](float a, float side) {
        return std::array<float, 2>{q.x0 + ux * a + side * uy * h, q.y0 + uy * a - side * ux * h};
    };
    auto lerp = [&](const std::array<float, 2>& c, float z0, float z1, float rise) {
        const float t = std::clamp(along(c) / len, 0.0f, 1.0f);
        return z0 + (z1 - z0) * t + rise * (1 - std::fabs(2 * t - 1));
    };
    auto bottomAt = [&](const std::array<float, 2>& c) { return lerp(c, q.bottom0, q.bottom1, w.bottomRise); };
    auto ownTopAt = [&](const std::array<float, 2>& c) { return lerp(c, q.top0, q.top1, w.topRise); };
    const bool sloped = cutHeight > 0 && (loweredEnds == 1 || loweredEnds == 2);
    const bool cut = cutHeight > 0 && !sloped;
    auto topAt = [&](const std::array<float, 2>& c) {
        const float own = ownTopAt(c);
        auto full = [&](const std::array<float, 2>& p) { return std::max(bottomAt(p), w.ceiling.at(p[0], p[1], ownTopAt(p))); };
        const float low = std::min(own, bottomAt(c) + cutHeight);
        if (!sloped) {
            return cut ? low : full(c);
        }
        // Each side slopes from its own corner, which a joint can place before or past the wall's end.
        const bool left = (c[0] - q.x0) * uy - (c[1] - q.y0) * ux >= 0, fromStart = loweredEnds == 2;
        const auto& corner = fromStart ? (left ? w.leftA : w.rightA) : (left ? w.leftB : w.rightB);
        const float at = along(corner), middle = len / 2;
        const float down = std::fabs(middle - at) > 1e-4f ? std::clamp((along(c) - at) / (middle - at), 0.0f, 1.0f) : 1.0f;
        if (down >= 1) {
            return low;
        }
        const std::array<float, 2> mid{q.x0 + dx / 2, q.y0 + dy / 2};
        const float top = full(corner);
        return top + (std::min(ownTopAt(mid), bottomAt(mid) + cutHeight) - top) * down;
    };
    auto v = [&](const std::array<float, 2>& c, float z) {
        return w.coveringFromBottom ? 1 - (z - bottomAt(c)) / kLevelHeight : (ownTopAt(c) + w.coveringAbove - z) / kLevelHeight;
    };
    // Where the wall's light ends when it is not cut down, and how much of its light-map rect a metre of
    // it takes, counted from the covering's lowest point.
    auto uncutTop = [&](const std::array<float, 2>& c) {
        return w.toRoof ? std::max(bottomAt(c), w.ceiling.at(c[0], c[1], ownTopAt(c))) : ownTopAt(c);
    };
    float lowest = -1e9f, tallest = 0;
    for (const float t : {0.0f, 0.5f, 1.0f}) {
        const std::array<float, 2> c{q.x0 + dx * t, q.y0 + dy * t};
        tallest = std::max(tallest, uncutTop(c) - bottomAt(c));
        if (t != 0.5f) {
            lowest = std::max(lowest, v(c, bottomAt(c)));
        }
    }
    const float lightScale = kLevelHeight / static_cast<float>(std::max(1, wholeMetres(tallest)));
    // Positions along the wall where its top or bottom bends (as distances along it), in order.
    std::vector<float> bends;
    if (!cut && !sloped) {
        for (const float f : w.ceiling.bends({q.x0, q.y0}, {q.x1, q.y1})) {
            bends.push_back(f * len);
        }
    }
    if (sloped || w.bottomRise != 0 || w.topRise != 0) {
        bends.insert(std::lower_bound(bends.begin(), bends.end(), len / 2), len / 2);
    }
    // A line along the wall from a to b: there, and wherever the top bends in between.
    auto points = [&](const std::array<float, 2>& a, const std::array<float, 2>& b) {
        std::vector<std::array<float, 2>> pts{a};
        const float ta = along(a), tb = along(b);
        for (const float t : bends) {
            if (t > ta + 1e-4f && t < tb - 1e-4f) {
                const float k = (t - ta) / (tb - ta);
                pts.push_back({a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k});
            }
        }
        pts.push_back(b);
        return pts;
    };

    // The wall graph's left side faces (dy, -dx).
    const std::array<float, 3> leftNormal{uy, -ux, 0}, rightNormal{-uy, ux, 0};
    for (const bool left : {true, false}) {
        const std::string& name = left ? w.left : w.right;
        const int m = name.empty() ? -1 : builder.material(name);
        if (m < 0) {
            continue;
        }
        // Raised past its own top (closing a gable), a wall shows its covering without door and window
        // holes: the outside one on both sides when it has a room on one side only.
        const bool outsideAbove = w.roomLeft != w.roomRight;
        const std::string& plain = outsideAbove ? (w.roomLeft ? w.rightCovering : w.leftCovering)
                                                : (left ? w.leftCovering : w.rightCovering);
        const int above = plain.empty() ? m : builder.material(plain);
        // Past a segment's ends (where corners are mitred) a mask would wrap around to its other
        // edge and could open a slit there. Masked sides keep to the segment's own part of the texture.
        const bool masked = !(left ? w.leftMask : w.rightMask).empty();
        const auto pts = left ? points(w.leftA, w.leftB) : points(w.rightA, w.rightB);
        // The covering runs once across the side, mitred corners included, its middle at the section's
        // middle.
        const auto fromStart = [&](const std::array<float, 2>& c) { return left ? along(c) : len - along(c); };
        float startAt = fromStart(pts.front()), endAt = fromStart(pts.front());
        for (const auto& c : pts) {
            startAt = std::min(startAt, fromStart(c));
            endAt = std::max(endAt, fromStart(c));
        }
        const float middle = len / 2;
        auto u = [&](const std::array<float, 2>& c) {
            if (masked) {
                return std::clamp(fromStart(c) / len, 0.0f, 1.0f);
            }
            const float d = fromStart(c);
            if (d <= middle) {
                return middle - startAt > 0 ? 0.5f * (d - startAt) / (middle - startAt) : 0.0f;
            }
            return endAt - middle > 0 ? 0.5f + 0.5f * (d - middle) / (endAt - middle) : 1.0f;
        };
        const std::optional<LightRect> rect = lightRects ? (*lightRects)[left ? 0 : 1] : std::nullopt;
        // Light-map coordinates for the vertices a quad just added to `p` (from `first` on).
        auto light = [&](Primitive& p, std::size_t first) {
            if (!rect) {
                return;
            }
            const auto& r = *rect;
            for (std::size_t k = first; k < p.positions.size() / 3; ++k) {
                const std::array<float, 2> c{p.positions[3 * k], p.positions[3 * k + 1]};
                const float t = std::clamp(left ? along(c) / len : 1 - along(c) / len, 0.0f, 1.0f);
                const float below = ownTopAt(c) - p.positions[3 * k + 2];
                if (w.halfWall) {
                    // A half wall shows the foot of a wall face's light: 5.2 texels of the 22 between the
                    // rect's insets, ending 0.2 of a texel past the lower inset, as the game maps it.
                    const float texel = (r[3] - r[1]) / 22;
                    const float up = std::clamp(1 - below / kHalfWallHeight, 0.0f, 1.0f);
                    p.lightUvs.insert(p.lightUvs.end(), {r[0] + t * (r[2] - r[0]), r[3] + texel * (0.2f - 5.2f * up)});
                    continue;
                }
                if (w.stageSide) {
                    // A stage's side shows the foot of a wall face's light, its bottom at the rect's
                    // bottom, as the game maps it.
                    const float up = std::clamp((p.positions[3 * k + 2] - bottomAt(c)) / kLevelHeight, 0.0f, 1.0f);
                    p.lightUvs.insert(p.lightUvs.end(), {r[0] + t * (r[2] - r[0]), r[3] - up * (r[3] - r[1])});
                    continue;
                }
                // A cut wall keeps the light of its full height at its lowered top.
                float z = p.positions[3 * k + 2];
                if (const float stands = topAt(c) - bottomAt(c); (cut || sloped) && stands > 1e-4f) {
                    z = bottomAt(c) + std::clamp((z - bottomAt(c)) / stands, 0.0f, 1.0f) * (uncutTop(c) - bottomAt(c));
                }
                const float up = std::clamp((lowest - v(c, z)) * lightScale, 0.0f, 1.0f);
                p.lightUvs.insert(p.lightUvs.end(), {r[0] + t * (r[2] - r[0]), r[3] - up * (r[3] - r[1])});
            }
        };
        auto piece = [&](const std::array<float, 2>& p, const std::array<float, 2>& n) {
            const float bp = bottomAt(p), bn = bottomAt(n), tp = topAt(p), tn = topAt(n);
            const float op = ownTopAt(p), on = ownTopAt(n);
            // Up to the wall's own top, then any part above it.
            for (const auto& [z0p, z0n, z1p, z1n, material] :
                 {std::tuple{bp, bn, std::min(tp, op), std::min(tn, on), m}, std::tuple{op, on, std::max(tp, op), std::max(tn, on), above}}) {
                if (z1p <= z0p + 1e-4f && z1n <= z0n + 1e-4f) {
                    continue;
                }
                auto& prim = surfaces[material];
                const std::size_t first = prim.positions.size() / 3;
                addQuad(prim, {{{p[0], p[1], z0p}, {n[0], n[1], z0n}, {n[0], n[1], z1n}, {p[0], p[1], z1p}}},
                        left ? leftNormal : rightNormal,
                        {{{u(p), v(p, z0p)}, {u(n), v(n, z0n)}, {u(n), v(n, z1n)}, {u(p), v(p, z1p)}}});
                light(prim, first);
            }
        };
        for (std::size_t k = 0; k + 1 < pts.size(); ++k) {
            const auto& p = pts[k];
            const auto& n = pts[k + 1];
            // Where a roof's underside crosses the wall's own top between the two points, the pieces
            // below and above that top are split there, so neither reaches past the roof's line.
            if (const auto s = topCrossing(topAt(p) - ownTopAt(p), topAt(n) - ownTopAt(n))) {
                const std::array<float, 2> mid{p[0] + (n[0] - p[0]) * *s, p[1] + (n[1] - p[1]) * *s};
                piece(p, mid);
                piece(mid, n);
            } else {
                piece(p, n);
            }
        }
        // The free end on this side's left: the last thickness of the paint, ending at this side.
        const std::size_t end = left ? 0 : 1;
        if (w.coveredEnds && w.thick && !w.joined[end]) {
            const auto& p = left ? w.rightA : w.leftB;
            const auto& n = left ? w.leftA : w.rightB;
            const float out = left ? -1.0f : 1.0f;
            auto& prim = surfaces[m];
            const std::size_t first = prim.positions.size() / 3;
            const float u0 = 1 - 2 * h;
            addQuad(prim, {{{p[0], p[1], bottomAt(p)}, {n[0], n[1], bottomAt(n)}, {n[0], n[1], topAt(n)}, {p[0], p[1], topAt(p)}}},
                    {out * ux, out * uy, 0},
                    {{{u0, v(p, bottomAt(p))}, {1, v(n, bottomAt(n))}, {1, v(n, topAt(n))}, {u0, v(p, topAt(p))}}});
            light(prim, first);
        }
    }
    if (!w.thick) {
        return;
    }
    // A cut-down wall stops at doorways: its top in pieces between them, closed at their edges.
    std::vector<std::array<float, 2>> gaps;
    if (cut) {
        const std::array<float, 2> a{q.x0, q.y0}, b{q.x1, q.y1};
        const float top = (v(a, topAt(a)) + v(b, topAt(b))) / 2, bottom = (v(a, q.bottom0) + v(b, q.bottom1)) / 2;
        for (const auto& g : holes(builder, w.left, top, bottom)) {
            gaps.push_back({g[0] * len, g[1] * len});
        }
        for (const auto& g : holes(builder, w.right, top, bottom)) {
            gaps.push_back({(1 - g[1]) * len, (1 - g[0]) * len});
        }
        std::sort(gaps.begin(), gaps.end());
    }
    // A wall's mask cuts its top too, so a slope doesn't run across a door or window's opening.
    if (sloped) {
        const bool left = !w.leftMask.empty();
        if (const auto mask = faceMask(builder, left ? w.left : w.right)) {
            const int columns = mask->width(), rows = mask->height();
            const float step = len / static_cast<float>(columns);
            for (int i = 0; i < columns; ++i) {
                const float d = (static_cast<float>(i) + 0.5f) * step;
                const std::array<float, 2> c{q.x0 + ux * d, q.y0 + uy * d};
                const float down = v(c, topAt(c));
                if (down < 0 || down >= 1 || !mask->hole(left ? i : columns - 1 - i, static_cast<int>(down * static_cast<float>(rows)))) {
                    continue;
                }
                const float start = static_cast<float>(i) * step;
                if (gaps.empty() || gaps.back()[1] < start - step / 2) {
                    gaps.push_back({start, start});
                }
                gaps.back()[1] = start + step;
            }
        }
    }
    // The pieces of wall left between the doorways (the whole wall when there are none).
    std::vector<std::array<float, 2>> pieces;
    float from = 0;
    constexpr float kTouch = 0.01f;  // a doorway this close to an end reaches it
    for (const auto& g : gaps) {
        if (g[0] > from + kTouch) {
            pieces.push_back({from, g[0]});
        }
        from = std::max(from, g[1]);
    }
    if (from < len - kTouch) {
        pieces.push_back({from, len});
    }
    // A doorway reaching an end of a full wall carries on into the next segment (an arch two tiles
    // wide): that end is left open, or it would stand in the middle of the opening.
    bool openA = false, openB = false;
    if (!cut) {
        const std::array<float, 2> a{q.x0, q.y0}, b{q.x1, q.y1};
        const float bottom = (v(a, q.bottom0) + v(b, q.bottom1)) / 2;
        const float touch = kTouch / len;
        auto reach = [&](float s, float e) {
            openA = openA || s <= touch;
            openB = openB || e >= 1 - touch;
        };
        for (const auto& g : holes(builder, w.left, bottom - 0.05f, bottom)) {
            reach(g[0], g[1]);
        }
        for (const auto& g : holes(builder, w.right, bottom - 0.05f, bottom)) {
            reach(1 - g[1], 1 - g[0]);
        }
    }
    // Each piece's top and its ends: the wall's own ends (where walls join they are inside the
    // walls, and show when the neighbor is cut down) or a doorway's sides.
    for (const auto& [s, e] : pieces) {
        const bool atA = s <= kTouch, atB = e >= len - kTouch;
        std::vector<std::array<float, 2>> l{atA ? w.leftA : across(s, 1)}, r{atA ? w.rightA : across(s, -1)};
        for (const float t : bends) {
            if (t > s + 1e-4f && t < e - 1e-4f) {
                l.push_back(across(t, 1));
                r.push_back(across(t, -1));
            }
        }
        l.push_back(atB ? w.leftB : across(e, 1));
        r.push_back(atB ? w.rightB : across(e, -1));
        for (std::size_t k = 0; k + 1 < l.size(); ++k) {
            addQuad(surfaces[topMaterial], {{{l[k][0], l[k][1], topAt(l[k])}, {l[k + 1][0], l[k + 1][1], topAt(l[k + 1])},
                                     {r[k + 1][0], r[k + 1][1], topAt(r[k + 1])}, {r[k][0], r[k][1], topAt(r[k])}}},
                    {0, 0, 1}, {{{l[k][0], l[k][1]}, {l[k + 1][0], l[k + 1][1]}, {r[k + 1][0], r[k + 1][1]}, {r[k][0], r[k][1]}}});
        }
        for (const auto& [lp, rp, out] : {std::tuple{l.front(), r.front(), -1.0f}, std::tuple{l.back(), r.back(), 1.0f}}) {
            const bool atEnd = out < 0 ? atA : atB;
            if ((out < 0 ? atA && openA : atB && openB) || (sloped && !atEnd)) {
                continue;
            }
            // Where another wall joins, it covers the end up to the height walls are cut down to. Only
            // above it can the end show (when the other wall is cut down and this one isn't).
            const bool joined = atEnd && w.joined[out < 0 ? 0 : 1];
            if ((joined && (cut || sloped)) || (atEnd && !joined && w.coveredEnds)) {
                continue;
            }
            // Where a window or door runs on past the segment's end, the end stays open over its rows
            // (or it would stand in the middle of the opening).
            std::vector<std::array<float, 2>> open;
            if (atEnd) {
                for (const auto& g : endHoles(builder, w.left, out > 0)) {
                    open.push_back(g);
                }
                for (const auto& g : endHoles(builder, w.right, out < 0)) {
                    open.push_back(g);
                }
                std::sort(open.begin(), open.end());
            }
            auto cap = [&](float v0, float v1) {
                const float lt = std::min(topAt(lp), ownTopAt(lp) - v0 * kLevelHeight), rt = std::min(topAt(rp), ownTopAt(rp) - v0 * kLevelHeight);
                const float above = joined ? w.cutHeight : 0;
                const float lb = std::max(bottomAt(lp) + above, ownTopAt(lp) - v1 * kLevelHeight);
                const float rb = std::max(bottomAt(rp) + above, ownTopAt(rp) - v1 * kLevelHeight);
                if (lt <= lb + 1e-4f && rt <= rb + 1e-4f) {
                    return;
                }
                // With the top's material (the game builds a wall's sides and its top piece only).
                addQuad(surfaces[topMaterial], {{{lp[0], lp[1], lb}, {rp[0], rp[1], rb}, {rp[0], rp[1], rt}, {lp[0], lp[1], lt}}},
                        {out * ux, out * uy, 0}, {{{0, lb}, {2 * h, rb}, {2 * h, rt}, {0, lt}}});
            };
            constexpr float kAll = 1000;  // far past the wall's top and bottom
            float row = -kAll;
            for (const auto& g : open) {
                if (g[0] > row) {
                    cap(row, g[0]);
                }
                row = std::max(row, g[1]);
            }
            cap(row, kAll);
        }
    }
}

} // namespace ts2::scene
