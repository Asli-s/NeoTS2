#include "content/awnings.hpp"
#include "content/lot_build_save.hpp"
#include "content/round_pool_corner.hpp"
#include "content/storeys.hpp"

#include "diag/log.hpp"
#include "formats/fencepostlayer.hpp"
#include "formats/lot_grid.hpp"
#include "formats/lot_records.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/roofs.hpp"
#include "formats/stringmap.hpp"
#include "formats/terrain.hpp"
#include "formats/walllayer.hpp"
#include "formats/wallgraph.hpp"
#include "formats/world_db.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ts2::content {

namespace {

// The group a lot's own resources are filed under.
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
// Places in the world database record's values.
constexpr std::size_t kLowestLevel = 2, kHighestLevel = 5;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

// The grid record with its cells replaced by `elements`, or none when the record isn't a grid the
// writer knows or its cells are another size without the lot having more storeys.
std::optional<std::vector<std::uint8_t>> gridWith(const dbpf::StoredResource& resource, const std::vector<std::uint8_t>& elements,
                                                  std::uint32_t levels = 1) {
    auto grid = lotgrid::readGrid(bodyOf(resource));
    if (!grid || (grid->cells.size() != elements.size() && levels <= grid->levels)) {
        return std::nullopt;
    }
    grid->levels = levels;
    grid->cells = elements;
    return lotgrid::writeGrid(*grid);
}

// The list grid's record with the storeys the lot has now, or none when it has no more than it was saved with.
std::optional<std::vector<std::uint8_t>> listGridWith(const dbpf::StoredResource& resource, const array3d::ListGrid& lists) {
    auto grid = lotgrid::readGrid(bodyOf(resource));
    if (!grid || lists.levels <= grid->levels) {
        return std::nullopt;
    }
    grid->levels = lists.levels;
    grid->cells.clear();
    const auto put = [&](std::uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8) {
            grid->cells.push_back(static_cast<std::uint8_t>(v >> shift));
        }
    };
    for (const auto& cell : lists.cells) {
        put(static_cast<std::uint32_t>(cell.size()));
        for (const std::uint32_t v : cell) {
            put(v);
        }
    }
    return lotgrid::writeGrid(*grid);
}

