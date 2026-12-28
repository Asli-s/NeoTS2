#include "content/build_scripts.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>

namespace ts2::content {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Each line's first word and the rest, without comments, quotes or surrounding space.
template <typename F>
void forEachLine(std::string_view text, F&& f) {
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (const auto hash = line.find('#'); hash != std::string::npos) {
            line.resize(hash);
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key)) {
            continue;
        }
        std::string rest;
        std::getline(words, rest);
        rest.erase(std::remove(rest.begin(), rest.end(), '"'), rest.end());
        const auto first = rest.find_first_not_of(" \t\r");
        const auto last = rest.find_last_not_of(" \t\r");
        f(key, first == std::string::npos ? std::string() : rest.substr(first, last - first + 1));
    }
}

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

void BuildScripts::addPatterns(std::string_view text, bool walls) {
    auto& patterns = walls ? wallPatterns : floorPatterns;
    const std::string start = walls ? "wallPattern" : "floorPattern";
    std::string current;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == start) {
            current = lower(value);
        } else if (key == "material" && !current.empty()) {
            patterns[current] = value;
        } else if (key == "routingCost" && !walls && !current.empty()) {
            const float cost = std::strtof(value.c_str(), nullptr);
            if (std::isfinite(cost) && cost > 0) {
                floorRoutingCosts[current] = cost;
            }
        } else if (key == "surfaceType" && !walls && !current.empty() && !value.empty()) {
            floorSurfaces[current] = value;
        } else if (key == "crapScore" && !current.empty()) {
            const float score = std::strtof(value.c_str(), nullptr);
            if (std::isfinite(score)) {
                (walls ? wallCrapScores : floorCrapScores)[current] = score;
            }
        } else if (key == "default" && !current.empty()) {
            (walls ? defaultWallPattern : defaultFloorPattern) = current;
        }
    });
}

void BuildScripts::addGroundPaints(std::string_view text) {
    std::string current;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "terrainPaint") {
            current = lower(value);
            if (!current.empty()) {
                groundSounds[current].clear();
            }
        } else if (key == "terrainTypeSoundSuffix" && !current.empty()) {
            groundSounds[current] = value;
        }
    });
}

