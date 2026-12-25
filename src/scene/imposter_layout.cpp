#include "scene/imposter_layout.hpp"

#include "content/wall_manager.hpp"
#include "diag/log.hpp"
#include "formats/scenegraph.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/imposter_bake.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_shadow.hpp"
#include "scene/roof_plan.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <tuple>

namespace ts2::scene {

namespace {

constexpr int kSide = static_cast<int>(kImposterSide);
// A panel's picture has this many texels a tile, with a texel around it.
constexpr int kTexelsPerTile = 8;
constexpr int kPadding = 1;
// A longer or higher panel wouldn't fit into a texture.
constexpr int kMostTiles = (kSide - 2 * kPadding) / kTexelsPerTile;
// The square a picture from above covers, and the squares a floor cut is divided into, in tiles.
constexpr int kTopTiles = 64;
constexpr float kPerTile = 1.0f / static_cast<float>(kTopTiles);
constexpr int kCellTiles = 4;
constexpr int kCellTexels = kSide * kCellTiles / kTopTiles;
constexpr float kStageHeight = 0.75f;
// The style of a stage's sides.
constexpr std::uint32_t kStageStyle = 301;
// A wall under a gable's end stops this far below the roof's top.
constexpr float kUnderRoof = 0.25f;
// A lot has at most a few thousand wall sections. More come from a broken file.
constexpr std::size_t kMostWalls = 65536;

using Corner = std::array<float, 2>;

// The wall sections of one graph, each both ways round (2n and 2n + 1), and how they follow each other.
struct Sections {
    std::vector<content::WallSegment> ways;
    std::vector<int> next;      // the next one round the corner each starts from
    std::vector<int> previous;  // and the one before it

    explicit Sections(const wallgraph::WallGraph& graph) {
        const wallgraph::PointIndex point(graph);
        using Key = std::tuple<std::int32_t, float, float, float, float>;
        std::map<Key, int> at;
        std::set<std::tuple<std::int32_t, float, float>> corners;
        for (const auto& wall : graph.walls) {
            const auto* a = point(wall.from);
            const auto* b = point(wall.to);
            if (a == nullptr || b == nullptr || a->level != b->level || ways.size() / 2 >= kMostWalls || !content::usableCoordinate(a->x) ||
                !content::usableCoordinate(a->y) || !content::usableCoordinate(b->x) || !content::usableCoordinate(b->y) ||
                (a->x == b->x && a->y == b->y)) {
                continue;  // a broken file's section, or one without length, whose two ways would be the same
            }
            const content::WallSegment segment{a->x, a->y, b->x, b->y, a->level};
            if (!at.try_emplace({a->level, a->x, a->y, b->x, b->y}, static_cast<int>(ways.size())).second ||
                !at.try_emplace({a->level, b->x, b->y, a->x, a->y}, static_cast<int>(ways.size()) + 1).second) {
                continue;
            }
            ways.push_back(segment);
            ways.push_back(segment.reversed());
            corners.insert({a->level, a->x, a->y});
            corners.insert({a->level, b->x, b->y});
        }
        next.assign(ways.size(), -1);
        previous.assign(ways.size(), -1);
        const content::WallLayer layer(graph);
        for (const auto& [level, x, y] : corners) {
            std::vector<int> ring;
            for (const auto& s : layer.segmentsAt(x, y, level)) {
                if (const auto found = at.find({level, s.ax, s.ay, s.bx, s.by}); found != at.end()) {
                    ring.push_back(found->second);
                }
            }
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const int after = ring[(i + 1) % ring.size()];
                next[static_cast<std::size_t>(ring[i])] = after;
                previous[static_cast<std::size_t>(after)] = ring[i];
            }
        }
    }