// The record the lot holds for `resource` now, none for one this save leaves as it is.
std::optional<std::vector<std::uint8_t>> buildRecord(const dbpf::StoredResource& resource, const Lot& lot) {
    const auto& key = resource.key;
    if (key.type == types::kWallGraph) {
        const auto graph = lot.wallLayers.find(key.instance);
        if (graph != lot.wallLayers.end()) {
            return wallgraph::write(graph->second);
        }
        // One the wall manager keeps but the lot couldn't read: the others would no longer match it.
        if (std::ranges::find(kWallLayerInstances, key.instance) != std::end(kWallLayerInstances)) {
            throw std::runtime_error("wall graph " + std::to_string(key.instance) + " wasn't read");
        }
        return std::nullopt;
    }
    if (key.type == types::kWallLayer && key.instance == kWallCoveringLayerInstance) {
        return walllayer::write(lot.savedWallCoverings);
    }
    if (key.type == types::kWallLayer && key.instance == kStageWallLayerInstance) {
        return walllayer::write(lot.stageWallCoverings);
    }
    if (key.type == types::kWallLayer && key.instance == kArchWallLayerInstance) {
        return walllayer::write(lot.archCoverings);
    }
    if (key.type == types::kPatternMap && key.instance == kStageWallPatternMapInstance) {
        return stringmap::write(lot.stageWallPatterns);
    }
    if (key.type == types::kPatternMap && key.instance == kWallPatternMapInstance) {
        return stringmap::write(lot.wallPatterns);
    }
    if (key.type == types::kPatternMap && key.instance == kFloorPatternMapInstance) {
        return stringmap::write(lot.floorPatterns);
    }
    if (key.type == types::kFencePostLayer) {
        return fencepostlayer::write(lot.fencePosts);
    }
    if (key.type == roofs::kType) {
        // Roofs nobody changed keep the version they were saved in, and a list the lot couldn't read is
        // left as it is.
        try {
            return roofs::parse(bodyOf(resource)) == lot.roofs ? std::nullopt : std::optional(roofs::write(lot.roofs));
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    if (key.type == lotrecords::kFourWordTableType) {
        return curvedPoolCorners(bodyOf(resource)) == lot.curvedPools ? std::nullopt : std::optional(curvedPoolRecord(lot.curvedPools));
    }
    if (key.type == types::kArray3D) {
        const auto grid = lot.grids.find(key.instance);
        if (grid != lot.grids.end()) {
            return gridWith(resource, grid->second.elements, grid->second.levels);
        }
        const auto lists = lot.listGrids.find(key.instance);
        return lists != lot.listGrids.end() ? listGridWith(resource, lists->second) : std::nullopt;
    }
    if (key.type == types::kWorldDatabase) {
        auto record = worlddb::readAnyVersion(bodyOf(resource));
        if (!record || !lot.worldBounds ||
            (record->values[kLowestLevel] == lot.worldBounds->minLevel && record->values[kHighestLevel] == lot.worldBounds->maxLevel &&
             record->text == lot.lightingFile)) {
            return std::nullopt;
        }
        record->values[kLowestLevel] = lot.worldBounds->minLevel;
        record->values[kHighestLevel] = lot.worldBounds->maxLevel;
        record->text = lot.lightingFile;
        return worlddb::writeRecord(*record);
    }
    if (key.type == types::kLotTexture) {
        // Painting only ever adds textures.
        if (!lot.terrainTextures || terrain::parseLotTexture(bodyOf(resource)).paints == lot.terrainTextures->paints) {
            return std::nullopt;
        }
        return terrain::writeLotTexture(*lot.terrainTextures);
    }
    if (key.type == types::kArray2D && key.instance == kByteListGridInstance) {
        const auto grid = lot.flatGrids.find(key.instance);
        if (grid == lot.flatGrids.end() || terrain::parseByteLists(bodyOf(resource)).elements == grid->second.elements) {
            return std::nullopt;
        }
        return terrain::writeByteLists(grid->second);
    }
    if (key.type == types::kArray2D) {
        const auto grid = lot.flatGrids.find(key.instance);
        return grid != lot.flatGrids.end() ? gridWith(resource, grid->second.elements) : std::nullopt;
    }
    return std::nullopt;
}

bool sharedByBuilding(const dbpf::ResourceKey& key) {
    constexpr std::uint32_t kGrids[] = {kFloorGridInstance, kFloorHeightGridInstance, kLockedTileGridInstance, kRoomGridInstance, 0xA, 0xB,
                                        kPlatformRegionGridInstance, kSurfaceGridInstance, kAwningGridInstance, kFloorTurnGridInstance, 0x5D01, 0x5D02};
    const auto isOneOf = [&](const auto& instances) { return std::ranges::find(instances, key.instance) != std::end(instances); };
    if (key.group != kLocalGroup || key.instanceHigh != 0) {
        return false;
    }
    switch (key.type) {
    case types::kArray3D: return isOneOf(kGrids);
    case types::kArray2D: return key.instance == kWaterHeightGridInstance || (key.instance >= kFirstPaintMapInstance && key.instance <= kByteListGridInstance);
    case types::kWallGraph: return isOneOf(kWallLayerInstances);
    case types::kWallLayer:
        return key.instance == kWallCoveringLayerInstance || key.instance == kArchWallLayerInstance || key.instance == kStageWallLayerInstance;
    case types::kPatternMap:
        return key.instance == kWallPatternMapInstance || key.instance == kFloorPatternMapInstance || key.instance == kStageWallPatternMapInstance;
    case types::kFencePostLayer: return key.instance == 0x11;
    case lotrecords::kPairTableType: return key.instance <= 3;
    case types::kWorldDatabase:
    case types::kLotTexture:
    case roofs::kType:
    case lotrecords::kNineWordTableType:
    case lotrecords::kFourWordTableType: return key.instance == 0;
    default: return false;
    }
}

bool sameBody(const dbpf::StoredResource& a, const dbpf::StoredResource& b) {
    return (a.compressed == b.compressed && a.bytes == b.bytes) || bodyOf(a) == bodyOf(b);
}

std::map<std::pair<std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> comparedRecords(const dbpf::PackageImage& package) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> records;
    for (const auto& r : package.resources) {
        if (sharedByBuilding(r.key) && r.key.type != lotrecords::kPairTableType) {
            records.emplace(std::pair(r.key.type, r.key.instance), &r);
        }
    }
    return records;
}

} // namespace

bool sameBuilding(const dbpf::PackageImage& a, const dbpf::PackageImage& b) {
    return std::ranges::equal(comparedRecords(a), comparedRecords(b),
                              [](const auto& x, const auto& y) { return x.first == y.first && sameBody(*x.second, *y.second); });
}

bool sameLotBounds(const dbpf::PackageImage& a, const dbpf::PackageImage& b) {
    const auto boundsOf = [](const dbpf::PackageImage& package) {
        const auto world = std::ranges::find(package.resources, types::kWorldDatabase, [](const auto& r) { return r.key.type; });
        return world != package.resources.end() ? worlddb::readAnyVersion(bodyOf(*world)) : std::nullopt;
    };
    const auto first = boundsOf(a), second = boundsOf(b);
    return first && second && first->values == second->values;
}

void copyBuilding(dbpf::PackageImage& to, const dbpf::PackageImage& from) {
    for (const auto& record : from.resources) {
        if (!sharedByBuilding(record.key)) {
            continue;
        }
        const auto held = std::ranges::find(to.resources, record.key, &dbpf::StoredResource::key);
        if (held != to.resources.end()) {
            *held = record;
        } else {
            to.resources.push_back(record);
            to.dataOrder.push_back(to.resources.size() - 1);
        }
    }
}

int putLightingFile(dbpf::PackageImage& package, const Lot& lot) {
    const auto world = std::ranges::find(package.resources, types::kWorldDatabase, [](const auto& r) { return r.key.type; });
    auto record = world != package.resources.end() ? worlddb::readAnyVersion(bodyOf(*world)) : std::nullopt;
    if (!record || record->text == lot.lightingFile) {
        return 0;
    }
    record->text = lot.lightingFile;
    *world = dbpf::storeResource(world->key, worlddb::writeRecord(*record));
    return 1;
}