void BuildScripts::addWallStyles(std::string_view text) {
    // A wall style has at most a few catalog clones. A larger number is a broken script and is left out.
    constexpr std::size_t kMostClones = 16;
    WallStyle* style = nullptr;
    bool hidden = false;  // the style has notInCatalog
    // The building tips of each clone of the entries that follow, by clone.
    std::vector<int> tips;
    const auto clone = [&](std::size_t index) -> WallStyle::CatalogClone* {
        if (style == nullptr || hidden || index >= kMostClones) {
            return nullptr;
        }
        if (style->clones.size() <= index) {
            style->clones.resize(index + 1);
        }
        return &style->clones[index];
    };
    // Resource ids are written in hex and reach past what a 32-bit signed number holds.
    const auto numbers = [](const std::string& value) {
        std::vector<long long> out;
        std::istringstream in(value);
        std::string word;
        while (in >> word && out.size() < kMostClones) {
            out.push_back(std::strtoll(word.c_str(), nullptr, 0));
        }
        return out;
    };
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                wallTextFile = file;
                wallTextTable = table;
            }
        } else if (key == "buildTipIndices") {
            tips.clear();
            for (const long long tip : numbers(value)) {
                tips.push_back(static_cast<int>(tip));
            }
        } else if (key == "wall") {
            style = &(wallStyles[static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10))] = WallStyle{});
            hidden = false;
        } else if (style == nullptr) {
            return;
        } else if (key == "thumbnailResource") {
            const auto v = numbers(value);
            if (v.size() == 3 && v[0] >= 0) {
                if (auto* c = clone(static_cast<std::size_t>(v[0]))) {
                    c->thumbnailGroup = static_cast<std::uint32_t>(v[1]);
                    c->thumbnailInstance = static_cast<std::uint32_t>(v[2]);
                }
            }
        } else if (key == "catalogTextIndex" || key == "catalogTextIndices") {
            const auto v = numbers(value);
            for (std::size_t i = 0; i < v.size(); ++i) {
                if (auto* c = clone(i)) {
                    c->textIndex = static_cast<int>(v[i]);
                    c->tip = i < tips.size() ? tips[i] : 0;
                }
            }
        } else if (key == "notInCatalog") {
            style->clones.clear();
            hidden = true;
        } else if (key == "wallThickness") {
            style->thick = value != "none";
        } else if (key == "verticalSpan") {
            const std::string span = lower(value);
            style->belowFloor = span == "floortofloorbasedceiling";
            style->toRoof = span == "floortoroof";
            style->floorToFloor = span == "floortofloor";
            style->span = span == "fixedheight"                ? WallStyle::Span::Fixed
                          : span == "floortoroof"              ? WallStyle::Span::FloorToRoof
                          : span == "floortostairs"            ? WallStyle::Span::FloorToStairs
                          : span == "floortofloorbasedceiling" ? WallStyle::Span::FloorToFloorBasedCeiling
                                                               : WallStyle::Span::FloorToFloor;
        } else if (key == "stageWall") {
            style->floorToFloor = false;
            style->kind = WallStyle::Kind::Stage;
        } else if (key == "invisibleLightBlocking") {
            style->kind = WallStyle::Kind::InvisibleLightBlocking;
        } else if (key == "requiresFlatBottom") {
            style->flatBottom = lower(value) != "false";
        } else if (key == "requiresFlatTop") {
            style->flatTop = lower(value) != "false";
        } else if (key == "mayPlaceDiagonally") {
            style->mayPlaceDiagonally = lower(value) != "false";
        } else if (key == "blocksLocomotion") {
            style->blocksLocomotion = lower(value) != "false";
        } else if (key == "requiresSupportUnderneath") {
            style->supportUnderneath = lower(value) != "false";
        } else if (key == "submersible") {
            style->submersible = lower(value) != "false";
        } else if (key == "mayAttachObjects") {
            style->mayAttachObjects = lower(value) != "false";
        } else if (key == "blocksPlacement") {
            style->blocksPlacement = lower(value) != "false";
        } else if (key == "mayCutAway") {
            style->cutAway = lower(value) != "false";
        } else if (key == "mayChangeSurface") {
            style->mayChangeSurface = lower(value) != "false";
        } else if (key == "blocksLight") {
            style->blocksLight = lower(value) != "false";
        } else if (key == "bearsLoad") {
            style->bearsLoad = lower(value) != "false";
        } else if (key == "deleteTool" || key == "deleteTools") {
            // deleteTool names one tool, deleteTools several. Names the game doesn't know leave every tool allowed.
            std::istringstream words(lower(value));
            std::uint8_t tools = 0;
            for (std::string tool; words >> tool;) {
                tools |= tool == "partition"       ? WallStyle::kDeletePartition
                         : tool == "roof"          ? WallStyle::kDeleteRoof
                         : tool == "levelroom"     ? WallStyle::kDeleteLevelRoom
                         : tool == "modularstairs" ? WallStyle::kDeleteModularStairs
                                                   : 0;
            }
            if (tools != 0) {
                style->deleteTools = tools;
            }
        } else if (key == "notRendered") {
            style->rendered = false;
        } else if (key == "defaultPattern") {
            style->defaultPattern = lower(value);
        }
    });
}

void BuildScripts::addRoofPatterns(std::string_view text) {
    RoofPatternTextures* pattern = nullptr;
    std::uint32_t id = 0;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "roofPattern") {
            id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            pattern = &(roofPatterns[id] = RoofPatternTextures{});
        } else if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                roofPatternTextFile = file;
                roofPatternTextTable = table;
            }
        } else if (pattern == nullptr) {
            return;
        } else if (key == "default") {
            defaultRoofPattern = id;
        } else if (key == "notInCatalog") {
            pattern->inCatalog = false;
        } else if (key == "catalogTextIndex") {
            pattern->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "rooftop") {
            pattern->top = value;
        } else if (key == "roofunder") {
            pattern->under = value;
        } else if (key == "roofedges") {
            pattern->edges = value;
        } else if (key == "rooftrim") {
            pattern->trim = value;
        }
    });
}

