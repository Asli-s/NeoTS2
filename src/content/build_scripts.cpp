#include "content/build_scripts.hpp"

#include "content/added_packages.hpp"
#include "content/custom_sets.hpp"
#include "content/download_scripts.hpp"
#include "content/script_includes.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/walllayer.hpp"
#include "paths/any_case.hpp"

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
        ScriptCommand key;
        if (!(words >> key.name)) {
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

// Against broken files. The game has about 60 of each.
constexpr std::size_t kMostFences = 4096, kMostWallStyles = 4096;

bool startsWallKind(const ScriptCommand& key) {
    return key == "wall" || key == "fence" || key == "fenceArch";
}

void readTextTable(const std::string& value, CatalogTextTable& table) {
    std::istringstream words(value);
    if (CatalogTextTable read; words >> read.file >> read.table) {
        table = read;
    }
}

} // namespace

void BuildScripts::addPatterns(std::string_view text, bool walls) {
    auto& patterns = walls ? wallPatterns : floorPatterns;
    const std::string start = walls ? "wallPattern" : "floorPattern";
    std::string current;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == std::string_view(start)) {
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
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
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
    CatalogTextTable texts;
    std::set<std::uint32_t> defined;  // the game keeps the first of two walls with one id in a file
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
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (key == "buildTipIndices") {
            tips.clear();
            for (const long long tip : numbers(value)) {
                tips.push_back(static_cast<int>(tip));
            }
        } else if (startsWallKind(key)) {
            style = nullptr;
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            if (key == "wall" && defined.insert(id).second) {
                style = &(wallStyles[id] = WallStyle{});
                style->texts = texts;
                hidden = false;
            }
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
    CatalogTextTable texts;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "roofPattern") {
            id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            pattern = &(roofPatterns[id] = RoofPatternTextures{});
            pattern->texts = texts;
        } else if (key == "catalogTextResource") {
            readTextTable(value, texts);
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
    CatalogTextTable texts;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (key == "buildTipIndex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "roof") {
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            const auto [added, isNew] = roofKinds.try_emplace(id);
            kind = isNew ? &added->second : nullptr;  // the game keeps the first of two
            if (isNew) {
                roofKindOrder.push_back(id);
                kind->tip = tip;
                kind->texts = texts;
            }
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
    std::map<std::uint32_t, std::size_t> places;
    for (std::size_t i = 0; i < arches.size(); ++i) {
        places.emplace(arches[i].id, i);
    }
    CatalogTextTable texts;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (startsWallKind(key)) {
            arch = nullptr;
            if (key != "fenceArch") {
                return;
            }
            if (arches.size() >= kMostFences) {
                return;
            }
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            fenceArches.insert(id);
            const auto [place, isNew] = places.emplace(id, arches.size());
            if (isNew) {
                arches.emplace_back();
            }
            arch = &arches[place->second];
            *arch = {id};
            arch->texts = texts;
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
    CatalogTextTable texts;
    const auto number = [](const std::string& value) { return static_cast<int>(std::strtol(value.c_str(), nullptr, 10)); };
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (key == "buildTipIndex") {
            (kind != nullptr ? kind->tip : tip) = number(value);
        } else if (key == "awning") {
            const std::int32_t id = number(value);
            models = &awnings[id];
            *models = {};
            std::erase_if(awningKinds, [&](const AwningKind& k) { return k.id == id; });
            awningKinds.push_back({id, -1, tip, true, texts});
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
    std::set<std::uint32_t> known;
    for (const ScriptFence& f : fences) {
        known.insert(f.id);
    }
    CatalogTextTable texts;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (startsWallKind(key)) {
            fence = nullptr;
            const auto id = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            // The game keeps the first of two fences with one id.
            if (key == "fence" && fences.size() < kMostFences && known.insert(id).second) {
                fences.push_back({id});
                fence = &fences.back();
                fence->texts = texts;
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
    std::int32_t product = 0;
    Platform* platform = nullptr;
    CatalogTextTable texts;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "deck" || key == "foundation" || key == "pool" || key == "stage") {
            product = static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10));
            const auto [added, isNew] = platforms.try_emplace(product);
            platform = isNew ? &added->second : nullptr;  // the game keeps the first of two
            if (isNew) {
                platform->kind = key == "deck" ? Kind::Deck : key == "foundation" ? Kind::Foundation : key == "pool" ? Kind::Pool : Kind::Stage;
                platform->texts = texts;
            }
        } else if (key == "catalogTextResource") {
            readTextTable(value, texts);
        } else if (platform == nullptr) {
            return;
        } else if (key == "floorPattern") {
            platformFloors[product] = lower(value);
        } else if (key == "wallStyle") {
            platform->wallStyle = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
        } else if (key == "catalogTextIndex" || key == "catalogTextIndices") {
            platform->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "supportLayout") {
            const std::string layout = lower(value);
            auto& bits = platform->supportLayout;
            bits = static_cast<std::uint8_t>((layout.find("-floodfill") != std::string::npos ? Platform::kFloodFill : 0) |
                   (layout.find("-edgefill") != std::string::npos ? Platform::kEdgeFill : 0) |
                   (layout.find("-corners") != std::string::npos ? Platform::kCorners : 0));
        } else if (key == "supportObject") {
            platform->supportObject = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        } else if (key == "supportObjectUpperLevel") {
            platform->supportObjectUpper = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        }
    });
}

void BuildScripts::addFireplaces(std::string_view text) {
    std::string file;
    std::uint32_t table = 0;
    int tip = 0;
    Fireplace* fireplace = nullptr;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (key == "buildtipindex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "fireplace") {
            fireplace = &fireplaces[static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10))];
            *fireplace = {};
            fireplace->textFile = file;
            fireplace->textTable = table;
            fireplace->tip = tip;
        } else if (fireplace == nullptr) {
            return;
        } else if (key == "mantle") {
            fireplace->mantle = value;
        } else if (key == "chimneyhearth") {
            fireplace->chimney = value;
        } else if (key == "chimneytop") {
            fireplace->top = value;
        } else if (key == "chimneytopfp") {
            fireplace->topFootprint = value;
        } else if (key == "chimneyfoundation") {
            fireplace->foundation = value;
        } else if (key == "catalogtextindex") {
            fireplace->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        }
    });
}