    // The section that follows on the same side of the wall, and the one that leads to it.
    int following(int way) const { return previous[static_cast<std::size_t>(way ^ 1)]; }
    int leading(int way) const {
        const int n = next[static_cast<std::size_t>(way)];
        return n < 0 ? -1 : n ^ 1;
    }
    bool sameDirection(int a, int b) const {
        const auto &p = ways[static_cast<std::size_t>(a)], &q = ways[static_cast<std::size_t>(b)];
        const float ax = p.bx - p.ax, ay = p.by - p.ay, bx = q.bx - q.ax, by = q.by - q.ay;
        return std::abs(std::atan2(ay, ax) - std::atan2(by, bx)) < 1e-4f;
    }
};

// The line through a gable's end.
struct GableEnd {
    const LotRoof* roof = nullptr;
    Corner a{}, b{};
    bool holds(const Corner& p) const {
        const float across = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
        return std::abs(across) < 1e-3f && roof->inGrid(p[0], p[1]);
    }
};

class PanelMaker {
public:
    PanelMaker(const content::Lot& lot, const RoofHeights& roofs, const ImposterWallStyles& styles) : lot_(lot), heights_(lot), styles_(styles) {
        for (const auto& roof : roofs.all()) {
            for (const auto& end : roofEnds(roof)) {
                gables_.push_back({&roof, {end.ax, end.ay}, {end.bx, end.by}});
            }
        }
    }

    // `styleOf` gives a section's style. With `stages`, sections that a wall bearing load or a half wall
    // stands on have no panel.
    void add(const wallgraph::WallGraph& graph, const std::function<std::uint32_t(const content::WallSegment&)>& styleOf, bool stages) {
        const Sections sections(graph);
        std::vector<std::uint8_t> used(sections.ways.size(), 0);
        for (std::size_t first = 0; first < sections.ways.size(); ++first) {
            const auto own = style(styleOf(sections.ways[first]));
            if (stages && (own.bearsLoad || own.halfWall)) {
                continue;
            }
            int way = static_cast<int>(first);
            for (std::size_t turns = 0; turns < sections.ways.size(); ++turns) {
                if (used[static_cast<std::size_t>(way)] == 0) {
                    place(merged(sections, way, used, styleOf));
                }
                way = sections.next[static_cast<std::size_t>(way)];
                if (way < 0 || way == static_cast<int>(first)) {
                    break;
                }
            }
        }
    }

    std::vector<ImposterPanel> take() { return std::move(panels_); }

private:
    using StyleOf = std::function<std::uint32_t(const content::WallSegment&)>;

    ImposterWallStyle style(std::uint32_t id) const { return styles_(id).value_or(ImposterWallStyle{}); }

    float floorAt(const Corner& p, std::int32_t level) const { return heights_.corner(content::gridIndex(lot_, level), p[0], p[1]); }

    // The top of a wall of this style at one of its ends.
    float topAt(const Corner& p, std::int32_t level, const ImposterWallStyle& style) const {
        // Under a gable's end it reaches up to the roof that stands on its own storey.
        std::optional<float> gable;
        for (const auto& g : gables_) {
            if (level >= 0 && g.roof->level == level && g.holds(p)) {
                gable = std::max(gable.value_or(0.0f), g.roof->heightFrom(p[0], p[1], level));
            }
        }
        if (gable) {
            return *gable - kUnderRoof;
        }
        if (style.fence) {
            return floorAt(p, level) + style.height;
        }
        if (style.stageSide) {
            return floorAt(p, level) + kStageHeight;
        }
        return floorAt(p, level + 1);
    }

    // The panel of a section and the ones straight on from it, first those before it, then those after.
    ImposterPanel merged(const Sections& sections, int way, std::vector<std::uint8_t>& used, const StyleOf& styleOf) const {
        ImposterPanel panel;
        const auto start = sections.ways[static_cast<std::size_t>(way)];
        panel.from = {start.ax, start.ay};
        panel.to = {start.bx, start.by};
        panel.level = start.level;
        const auto own = style(styleOf(start));
        panel.bottom = std::min(floorAt(panel.from, start.level), floorAt(panel.to, start.level));
        panel.top = std::max(topAt(panel.from, start.level, own), topAt(panel.to, start.level, own));
        used[static_cast<std::size_t>(way)] = 1;
        for (const bool before : {true, false}) {
            int at = way;
            while (panel.sections < kMostTiles) {
                at = before ? sections.leading(at) : sections.following(at);
                if (at < 0 || used[static_cast<std::size_t>(at)] != 0 || !sections.sameDirection(way, at)) {
                    break;
                }
                const auto& s = sections.ways[static_cast<std::size_t>(at)];
                Corner& end = before ? panel.from : panel.to;
                end = before ? Corner{s.ax, s.ay} : Corner{s.bx, s.by};
                panel.bottom = std::min(panel.bottom, floorAt(end, s.level));
                panel.top = std::max(panel.top, topAt(end, s.level, style(styleOf(s))));
                used[static_cast<std::size_t>(at)] = 1;
                ++panel.sections;
            }
        }
        return panel;
    }