void BuildScripts::addRoofKinds(std::string_view text) {
    RoofKind* kind = nullptr;
    int tip = 0;  // for the kinds that follow
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                roofTextFile = file;
                roofTextTable = table;
            }
        } else if (key == "buildTipIndex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "roof") {
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            if (!roofKinds.contains(id)) {
                roofKindOrder.push_back(id);
            }
            kind = &(roofKinds[id] = RoofKind{});
            kind->tip = tip;
        } else if (kind == nullptr) {
            return;
        } else if (key == "catalogTextIndex") {
            kind->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "thumbnailResource") {
            std::istringstream words(value);
            std::string group, instance;
            if (words >> group >> instance) {
                kind->thumbnailGroup = static_cast<std::uint32_t>(std::strtoul(group.c_str(), nullptr, 0));
                kind->thumbnailInstance = static_cast<std::uint32_t>(std::strtoul(instance.c_str(), nullptr, 0));
            }
        } else if (key == "roofSlope") {
            const float slope = std::strtof(value.c_str(), nullptr);
            // A slope that is no number, or steeper than any roof in the game, is a broken script.
            constexpr float kSteepest = 10;
            if (slope > 0 && slope <= kSteepest) {
                kind->slope = slope;
            }
        } else if (key == "roofFloorPattern") {
            kind->floorPattern = lower(value);
        } else if (key == "defaultRoofPattern") {
            kind->model = lower(value);
        }
    });
}

void BuildScripts::addFenceArches(std::string_view text) {
    FenceArch* arch = nullptr;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                archTextFile = file;
                archTextTable = table;
            }
        } else if (key == "fenceArch") {
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            fenceArches.insert(id);
            auto known = std::find_if(arches.begin(), arches.end(), [&](const FenceArch& a) { return a.id == id; });
            if (known == arches.end()) {
                arches.push_back({id});
                arch = &arches.back();
            } else {
                *known = {id};
                arch = &*known;
            }
        } else if (arch == nullptr) {
            return;
        } else if (key == "archCenterModel") {
            arch->center = value;
        } else if (key == "archEastModel") {
            arch->east = value;
        } else if (key == "archWestModel") {
            arch->west = value;
        } else if (key == "archPostModel") {
            arch->post = value;
        } else if (key == "catalogTextIndex") {
            arch->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "notInCatalog") {
            arch->inCatalog = false;
        }
    });
}

const BuildScripts::FenceArch* BuildScripts::arch(std::uint32_t id) const {
    const auto found = std::find_if(arches.begin(), arches.end(), [&](const FenceArch& a) { return a.id == id; });
    return found != arches.end() ? &*found : nullptr;
}

void BuildScripts::addAwnings(std::string_view text) {
    static constexpr std::array<std::string_view, kAwningModels> kKeys{"TileModel", "HCrossModel", "QCrossModel", "QExtModel",
                                                                       "QTModel", "QCapModel", "HExtModel", "HTModel",
                                                                       "HCornerModel", "HCapModel", "HCapPoleModel", "PoleModel"};
    std::array<std::string, kAwningModels>* models = nullptr;
    AwningKind* kind = nullptr;
    int tip = 0;
    const auto number = [](const std::string& value) { return static_cast<int>(std::strtol(value.c_str(), nullptr, 10)); };
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                awningTextFile = file;
                awningTextTable = table;
            }
        } else if (key == "buildTipIndex") {
            (kind != nullptr ? kind->tip : tip) = number(value);
        } else if (key == "awning") {
            const std::int32_t id = number(value);
            models = &awnings[id];
            *models = {};
            std::erase_if(awningKinds, [&](const AwningKind& k) { return k.id == id; });
            awningKinds.push_back({id, -1, tip, true});
            kind = &awningKinds.back();
        } else if (kind != nullptr && key == "catalogTextIndex") {
            kind->textIndex = number(value);
        } else if (kind != nullptr && key == "notInCatalog") {
            kind->inCatalog = false;
        } else if (const auto known = std::find(kKeys.begin(), kKeys.end(), key); models != nullptr && known != kKeys.end()) {
            (*models)[static_cast<std::size_t>(known - kKeys.begin())] = value;
        }
    });
}

void BuildScripts::addFences(std::string_view text) {
    ScriptFence* fence = nullptr;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                fenceTextFile = file;
                fenceTextTable = table;
            }
        } else if (key == "fence") {
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            auto known = std::find_if(fences.begin(), fences.end(), [&](const ScriptFence& f) { return f.id == id; });
            if (known == fences.end()) {
                fences.push_back({id});
                fence = &fences.back();
            } else {
                *known = {id};
                fence = &*known;
            }
        } else if (fence == nullptr) {
            return;
        } else if (key == "catalogTextIndex") {
            fence->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "notInCatalog") {
            fence->inCatalog = false;
        } else if (key == "railModel") {
            fence->rail = value;
        } else if (key == "diagRailModel") {
            fence->diagonalRail = value;
        } else if (key == "postModel") {
            fence->post = value;
        }
    });
}