void BuildScripts::addToolProxies(std::string_view text) {
    ToolProxy* proxy = nullptr;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "usertoolproxy") {
            proxy = &toolProxies[static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0))];
            *proxy = {};
        } else if (proxy == nullptr) {
            return;
        } else if (key == "thumbnailresource") {
            std::istringstream words(value);
            std::string group, instance;
            if (words >> group >> instance) {
                proxy->thumbnailGroup = static_cast<std::uint32_t>(std::strtoul(group.c_str(), nullptr, 0));
                proxy->thumbnailInstance = static_cast<std::uint32_t>(std::strtoul(instance.c_str(), nullptr, 0));
            }
        } else if (key == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                proxy->textFile = name;
                proxy->textTable = index;
            }
        } else if (key == "buildtipindex") {
            proxy->tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "catalogtextindex") {
            proxy->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        }
    });
}

void BuildScripts::addSculptBrushes(std::string_view text) {
    using Operation = SculptBrush::Operation;
    std::string file;
    std::uint32_t table = 0;
    SculptBrush* brush = nullptr;
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (key == "sculptbrush") {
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
        } else if (key == "operationname") {
            const std::string op = lower(value);
            brush->operation = op == "lower" ? Operation::Lower : op == "smooth" || op == "smoothen" ? Operation::Smooth : Operation::Raise;
        } else if (key == "profiletextureid") {
            brush->profile = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
        } else if (key == "sculptbrushstrength") {
            brush->strength = std::strtof(value.c_str(), nullptr);
        } else if (key == "thumbnailresource") {
            std::istringstream words(value);
            std::string group, instance;
            if (words >> group >> instance) {
                brush->thumbnailGroup = static_cast<std::uint32_t>(std::strtoul(group.c_str(), nullptr, 0));
                brush->thumbnailInstance = static_cast<std::uint32_t>(std::strtoul(instance.c_str(), nullptr, 0));
            }
        } else if (key == "buildtipindex") {
            brush->tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "catalogtextindex") {
            brush->textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "notincatalog") {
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
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
        if (key == "catalogtextresource") {
            std::istringstream words(value);
            std::string name;
            std::uint32_t index = 0;
            if (words >> name >> index) {
                file = name;
                table = index;
            }
        } else if (key == "buildtipindex") {
            tip = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "modularstairs") {
            finish();
            open = true;
            id = static_cast<std::int32_t>(std::strtol(value.c_str(), nullptr, 10));
            current = {};
            current.textFile = file;
            current.textTable = table;
            current.tip = tip;
        } else if (!open) {
            return;
        } else if (key == "objectid") {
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
        } else if (key == "catalogtextindex") {
            current.textIndex = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        } else if (key == "notincatalog") {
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
    forEachLine(text, [&](const ScriptCommand& key, const std::string& value) {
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

namespace {

void addDownloaded(BuildScripts& scripts, const std::vector<Product>& products) {
    const auto downloaded = downloadedScripts();
    for (const std::string& text : downloaded->staircases) {
        BuildScripts one;
        one.addStaircases(text);
        std::erase_if(one.staircases, [](const auto& s) { return s.first == 0 || s.second.topStep == 0; });
        scripts.staircases.merge(one.staircases);
    }
    for (const std::string& text : downloaded->fireplaces) {
        BuildScripts one;
        one.addFireplaces(text);
        std::erase_if(one.fireplaces, [](const auto& f) { return f.first == 0 || f.second.mantle.empty(); });
        scripts.fireplaces.merge(one.fireplaces);
    }
    if (downloaded->walls.empty() && downloaded->fences.empty() && downloaded->fenceArches.empty()) {
        return;
    }
    // Walls, fences and arches count their numbers together. 0 stands for no style.
    std::set<std::uint32_t> taken = loadFencesWith(products, "guid");
    taken.insert(0);
    taken.insert(scripts.fenceArches.begin(), scripts.fenceArches.end());
    for (const auto& style : scripts.wallStyles) {
        taken.insert(style.first);
    }
    for (const auto& fence : scripts.fences) {
        taken.insert(fence.id);
    }
    for (const std::string& text : downloaded->walls) {
        BuildScripts one;
        one.addWallStyles(text);
        for (auto& [id, style] : one.wallStyles) {
            const bool fenceNumber = id == walllayer::kPicketFence || id >= walllayer::kFirstFenceGuid;
            if (!fenceNumber && scripts.wallStyles.size() < kMostWallStyles && taken.insert(id).second) {
                scripts.wallStyles.emplace(id, std::move(style));
            }
        }
    }
    for (const std::string& text : downloaded->fences) {
        BuildScripts one;
        one.addFences(text);
        for (auto& fence : one.fences) {
            if (!fence.rail.empty() && scripts.fences.size() < kMostFences && taken.insert(fence.id).second) {
                scripts.fences.push_back(std::move(fence));
            }
        }
    }
    for (const std::string& text : downloaded->fenceArches) {
        BuildScripts one;
        one.addFenceArches(text);
        for (auto& arch : one.arches) {
            if (!arch.center.empty() && scripts.arches.size() < kMostFences && taken.insert(arch.id).second) {
                scripts.fenceArches.insert(arch.id);
                scripts.arches.push_back(std::move(arch));
            }
        }
    }
}

} // namespace

BuildScripts loadBuildScripts(const std::vector<Product>& products) {
    BuildScripts scripts;
    std::vector<std::filesystem::path> folders;
    for (const Product& product : openingOrder(products)) {
        for (const auto& objects : product.objectPackages) {
            auto folder = paths::anyCase(objects.parent_path().parent_path() / "Catalog" / "Scripts");
            if (std::find(folders.begin(), folders.end(), folder) == folders.end()) {
                folders.push_back(std::move(folder));
            }
        }
    }
    for (const auto& folder : folders) {
        scripts.addPatterns(readScript(folder / "floorPatterns.txt"), false);
        scripts.addPatterns(readScript(folder / "wallPatterns.txt"), true);
        const std::string walls = readScript(folder / "walls.txt");
        scripts.addWallStyles(walls);
        scripts.addRoofPatterns(readScript(folder / "roofPatterns.txt"));
        scripts.addRoofKinds(readScript(folder / "roofs.txt"));
        // Not in the original game: fences and arches in walls.txt count too, as the Scriptorium has it include a
        // folder for all three.
        scripts.addFenceArches(walls);
        scripts.addFenceArches(readScript(folder / "fencearches.txt"));
        scripts.addAwnings(readScript(folder / "awnings.txt"));
        scripts.addFences(readScript(folder / "fences.txt"));
        scripts.addFences(walls);
        scripts.addPlatforms(readScript(folder / "deckfoundations.txt"));
        scripts.addFireplaces(readScript(folder / "fireplaces.txt"));
        scripts.addStaircases(readScript(folder / "modularstairs.txt"));
        scripts.addPlatformCatalog(readScript(folder / "deckfoundations.txt"));
        scripts.addToolProxies(readScript(folder / "userToolProxies.txt"));
        scripts.addSculptBrushes(readScript(folder / "terrainSculptBrushes.txt"));
        scripts.addGroundPaints(readScript(folder / "terrainPaints.txt"));
    }
    addDownloaded(scripts, products);
    std::vector<std::uint32_t> fences;
    for (const auto& fence : scripts.fences) {
        fences.push_back(fence.id);
    }
    walllayer::setScriptFences(fences);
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
    static std::map<std::pair<std::vector<std::filesystem::path>, std::string>, std::set<std::uint32_t>> cache;
    const std::lock_guard lock(cacheLock);
    if (const auto it = cache.find({packages, property}); it != cache.end()) {
        return it->second;
    }
    std::set<std::uint32_t> found;
    const LastCopies last(packages, std::array{kFenceProperties});
    for (std::size_t i = 0; i < packages.size(); ++i) {
        const auto& path = packages[i];
        try {
            dbpf::Package package{path};
            for (const auto& e : package.entries()) {
                if (e.key.type != kFenceProperties || !last.isIn(i, path, e.key)) {
                    continue;
                }
                try {
                    addFenceWith(propset::parse(package.read(e)), property, found);
                } catch (const std::exception& ex) {
                    diag::warnOnce(std::string("fences: a fence that can't be read is left out: ") + ex.what());
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("fences: " + path.string() + " can't be read and is passed over: " + ex.what());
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