    // Packs a panel, one higher than a texture in pieces.
    void place(const ImposterPanel& panel) {
        const float height = panel.top - panel.bottom;
        constexpr float kMostHeight = static_cast<float>(kMostTiles);
        // A broken file's heights could ask for millions of pieces.
        constexpr float kHighest = 1024;
        if (!(height > -1 && height <= kHighest)) {
            return;
        }
        if (height <= kMostHeight) {
            pack(panel);
            return;
        }
        const int pieces = static_cast<int>(std::ceil(height / kMostHeight));
        for (int i = 0; i < pieces; ++i) {
            ImposterPanel piece = panel;
            piece.bottom = panel.bottom + static_cast<float>(i) * kMostHeight;
            piece.top = std::min(piece.bottom + kMostHeight, panel.top);
            pack(piece);
        }
    }

    void pack(ImposterPanel panel) {
        const int width = panel.sections * kTexelsPerTile + 2 * kPadding;
        const int height = static_cast<int>(std::ceil(panel.top - panel.bottom)) * kTexelsPerTile + 2 * kPadding;
        if (width > kSide || height > kSide) {
            return;
        }
        std::optional<std::array<int, 2>> at;
        std::size_t page = 0;
        while (page < pages_.size() && !(at = pages_[page].add(width, height))) {
            ++page;
        }
        if (!at) {
            pages_.emplace_back(kSide);
            at = pages_[page].add(width, height);
        }
        constexpr float kTexel = 1.0f / static_cast<float>(kSide);
        panel.page = static_cast<int>(page);
        panel.picture = {static_cast<float>((*at)[0] + kPadding) * kTexel, static_cast<float>((*at)[1] + kPadding) * kTexel,
                         static_cast<float>((*at)[0] + width - kPadding) * kTexel, static_cast<float>((*at)[1] + height - kPadding) * kTexel};
        panels_.push_back(panel);
    }

    const content::Lot& lot_;
    Heights heights_;
    const ImposterWallStyles& styles_;
    std::vector<GableEnd> gables_;
    std::vector<RectPacker> pages_;
    std::vector<ImposterPanel> panels_;
};

void addVertex(LotImposter::Part& part, float x, float y, float z, float u, float v) {
    part.vertices.insert(part.vertices.end(), {x, y, z, u, v, u, v});
}

// The corners of the tiles an imposter shows, the last ones included: the lot without the 10 tiles along
// each side with a road, where the sidewalk is.
struct TileBounds {
    int minX = 0, minY = 0, maxX = 0, maxY = 0;
};

TileBounds boundsOf(const content::Lot& lot, std::uint8_t roadSides) {
    constexpr int kRoadTiles = 10;
    TileBounds out;
    if (lot.worldBounds) {
        const auto& b = *lot.worldBounds;
        out = {std::clamp(b.minX, 0, kTopTiles), std::clamp(b.minY, 0, kTopTiles), std::clamp(b.maxX, -1, kTopTiles - 1) + 1,
               std::clamp(b.maxY, -1, kTopTiles - 1) + 1};
    } else if (const auto grid = lot.grids.find(content::kFloorHeightGridInstance); grid != lot.grids.end()) {
        out = {0, 0, std::clamp(static_cast<int>(grid->second.width) - 1, 0, kTopTiles), std::clamp(static_cast<int>(grid->second.height) - 1, 0, kTopTiles)};
    }
    out.minX += (roadSides & 1) != 0 ? kRoadTiles : 0;
    out.maxY -= (roadSides & 2) != 0 ? kRoadTiles : 0;
    out.maxX -= (roadSides & 4) != 0 ? kRoadTiles : 0;
    out.minY += (roadSides & 8) != 0 ? kRoadTiles : 0;
    return out;
}

// Heights in order, where two within half a tile count as one and the first one put in stays.
class CutHeights {
public:
    void add(float h) { heights_.insert(h); }
    std::vector<float> all() const {
        // Each is drawn, and only a broken file has more than the highest lot.
        constexpr std::size_t kMost = 256;
        std::vector<float> out(heights_.begin(), heights_.end());
        out.resize(std::min(out.size(), kMost));
        return out;
    }

private:
    struct Before {
        bool operator()(float a, float b) const { return a < b - 0.5f; }
    };
    std::set<float, Before> heights_;
};

} // namespace