void BuildScripts::addPlatforms(std::string_view text) {
    using Kind = Platform::Kind;
    std::optional<std::int32_t> product;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "deck" || key == "foundation" || key == "pool" || key == "stage") {
            product = static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10));
            platforms[*product] = {key == "deck" ? Kind::Deck : key == "foundation" ? Kind::Foundation : key == "pool" ? Kind::Pool : Kind::Stage};
        } else if (key == "catalogTextResource") {
            std::istringstream words(value);
            std::string file;
            std::uint32_t table = 0;
            if (words >> file >> table) {
                platformTextFile = file;
                platformTextTable = table;
            }
        } else if (!product) {
            return;
        } else if (key == "floorPattern") {
            platformFloors[*product] = lower(value);
        } else if (key == "wallStyle") {
            platforms[*product].wallStyle = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
        } else if (key == "catalogTextIndex" || key == "catalogTextIndices") {
            platforms[*product].textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "supportLayout") {
            const std::string layout = lower(value);
            auto& bits = platforms[*product].supportLayout;
            bits = static_cast<std::uint8_t>((layout.find("-floodfill") != std::string::npos ? Platform::kFloodFill : 0) |
                   (layout.find("-edgefill") != std::string::npos ? Platform::kEdgeFill : 0) |
                   (layout.find("-corners") != std::string::npos ? Platform::kCorners : 0));
        } else if (key == "supportObject") {
            platforms[*product].supportObject = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        } else if (key == "supportObjectUpperLevel") {
            platforms[*product].supportObjectUpper = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        }
    });
}

void BuildScripts::addFireplaces(std::string_view text) {
    std::string file;
    std::uint32_t table = 0;
    int tip = 0;
    Fireplace* fireplace = nullptr;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        const std::string k = lower(key);
        if (k == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (k == "buildtipindex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "fireplace") {
            fireplace = &fireplaces[static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10))];
            *fireplace = {};
            fireplace->textFile = file;
            fireplace->textTable = table;
            fireplace->tip = tip;
        } else if (fireplace == nullptr) {
            return;
        } else if (k == "mantle") {
            fireplace->mantle = value;
        } else if (k == "chimneyhearth") {
            fireplace->chimney = value;
        } else if (k == "chimneytop") {
            fireplace->top = value;
        } else if (k == "chimneytopfp") {
            fireplace->topFootprint = value;
        } else if (k == "chimneyfoundation") {
            fireplace->foundation = value;
        } else if (k == "catalogtextindex") {
            fireplace->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        }
    });
}

void BuildScripts::addToolProxies(std::string_view text) {
    ToolProxy* proxy = nullptr;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        const std::string k = lower(key);
        if (k == "usertoolproxy") {
            proxy = &toolProxies[static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0))];
            *proxy = {};
        } else if (proxy == nullptr) {
            return;
        } else if (k == "thumbnailresource") {
            std::istringstream words(value);
            std::string group, instance;
            if (words >> group >> instance) {
                proxy->thumbnailGroup = static_cast<std::uint32_t>(std::strtoul(group.c_str(), nullptr, 0));
                proxy->thumbnailInstance = static_cast<std::uint32_t>(std::strtoul(instance.c_str(), nullptr, 0));
            }
        } else if (k == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                proxy->textFile = name;
                proxy->textTable = index;
            }
        } else if (k == "buildtipindex") {
            proxy->tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "catalogtextindex") {
            proxy->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        }
    });
}

