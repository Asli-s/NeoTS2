#include "content/building_value.hpp"

#include "content/added_packages.hpp"
#include "content/covering_catalog.hpp"
#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "content/ui_data.hpp"
#include "content/wall_manager.hpp"
#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace ts2::content {

namespace {

// A catalog text's price, string 3N for text index N. None without an index or the string.
std::optional<std::int32_t> priceAt(const std::vector<std::string>& texts, int textIndex) {
    const auto at = static_cast<std::size_t>(std::max(textIndex, 0)) * 3;
    if (textIndex < 0 || at >= texts.size()) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(std::strtol(texts[at].c_str(), nullptr, 10));
}

// The price of the covering a lot names by GUID, in hex. The patterns of the game's scripts, such as
// the blank wall and a deck's own floor, have names instead and cost nothing. Neither does a covering
// the catalog lacks, which the game charges as the default one.
std::int32_t coveringPrice(const std::map<std::uint32_t, std::int32_t>& prices, const std::string& pattern) {
    std::uint32_t guid = 0;
    const char* end = pattern.data() + pattern.size();
    const auto [stop, error] = std::from_chars(pattern.data(), end, guid, 16);
    const auto found = error == std::errc() && stop == end ? prices.find(guid) : prices.end();
    return found != prices.end() ? found->second : 0;
}

constexpr std::uint32_t kWallGraph = 24, kStageStyle = 301;
constexpr std::size_t kQuartersPerTile = 4;

// A section's corners and level, the same for both ways round.
using SectionKey = std::tuple<std::int32_t, float, float, float, float>;
SectionKey sectionKey(const WallSegment& s) {
    const bool forward = std::pair(s.ax, s.ay) <= std::pair(s.bx, s.by);
    return forward ? SectionKey{s.level, s.ax, s.ay, s.bx, s.by} : SectionKey{s.level, s.bx, s.by, s.ax, s.ay};
}

struct Section {
    WallSegment segment;
    const walllayer::Entry* covering = nullptr;  // none when the layer lacks it
};

std::vector<Section> sectionsOf(const wallgraph::WallGraph& graph, const std::vector<walllayer::Entry>& coverings) {
    std::unordered_map<std::uint32_t, const walllayer::Entry*> byWall;
    for (const auto& c : coverings) {
        byWall.try_emplace(c.wall, &c);
    }
    const wallgraph::PointIndex point(graph);
    std::vector<Section> out;
    out.reserve(graph.walls.size());
    for (const auto& wall : graph.walls) {
        const auto* from = point(wall.from);
        const auto* to = point(wall.to);
        if (from != nullptr && to != nullptr && usableCoordinate(from->x) && usableCoordinate(from->y) && usableCoordinate(to->x) &&
            usableCoordinate(to->y)) {
            const auto found = byWall.find(static_cast<std::uint32_t>(wall.id));
            out.push_back({{from->x, from->y, to->x, to->y, from->level}, found != byWall.end() ? found->second : nullptr});
        }
    }
    return out;
}

const array3d::Array3D* gridOf(const Lot& lot, std::uint32_t instance, std::size_t elementSize) {
    const auto found = lot.grids.find(instance);
    return found != lot.grids.end() && found->second.elementSize == elementSize ? &found->second : nullptr;
}

class Sum {
public:
    Sum(const Lot& lot, const BuildScripts& scripts, const BuildingPrices& prices)
        : lot_(lot), scripts_(scripts), prices_(prices), bounds_(*lot.worldBounds), regions_(gridOf(lot, kPlatformRegionGridInstance, 16)),
          floors_(gridOf(lot, kFloorGridInstance, 8)), patterns_(lot), lockedTiles_(gridOf(lot, kLockedTileGridInstance, 1)) {}