RectPacker::RectPacker(int side) { spaces_.push_back({{0, 0, side, side}, -1, -1, false}); }

std::optional<std::array<int, 2>> RectPacker::add(int width, int height) {
    if (width <= 0 || height <= 0) {
        return std::nullopt;
    }
    std::vector<int> waiting{0};
    while (!waiting.empty()) {
        const auto n = static_cast<std::size_t>(waiting.back());
        waiting.pop_back();
        const auto rect = spaces_[n].rect;
        const int spareWidth = rect[2] - rect[0] - width, spareHeight = rect[3] - rect[1] - height;
        if (spareWidth < 0 || spareHeight < 0) {
            continue;
        }
        if (spaces_[n].first >= 0) {
            waiting.push_back(spaces_[n].second);
            waiting.push_back(spaces_[n].first);
            continue;
        }
        if (spaces_[n].taken) {
            continue;
        }
        if (spareWidth == 0 && spareHeight == 0) {
            spaces_[n].taken = true;
            return std::array<int, 2>{rect[0], rect[1]};
        }
        auto first = rect, second = rect;
        if (spareHeight < spareWidth) {
            first[2] = second[0] = rect[0] + width;
        } else {
            first[3] = second[1] = rect[1] + height;
        }
        spaces_[n].first = static_cast<int>(spaces_.size());
        spaces_[n].second = spaces_[n].first + 1;
        spaces_.push_back({first, -1, -1, false});
        spaces_.push_back({second, -1, -1, false});
        // The first part always takes it, whole or cut once more.
        waiting = {spaces_[n].first};
    }
    return std::nullopt;
}

std::vector<ImposterPanel> imposterPanels(const content::Lot& lot, const RoofHeights& roofs, const ImposterWallStyles& styles) {
    PanelMaker maker(lot, roofs, styles);
    std::map<std::int32_t, std::uint32_t> styleById;
    for (const auto& c : lot.savedWallCoverings) {
        styleById.try_emplace(c.wall, c.type);
    }
    using Key = std::tuple<std::int32_t, float, float, float, float>;
    std::map<Key, std::uint32_t> styleAt;
    const auto styleOf = [&](const content::WallSegment& s) {
        const auto found = styleAt.find({s.level, s.ax, s.ay, s.bx, s.by});
        return found != styleAt.end() ? found->second : kStageStyle;
    };
    if (const auto walls = lot.wallLayers.find(content::kWallGraphInstance); walls != lot.wallLayers.end()) {
        const wallgraph::PointIndex point(walls->second);
        for (const auto& wall : walls->second.walls) {
            const auto *a = point(wall.from), *b = point(wall.to);
            const auto style = styleById.find(wall.id);
            if (a != nullptr && b != nullptr && style != styleById.end()) {
                styleAt[{a->level, a->x, a->y, b->x, b->y}] = style->second;
                styleAt[{a->level, b->x, b->y, a->x, a->y}] = style->second;
            }
        }
        maker.add(walls->second, styleOf, false);
    }
    if (lot.stageWalls) {
        maker.add(*lot.stageWalls, styleOf, true);
    }
    return maker.take();
}