int putBuildRecords(dbpf::PackageImage& package, const Lot& lot) {
    // A lot saved without a storey below the ground gets one only once something is built there.
    if (storeyBelowEmpty(lot)) {
        const auto world = std::ranges::find(package.resources, types::kWorldDatabase, [](const auto& r) { return r.key.type; });
        const auto record = world != package.resources.end() ? worlddb::readAnyVersion(bodyOf(*world)) : std::nullopt;
        if (record && record->values[kLowestLevel] == 0) {
            Lot saved = lot;
            closeStoreyBelow(saved);
            return putBuildRecords(package, saved);
        }
    }
    std::vector<std::pair<std::size_t, dbpf::StoredResource>> written;
    try {
        for (std::size_t i = 0; i < package.resources.size(); ++i) {
            if (const auto record = buildRecord(package.resources[i], lot)) {
                written.emplace_back(i, dbpf::storeResource(package.resources[i].key, *record));
            }
        }
    } catch (const std::exception& ex) {
        diag::warning(std::string("save: the lot's build data is kept as it was loaded: ") + ex.what());
        return 0;
    }
    // Wall graphs the lot holds that the package doesn't (the layers a shipped lot lacks) go after the
    // others, and with the stages' sides their coverings and pattern map, and with the arches theirs,
    // which every lot the game saves has.
    std::vector<std::pair<dbpf::ResourceKey, std::vector<std::uint8_t>>> added;
    const auto missing = [&](const dbpf::ResourceKey& key) {
        return std::ranges::none_of(package.resources, [&](const dbpf::StoredResource& r) { return r.key == key; });
    };
    try {
        for (const auto& [instance, graph] : lot.wallLayers) {
            const dbpf::ResourceKey key{types::kWallGraph, kLocalGroup, instance, 0};
            if (missing(key)) {
                added.emplace_back(key, wallgraph::write(graph));
            }
        }
        // A lot last saved before there were awnings has no grid for them.
        const dbpf::ResourceKey awnings{types::kArray3D, kLocalGroup, kAwningGridInstance, 0};
        if (const auto grid = lot.grids.find(kAwningGridInstance); grid != lot.grids.end() && missing(awnings)) {
            const auto& g = grid->second;
            added.emplace_back(awnings, lotgrid::writeGrid({true, g.width, g.height, g.levels, g.elements}));
        }
        // So does a terrain paint the lot didn't have before.
        for (std::size_t n = 0; lot.terrainTextures && n < lot.terrainTextures->paints.size(); ++n) {
            const dbpf::ResourceKey map{types::kArray2D, kLocalGroup, kFirstPaintMapInstance + static_cast<std::uint32_t>(n), 0};
            if (const auto grid = lot.flatGrids.find(map.instance); grid != lot.flatGrids.end() && missing(map)) {
                const auto& g = grid->second;
                added.emplace_back(map, lotgrid::writeGrid({false, g.width, g.height, 1, g.elements}));
            }
        }
        const dbpf::ResourceKey roundCorners{lotrecords::kFourWordTableType, kLocalGroup, 0, 0};
        if (!lot.curvedPools.empty() && missing(roundCorners)) {
            added.emplace_back(roundCorners, curvedPoolRecord(lot.curvedPools));
        }
        const dbpf::ResourceKey roofList{roofs::kType, kLocalGroup, 0, 0};
        if (!lot.roofs.empty() && missing(roofList)) {
            added.emplace_back(roofList, roofs::write(lot.roofs));
        }
        if (lot.wallLayers.contains(kArchWallGraphInstance)) {
            const dbpf::ResourceKey arches{types::kWallLayer, kLocalGroup, kArchWallLayerInstance, 0};
            if (missing(arches)) {
                added.emplace_back(arches, walllayer::write(lot.archCoverings));
            }
        }
        if (lot.wallLayers.contains(kStageWallGraphInstance)) {
            const dbpf::ResourceKey coverings{types::kWallLayer, kLocalGroup, kStageWallLayerInstance, 0};
            const dbpf::ResourceKey patterns{types::kPatternMap, kLocalGroup, kStageWallPatternMapInstance, 0};
            if (missing(coverings)) {
                added.emplace_back(coverings, walllayer::write(lot.stageWallCoverings));
            }
            if (missing(patterns)) {
                added.emplace_back(patterns, stringmap::write(lot.stageWallPatterns));
            }
        }
    } catch (const std::exception& ex) {
        diag::warning(std::string("save: the lot's build data is kept as it was loaded: ") + ex.what());
        return 0;
    }
    for (auto& [i, stored] : written) {
        package.resources[i] = std::move(stored);
    }
    for (const auto& [key, record] : added) {
        package.resources.push_back(dbpf::storeResource(key, record));
        package.dataOrder.push_back(package.resources.size() - 1);
    }
    return static_cast<int>(written.size() + added.size());
}

} // namespace ts2::content