    // The walls Build mode draws, then the sides of split-level platforms. A side with a wall or half
    // wall on it counts as that wall, so the wall's price comes twice.
    std::int64_t walls() const {
        std::int64_t sum = 0;
        std::map<SectionKey, std::uint32_t> styles;
        if (const auto graph = lot_.wallLayers.find(kWallGraph); graph != lot_.wallLayers.end()) {
            for (const auto& s : sectionsOf(graph->second, lot_.savedWallCoverings)) {
                if (s.covering != nullptr) {
                    styles.try_emplace(sectionKey(s.segment), s.covering->type);
                    sum += wall(s, s.covering->type, lot_.wallPatterns);
                }
            }
        }
        if (lot_.stageWalls) {
            for (const auto& s : sectionsOf(*lot_.stageWalls, lot_.stageWallCoverings)) {
                const auto drawn = styles.find(sectionKey(s.segment));
                sum += wall(s, drawn != styles.end() ? drawn->second : kStageStyle, lot_.stageWallPatterns);
            }
        }
        return sum;
    }

    // The sum of every quarter's covering and platform, before it is divided by the quarters of a tile.
    std::int64_t quarters() const {
        std::map<std::uint16_t, std::int32_t> floorPrices;
        for (const auto& [id, entry] : lot_.floorPatterns) {
            floorPrices.emplace(id, coveringPrice(prices_.floorCoverings, entry.name));
        }
        std::int64_t sum = 0;
        unlockedTile([&](std::int32_t level, std::int32_t x, std::int32_t y) {
            for (std::size_t q = 0; q < kQuartersPerTile; ++q) {
                if (const std::uint16_t id = patterns_.pattern(level, x, y, q); id != 0) {
                    const auto price = floorPrices.find(id);
                    sum += price != floorPrices.end() ? price->second : 0;
                }
                if (regions_ != nullptr && level < levels() - 1 && regions_->contains(level, x, y)) {
                    sum += platformPrice(static_cast<std::int32_t>(regions_->u32(level, x, y, q)));
                }
            }
            return false;
        });
        return sum;
    }

    bool anyFloorOrPool() const {
        return unlockedTile([&](std::int32_t level, std::int32_t x, std::int32_t y) {
            for (std::size_t q = 0; q < kQuartersPerTile; ++q) {
                if (patterns_.pattern(level, x, y, q) != 0) {
                    return true;
                }
                if (regions_ != nullptr && level < levels() - 1 && regions_->contains(level, x, y)) {
                    const auto platform = scripts_.platforms.find(static_cast<std::int32_t>(regions_->u32(level, x, y, q)));
                    if (platform != scripts_.platforms.end() && platform->second.kind == BuildScripts::Platform::Kind::Pool) {
                        return true;
                    }
                }
            }
            return false;
        });
    }

private:
    std::int64_t levels() const { return static_cast<std::int64_t>(bounds_.maxLevel) - bounds_.minLevel + 1; }