std::vector<float> imposterCuts(const content::Lot& lot, std::uint8_t roadSides, const std::vector<ImposterPanel>& panels) {
    CutHeights cuts;
    for (const auto& panel : panels) {
        cuts.add(panel.bottom);
        cuts.add(panel.top);
    }
    const Heights heights(lot);
    const int ground = content::groundGridLevel(lot);
    const auto bounds = boundsOf(lot, roadSides);
    float low = 0, high = 0;
    for (int y = bounds.minY; y <= bounds.maxY; ++y) {
        for (int x = bounds.minX; x <= bounds.maxX; ++x) {
            const float h = heights.corner(ground, static_cast<float>(x), static_cast<float>(y));
            // Heights beyond these come from a broken file.
            if (h > -1024 && h < 1024) {
                low = std::min(low, h);
                high = std::max(high, h);
            }
        }
    }
    constexpr float kStorey = 3;
    if (const auto grid = lot.grids.find(content::kFloorHeightGridInstance); grid != lot.grids.end()) {
        high += static_cast<float>(std::clamp(static_cast<int>(grid->second.levels) - 1 - ground, 0, 64)) * kStorey;
    }
    low = std::ceil(low);
    high = std::ceil(high);
    cuts.add(low);
    cuts.add(high);
    for (float h = low; h < high; h += 1.0f) {
        cuts.add(h);
    }
    return cuts.all();
}

std::vector<LotImposter::Part> imposterWallParts(const std::vector<ImposterPanel>& panels) {
    std::map<int, LotImposter::Part> pages;
    for (const auto& p : panels) {
        auto& part = pages[p.page];
        part.texture = "walls_" + std::to_string(p.page);
        const auto at = static_cast<std::uint32_t>(part.vertices.size() / 7);
        addVertex(part, p.from[0], p.from[1], p.bottom, p.picture[0], p.picture[3]);
        addVertex(part, p.to[0], p.to[1], p.bottom, p.picture[2], p.picture[3]);
        addVertex(part, p.from[0], p.from[1], p.top, p.picture[0], p.picture[1]);
        addVertex(part, p.to[0], p.to[1], p.top, p.picture[2], p.picture[1]);
        part.indices.insert(part.indices.end(), {at, at + 1, at + 3, at, at + 3, at + 2});
    }
    std::vector<LotImposter::Part> out;
    for (auto& [page, part] : pages) {
        out.push_back(std::move(part));
    }
    return out;
}

std::vector<LotImposter::Part> imposterSlices(const std::vector<ImposterCut>& cuts) {
    std::vector<RectPacker> pages;
    std::vector<LotImposter::Part> parts;
    for (const auto& cut : cuts) {
        const auto& picture = cut.picture;
        if (picture.width != static_cast<unsigned>(kSide) || picture.height != static_cast<unsigned>(kSide) ||
            picture.rgba.size() < std::size_t{4} * kSide * kSide) {
            continue;
        }
        for (int row = 0; row < kSide / kCellTexels; ++row) {
            for (int column = 0; column < kSide / kCellTexels; ++column) {
                bool shows = false;
                for (int y = row * kCellTexels; y < (row + 1) * kCellTexels && !shows; ++y) {
                    const auto from = picture.rgba.begin() + static_cast<std::ptrdiff_t>((y * kSide + column * kCellTexels) * 4);
                    shows = std::any_of(from, from + kCellTexels * 4, [](std::uint8_t c) { return c != 0; });
                }
                if (!shows) {
                    continue;
                }
                constexpr int kPacked = kCellTexels + 2 * kPadding;
                std::optional<std::array<int, 2>> at;
                std::size_t page = 0;
                while (page < pages.size() && !(at = pages[page].add(kPacked, kPacked))) {
                    ++page;
                }
                if (!at) {
                    pages.emplace_back(kSide);
                    parts.emplace_back();
                    parts.back().kind = PaintedTerrain::ImposterPart::Kind::Slice;
                    parts.back().texture = "slices_" + std::to_string(page);
                    at = pages[page].add(kPacked, kPacked);
                }
                constexpr float kTexel = 1.0f / static_cast<float>(kSide);
                const float u0 = static_cast<float>((*at)[0] + kPadding) * kTexel, v0 = static_cast<float>((*at)[1] + kPadding) * kTexel;
                const float u1 = u0 + kCellTexels * kTexel, v1 = v0 + kCellTexels * kTexel;
                // The picture's first row is the far side of the square, where y is highest.
                const auto x0 = static_cast<float>(column * kCellTiles), x1 = x0 + kCellTiles;
                const auto y1 = static_cast<float>(kTopTiles - row * kCellTiles), y0 = y1 - kCellTiles;
                auto& part = parts[page];
                const auto n = static_cast<std::uint32_t>(part.vertices.size() / 7);
                addVertex(part, x0, y0, cut.height, u0, v1);
                addVertex(part, x1, y0, cut.height, u1, v1);
                addVertex(part, x0, y1, cut.height, u0, v0);
                addVertex(part, x1, y1, cut.height, u1, v0);
                part.indices.insert(part.indices.end(), {n, n + 1, n + 3, n, n + 3, n + 2, n, n + 3, n + 1, n, n + 2, n + 3});
            }
        }
    }
    return parts;
}