void BuildScripts::addSculptBrushes(std::string_view text) {
    using Operation = SculptBrush::Operation;
    std::string file;
    std::uint32_t table = 0;
    SculptBrush* brush = nullptr;
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        const std::string k = lower(key);
        if (k == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (k == "sculptbrush") {
            auto it = std::find_if(sculptBrushes.begin(), sculptBrushes.end(), [&](const SculptBrush& b) { return b.name == value; });
            if (it == sculptBrushes.end()) {
                it = sculptBrushes.insert(sculptBrushes.end(), SculptBrush{});
            }
            brush = &*it;
            *brush = {};
            brush->name = value;
            brush->textFile = file;
            brush->textTable = table;
        } else if (brush == nullptr) {
            return;
        } else if (k == "operationname") {
            const std::string op = lower(value);
            brush->operation = op == "lower" ? Operation::Lower : op == "smooth" || op == "smoothen" ? Operation::Smooth : Operation::Raise;
        } else if (k == "profiletextureid") {
            brush->profile = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        } else if (k == "sculptbrushstrength") {
            brush->strength = std::strtof(value.c_str(), nullptr);
        } else if (k == "thumbnailresource") {
            std::istringstream words(value);
            std::string group, instance;
            if (words >> group >> instance) {
                brush->thumbnailGroup = static_cast<std::uint32_t>(std::strtoul(group.c_str(), nullptr, 0));
                brush->thumbnailInstance = static_cast<std::uint32_t>(std::strtoul(instance.c_str(), nullptr, 0));
            }
        } else if (k == "buildtipindex") {
            brush->tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "catalogtextindex") {
            brush->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "notincatalog") {
            brush->inCatalog = false;
        }
    });
}

void BuildScripts::addStaircases(std::string_view text) {
    std::string file;
    std::uint32_t table = 0;
    int tip = 0;
    Staircase current;
    std::int32_t id = 0;
    bool open = false;
    const auto finish = [&] {
        if (open) {
            staircases.try_emplace(id, current);
        }
    };
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        const std::string k = lower(key);
        if (k == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (k == "buildtipindex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "modularstairs") {
            finish();
            open = true;
            id = static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10));
            current = {};
            current.textFile = file;
            current.textTable = table;
            current.tip = tip;
        } else if (!open) {
            return;
        } else if (k == "objectid") {
            std::istringstream words(value);
            std::string slot, guid;
            if (!(words >> slot >> guid)) {
                return;
            }
            const auto g = static_cast<std::uint32_t>(std::strtoul(guid.c_str(), nullptr, 16));
            const std::string s = lower(slot);
            if (s == "landing") {
                current.landing = g;
            } else if (s == "placeholder") {
                current.placeholder = g;
            } else if (s == "step") {
                current.step = g;
            } else if (s == "topstep") {
                current.topStep = g;
            } else if (s == "bottomstep") {
                current.bottomStep = g;
            }
        } else if (k == "catalogtextindex") {
            current.textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (k == "notincatalog") {
            current.inCatalog = false;
        }
    });
    finish();
}

void BuildScripts::addPlatformCatalog(std::string_view text) {
    using Kind = Platform::Kind;
    // A product has two kinds, so more numbers on a line are a broken script and are left out. The
    // games ship a few products, and a script past a few hundred kinds is broken and stops there.
    constexpr std::size_t kMostClones = 2, kMostKinds = 512;
    const auto numbers = [](const std::string& value) {
        std::vector<int> out;
        std::istringstream in(value);
        std::string word;
        while (in >> word && out.size() < kMostClones) {
            out.push_back(static_cast<int>(std::strtol(word.c_str(), nullptr, 10)));
        }
        return out;
    };
    // The building tips of each kind of the products that follow, by variant.
    std::vector<int> tips;
    std::size_t first = 0, count = 0;  // the current product's kinds in platformCatalog, none for a repeated id
    forEachLine(text, [&](const std::string& key, const std::string& value) {
        if (key == "buildTipIndices") {
            tips = numbers(value);
        } else if (key == "deck" || key == "foundation" || key == "pool" || key == "stage") {
            const auto product = static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10));
            count = 0;
            if (platformCatalog.size() + kMostClones > kMostKinds ||
                std::any_of(platformCatalog.begin(), platformCatalog.end(), [&](const PlatformEntry& e) { return e.product == product; })) {
                return;
            }
            const Kind kind = key == "deck" ? Kind::Deck : key == "foundation" ? Kind::Foundation : key == "pool" ? Kind::Pool : Kind::Stage;
            first = platformCatalog.size();
            count = product == 5 ? 1 : 2;
            for (std::size_t v = 0; v < count; ++v) {
                platformCatalog.push_back({static_cast<std::int32_t>(platformCatalog.size()), product, kind, static_cast<int>(v)});
            }
        } else if (key == "catalogTextIndex" || key == "catalogTextIndices") {
            const auto indices = numbers(value);
            for (std::size_t v = 0; v < count && !indices.empty(); ++v) {
                auto& entry = platformCatalog[first + v];
                entry.textIndex = indices[std::min(v, indices.size() - 1)];
                entry.tip = v < tips.size() ? tips[v] : 0;
            }
        }
    });
}