    // Whether `test` takes any of the lot's tiles that aren't locked, on any level. Levels and tiles
    // are counted from the lot's first, as its grids are. The floor grid bounds them, so a broken
    // file's bounds can't make the walk endless.
    template <typename Test>
    bool unlockedTile(const Test& test) const {
        if (floors_ == nullptr) {
            return false;
        }
        const auto most = [](std::int64_t lot, std::uint32_t cells) {
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(lot, 0, std::min<std::int64_t>(cells, std::numeric_limits<std::int32_t>::max())));
        };
        const std::int32_t tops = most(levels(), floors_->levels);
        const std::int32_t wide = most(static_cast<std::int64_t>(bounds_.maxX) - bounds_.minX + 1, floors_->width);
        const std::int32_t deep = most(static_cast<std::int64_t>(bounds_.maxY) - bounds_.minY + 1, floors_->height);
        for (std::int32_t level = 0; level < tops; ++level) {
            for (std::int32_t x = 0; x < wide; ++x) {
                for (std::int32_t y = 0; y < deep; ++y) {
                    if (!locked(level, x, y) && test(level, x, y)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    std::int64_t wall(const Section& section, std::uint32_t style, const std::map<std::uint16_t, stringmap::Entry>& patterns) const {
        if (style == 0 || (!counts(leftQuarter(section.segment)) && !counts(leftQuarter(section.segment.reversed())))) {
            return 0;
        }
        const auto price = prices_.wallStyles.find(style);
        std::int64_t sum = price != prices_.wallStyles.end() ? price->second : 0;
        const auto painted = scripts_.wallStyles.find(style);
        if (section.covering != nullptr && painted != scripts_.wallStyles.end() && painted->second.mayChangeSurface) {
            // Some lots have a pattern with id 0, so it is looked up like any other.
            for (const std::uint16_t id : {section.covering->left, section.covering->right}) {
                const auto name = patterns.find(id);
                sum += name != patterns.end() ? coveringPrice(prices_.wallCoverings, name->second.name) : 0;
            }
        }
        return sum;
    }

    // Levels and tiles counted from the lot's first, as its grids are.
    bool locked(std::int32_t level, std::int32_t x, std::int32_t y) const {
        return lockedTiles_ != nullptr && lockedTiles_->contains(level, x, y) && lockedTiles_->at(level, x, y)[0] != 0;
    }

    bool counts(const TileQuarter& q) const {
        // Counted in 64 bits, as a broken file's bounds can be any numbers.
        const auto from = [](std::int32_t value, std::int32_t first) {
            return static_cast<std::int32_t>(std::min<std::int64_t>(static_cast<std::int64_t>(value) - first, std::numeric_limits<std::int32_t>::max()));
        };
        return q.x >= bounds_.minX && q.x <= bounds_.maxX && q.y >= bounds_.minY && q.y <= bounds_.maxY && q.level >= bounds_.minLevel &&
               q.level <= bounds_.maxLevel && !locked(from(q.level, bounds_.minLevel), from(q.x, bounds_.minX), from(q.y, bounds_.minY));
    }

    std::int32_t platformPrice(std::int32_t product) const {
        const auto platform = scripts_.platforms.find(product);
        if (platform == scripts_.platforms.end() || platform->second.kind == BuildScripts::Platform::Kind::Stage) {
            return 0;
        }
        const auto price = prices_.platforms.find(product);
        return price != prices_.platforms.end() ? price->second : 0;
    }

    const Lot& lot_;
    const BuildScripts& scripts_;
    const BuildingPrices& prices_;
    WorldBounds bounds_;
    const array3d::Array3D* regions_;
    const array3d::Array3D* floors_;
    FloorQuarters patterns_;
    const array3d::Array3D* lockedTiles_;
};

// Whether the wall graph, or one of the stages' side records, is in the file but couldn't be read.
bool wallsUnreadable(const Lot& lot) {
    return std::ranges::any_of(lot.problems, [](const LotProblem& p) {
        return p.id == kWallGraph || p.id == kStageWallGraphInstance || p.id == kStageWallLayerInstance || p.id == kStageWallPatternMapInstance;
    });
}

} // namespace

FloorQuarters::FloorQuarters(const Lot& lot) : floors_(gridOf(lot, kFloorGridInstance, 8)), solid_(gridOf(lot, kSurfaceGridInstance, 4)) {}

std::uint16_t FloorQuarters::pattern(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter) const {
    const bool floor = solid_ != nullptr && solid_->contains(level, x, y) && solid_->at(level, x, y)[quarter] != 0;
    return floor ? laid(level, x, y, quarter) : std::uint16_t{0};
}

std::uint16_t FloorQuarters::laid(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter) const {
    const bool known = floors_ != nullptr && floors_->contains(level, x, y);
    return static_cast<std::uint16_t>(known ? floors_->i16(level, x, y, quarter) : 0);
}

BuildingPrices loadBuildingPrices(const std::filesystem::path& install, const std::vector<Product>& products, const BuildScripts& scripts) {
    BuildingPrices out;
    constexpr std::uint32_t kStairRailingTool = 0x2C7BF690;
    const auto railing = scripts.toolProxies.find(kStairRailingTool);
    const BuildScripts::ToolProxy noRailing;
    const BuildScripts::ToolProxy& railingText = railing != scripts.toolProxies.end() ? railing->second : noRailing;
    std::set<std::uint32_t> groups;
    const auto addGroup = [&](const std::string& file) {
        if (!file.empty()) {
            groups.insert(hash::groupId(file));
        }
    };
    for (const auto& [product, platform] : scripts.platforms) {
        addGroup(platform.texts.file);
    }
    addGroup(railingText.textFile);
    for (const auto& [id, style] : scripts.wallStyles) {
        addGroup(style.texts.file);
    }
    for (const auto& fence : scripts.fences) {
        addGroup(fence.texts.file);
    }
    ResourceIndex index;
    for (const auto& package : uiPackages(install)) {
        if (package.localGroup && groups.contains(*package.localGroup)) {
            index.addPackage(package.path, package.localGroup);
        }
    }
    addAddedPackages(index, products);
    addDownloads(index);
    const auto table = [&](const std::string& file, std::uint32_t instance) {
        std::vector<std::string> texts;
        const auto* found = file.empty() ? nullptr : index.find({types::kStringTable, hash::groupId(file), instance, 0});
        if (found == nullptr) {
            return texts;
        }
        try {
            const auto strings = str::parse(index.read(*found));
            for (const str::Entry* e : strings.inLanguage(str::textLanguage())) {
                texts.push_back(e->value);
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("prices: the texts of " + file + " can't be read: " + ex.what());
        }
        return texts;
    };
    out.stairRailing = priceAt(table(railingText.textFile, railingText.textTable), railingText.textIndex).value_or(0);
    std::map<CatalogTextTable, std::vector<std::string>> tables;
    const auto textsOf = [&](const CatalogTextTable& texts) -> const std::vector<std::string>& {
        const auto [kept, isNew] = tables.try_emplace(texts);
        if (isNew) {
            kept->second = table(texts.file, texts.table);
        }
        return kept->second;
    };
    for (const auto& [id, style] : scripts.wallStyles) {
        // The first of a style's catalog entries gives its price.
        for (const auto& clone : style.clones) {
            if (const auto price = priceAt(textsOf(style.texts), clone.textIndex)) {
                out.wallStyles.emplace(id, *price);
            }
        }
    }
    std::vector<CatalogFence> scriptFences;
    for (const auto& f : scripts.fences) {
        CatalogFence fence;
        fence.guid = f.id;
        fence.price = priceAt(textsOf(f.texts), f.textIndex).value_or(0);
        fence.listed = f.inCatalog;
        scriptFences.push_back(std::move(fence));
    }
    for (const auto& list : {loadHalfWalls(products), loadFences(products, std::move(scriptFences), true)}) {
        for (const auto& f : list) {
            out.wallStyles.emplace(f.guid, f.price);
        }
    }
    for (const auto& [product, platform] : scripts.platforms) {
        if (const auto price = priceAt(textsOf(platform.texts), platform.textIndex)) {
            out.platforms.emplace(product, *price);
        }
    }
    out.floorRoutingCosts = scripts.floorRoutingCosts;
    out.floorSurfaces = scripts.floorSurfaces;
    out.groundSounds = scripts.groundSounds;
    addGroundSounds(products, out.groundSounds);
    for (const auto& c : loadCoverings(products, true)) {
        const bool wall = c.kind == CoveringKind::Wall;
        (wall ? out.wallCoverings : out.floorCoverings).emplace(c.guid, c.cost);
        (wall ? out.wallWorths : out.floorWorths).emplace(c.guid, CoveringWorth{static_cast<float>(c.cost) * c.nicenessMultiplier, c.crapScore});
        if (!wall) {
            const std::string name = coveringPictureName(c.guid);
            out.floorRoutingCosts.insert_or_assign(name, c.routingCost);
            if (!c.surfaceType.empty()) {
                out.floorSurfaces.insert_or_assign(name, c.surfaceType);
            }
        }
    }
    return out;
}

std::optional<std::int32_t> buildingValue(const Lot& lot, const BuildScripts& scripts, const BuildingPrices& prices) {
    if (!lot.worldBounds || wallsUnreadable(lot)) {
        return std::nullopt;
    }
    const Sum sum(lot, scripts, prices);
    // The quarters' sum drops its fraction toward zero.
    return static_cast<std::int32_t>(
        std::clamp<std::int64_t>(sum.walls() + sum.quarters() / static_cast<std::int64_t>(kQuartersPerTile), std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

bool hasBuilding(const Lot& lot, const BuildScripts& scripts) {
    if (const auto graph = lot.wallLayers.find(kWallGraph); graph != lot.wallLayers.end() && !graph->second.walls.empty()) {
        return true;
    }
    const BuildingPrices none;
    return lot.worldBounds && Sum(lot, scripts, none).anyFloorOrPool();
}

} // namespace ts2::content