namespace {

constexpr std::uint32_t kResourceNode = 0xE519C933;
constexpr const char* kFar = "LOD90";

// Whether a model's levels of detail ("LODs" of its game data, "15,90") hold 90.
bool showsFarAway(const std::vector<std::uint8_t>& resourceNode) {
    for (const auto& list : scenegraph::parseDataLists(resourceNode)) {
        const auto* levels = list.name == "GameData" ? list.find("LODs") : nullptr;
        if (levels == nullptr) {
            continue;
        }
        std::size_t at = 0;
        while (at < levels->text.size()) {
            const std::size_t end = std::min(levels->text.find(',', at), levels->text.size());
            if (std::atoi(levels->text.substr(at, end - at).c_str()) == 90) {
                return true;
            }
            at = end + 1;
        }
    }
    return false;
}

} // namespace

std::vector<ImposterObject> imposterObjects(Assets& assets, const Scene& scene) {
    std::vector<ImposterObject> out;
    // What a model shows as: its far model, itself, or nothing.
    std::map<std::string, std::string> shownAs;
    for (const auto& object : scene.placedObjects) {
        if (object.model.empty() || object.instance >= scene.instances.size()) {
            continue;
        }
        const auto [known, fresh] = shownAs.try_emplace(object.model);
        if (fresh) {
            try {
                const auto node = assets.byName(kResourceNode, object.model + "_cres");
                if (node && showsFarAway(*node)) {
                    known->second = assets.byName(kResourceNode, object.model + kFar + "_cres") ? object.model + kFar : object.model;
                }
            } catch (const std::exception& ex) {
                diag::warnOnce("imposter: " + object.model + ": " + ex.what());
            }
        }
        if (known->second.empty()) {
            continue;
        }
        ImposterObject& shown = out.emplace_back();
        shown.model = known->second;
        shown.place = scene.instances[object.instance].transform;
        for (auto chosen : object.chosen) {
            // A far model's parts and their recolours are named after the parts they stand for.
            if (shown.model != object.model) {
                if (const auto part = chosen.material.find("_" + chosen.group); part != std::string::npos) {
                    chosen.material.insert(part + 1 + chosen.group.size(), kFar);
                }
                chosen.group += kFar;
            }
            shown.overrides.push_back(std::move(chosen));
        }
    }
    return out;
}