BuildScripts loadBuildScripts(const std::vector<Product>& products) {
    BuildScripts scripts;
    std::set<std::filesystem::path> seen;
    for (const auto& objects : objectLoadOrder(products)) {
        const auto folder = objects.parent_path().parent_path() / "Catalog" / "Scripts";
        if (!seen.insert(folder).second) {
            continue;
        }
        scripts.addPatterns(read(folder / "floorPatterns.txt"), false);
        scripts.addPatterns(read(folder / "wallPatterns.txt"), true);
        scripts.addWallStyles(read(folder / "walls.txt"));
        scripts.addRoofPatterns(read(folder / "roofPatterns.txt"));
        scripts.addRoofKinds(read(folder / "roofs.txt"));
        scripts.addFenceArches(read(folder / "fencearches.txt"));
        scripts.addAwnings(read(folder / "awnings.txt"));
        scripts.addFences(read(folder / "fences.txt"));
        scripts.addPlatforms(read(folder / "deckfoundations.txt"));
        scripts.addFireplaces(read(folder / "fireplaces.txt"));
        scripts.addStaircases(read(folder / "modularstairs.txt"));
        scripts.addPlatformCatalog(read(folder / "deckfoundations.txt"));
        scripts.addToolProxies(read(folder / "userToolProxies.txt"));
        scripts.addSculptBrushes(read(folder / "terrainSculptBrushes.txt"));
        scripts.addGroundPaints(read(folder / "terrainPaints.txt"));
    }
    return scripts;
}

namespace {

constexpr std::uint32_t kFenceProperties = 0x2CB230B8;

unsigned long long fenceNumber(const std::string& text) {
    if (text == "true") {
        return 1;
    }
    return std::strtoull(text.c_str(), nullptr, text.starts_with("0x") ? 16 : 10);
}

void addFenceWith(const std::map<std::string, std::string>& values, const std::string& property, std::set<std::uint32_t>& found) {
    const auto guid = values.find("guid"), flag = values.find(property);
    if (guid != values.end() && flag != values.end() && fenceNumber(flag->second) != 0) {
        found.insert(static_cast<std::uint32_t>(fenceNumber(guid->second)));
    }
}

std::set<std::uint32_t> gameFencesWith(const std::vector<Product>& products, const std::string& property) {
    const auto packages = catalogPackages(products, "Patterns");
    // The catalog doesn't change while the game runs, so every lot after the first gets the same set.
    static std::mutex cacheLock;
    static std::map<std::pair<std::set<std::filesystem::path>, std::string>, std::set<std::uint32_t>> cache;
    const std::lock_guard lock(cacheLock);
    if (const auto it = cache.find({folders, property}); it != cache.end()) {
        return it->second;
    }
    std::set<std::uint32_t> found;
    for (const auto& folder : folders) {
        std::error_code ec;
        for (std::filesystem::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
            if (it->path().extension() != ".package") {
                continue;
            }
            try {
                dbpf::Package package{it->path()};
                for (const auto& e : package.entries()) {
                    if (e.key.type != kFenceProperties) {
                        continue;
                    }
                    try {
                        const auto p = propset::parse(package.read(e));
                        const auto guid = p.find("guid"), flag = p.find(property);
                        if (guid != p.end() && flag != p.end() && number(flag->second) != 0) {
                            found.insert(static_cast<std::uint32_t>(number(guid->second)));
                        }
                    } catch (const std::exception& ex) {
                        diag::warnOnce(std::string("fences: a fence that can't be read is left out: ") + ex.what());
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce("fences: " + it->path().string() + " can't be read and is passed over: " + ex.what());
            }
        }
    }
    cache.emplace(std::pair{packages, property}, found);
    return found;
}

} // namespace

std::set<std::uint32_t> loadFencesWith(const std::vector<Product>& products, const std::string& property) {
    std::set<std::uint32_t> found = gameFencesWith(products, property);
    for (const auto& set : customSets(kFenceProperties)) {
        addFenceWith(set->values, property, found);
    }
    return found;
}

std::set<std::uint32_t> loadGreenhouseFences(const std::vector<Product>& products) {
    return loadFencesWith(products, "isgreenhouse");
}

std::set<std::uint32_t> loadWalkOverFences(const std::vector<Product>& products) {
    return loadFencesWith(products, "maywalkover");
}

} // namespace ts2::content