namespace {

// The ground, through a corner every 10 tiles.
std::optional<LotImposter::Part> groundPart(const content::Lot& lot, std::uint8_t roadSides) {
    constexpr int kStep = 10;
    const auto b = boundsOf(lot, roadSides);
    if (b.maxX <= b.minX || b.maxY <= b.minY) {
        return std::nullopt;
    }
    const auto stops = [](int from, int to) {
        std::vector<int> out;
        for (int v = from; v < to; v += kStep) {
            out.push_back(v);
        }
        out.push_back(to);
        return out;
    };
    const Heights heights(lot);
    const int ground = content::groundGridLevel(lot);
    LotImposter::Part part;
    part.kind = PaintedTerrain::ImposterPart::Kind::Terrain;
    part.texture = "terrain";
    part.lightMap = "terrainLmap";
    const auto xs = stops(b.minX, b.maxX), ys = stops(b.minY, b.maxY);
    for (const int y : ys) {
        for (const int x : xs) {
            const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
            addVertex(part, fx, fy, heights.corner(ground, fx, fy), fx * kPerTile, 1 - fy * kPerTile);
        }
    }
    const auto across = static_cast<std::uint32_t>(xs.size());
    for (std::uint32_t row = 0; row + 1 < ys.size(); ++row) {
        for (std::uint32_t column = 0; column + 1 < across; ++column) {
            const std::uint32_t at = row * across + column;
            part.indices.insert(part.indices.end(), {at, at + 1, at + across + 1, at, at + across + 1, at + across});
        }
    }
    return part;
}

// The roofs' upper sides, a little above the roofs as the game has them.
std::optional<LotImposter::Part> roofPart(const Scene& scene) {
    // The game raises them this far over a roof's slope. The roof's own thickness is over it too.
    constexpr float kOverSlope = 0.275f, kThickness = 0.08f;
    LotImposter::Part part;
    part.kind = PaintedTerrain::ImposterPart::Kind::Roof;
    part.texture = "roofs";
    for (const auto& instance : scene.instances) {
        if (instance.part != Part::Roof || instance.name != "roof" || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
            continue;
        }
        for (const auto& surface : scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            const auto& p = surface.positions;
            for (std::size_t i = 0; i + 2 < surface.indices.size(); i += 3) {
                const std::size_t a = std::size_t{surface.indices[i]} * 3, b = std::size_t{surface.indices[i + 1]} * 3, c = std::size_t{surface.indices[i + 2]} * 3;
                if (std::max({a, b, c}) + 2 >= p.size() || (p[b] - p[a]) * (p[c + 1] - p[a + 1]) - (p[b + 1] - p[a + 1]) * (p[c] - p[a]) <= 1e-4f) {
                    continue;
                }
                const auto first = static_cast<std::uint32_t>(part.vertices.size() / 7);
                for (const std::size_t v : {a, b, c}) {
                    addVertex(part, p[v], p[v + 1], p[v + 2] + kOverSlope - kThickness, p[v] * kPerTile, 1 - p[v + 1] * kPerTile);
                }
                part.indices.insert(part.indices.end(), {first, first + 1, first + 2});
            }
        }
    }
    return part.indices.empty() ? std::nullopt : std::optional(std::move(part));
}

} // namespace

ImposterPlan planImposter(Assets& assets, const content::Lot& lot, const Scene& scene, std::uint8_t roadSides) {
    SceneBuilder models(assets);
    std::map<std::uint32_t, float> heights;  // each fence's
    const ImposterWallStyles styles = [&](std::uint32_t id) -> std::optional<ImposterWallStyle> {
        if (const auto* fence = assets.fence(id)) {
            const auto [height, fresh] = heights.try_emplace(id, 0.0f);
            if (fresh) {
                if (const std::string& model = fence->post.empty() ? fence->rail : fence->post; !model.empty()) {
                    (void)models.model(model, {});
                }
                height->second = lotshadow::fenceTop(models.scene(), fence->post, fence->rail);
            }
            return ImposterWallStyle{true, fence->halfWall, false, fence->bearsLoad, height->second};
        }
        const auto style = assets.buildScripts().wallStyles.find(id);
        if (style == assets.buildScripts().wallStyles.end()) {
            return std::nullopt;
        }
        return ImposterWallStyle{false, false, id == kStageStyle, style->second.bearsLoad, 0};
    };
    ImposterPlan plan;
    const RoofHeights roofs(lot, assets.pagodaTuning());
    const auto panels = imposterPanels(lot, roofs, styles);
    plan.imposter.parts = imposterWallParts(panels);
    if (auto ground = groundPart(lot, roadSides)) {
        plan.imposter.parts.push_back(std::move(*ground));
    }
    if (auto roof = roofPart(scene)) {
        plan.imposter.parts.push_back(std::move(*roof));
    }
    plan.cuts = imposterCuts(lot, roadSides, panels);
    plan.objects = imposterObjects(assets, scene);
    return plan;
}

} // namespace ts2::scene
