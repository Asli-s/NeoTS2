#include "content/lot.hpp"
#include "content/round_pool_corner.hpp"

#include "formats/binary_reader.hpp"
#include "formats/cobject.hpp"
#include "formats/dbpf.hpp"
#include "formats/guid_table.hpp"
#include "formats/lot_records.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/resource_types.hpp"
#include "formats/scenegraph.hpp"
#include "formats/simi.hpp"
#include "formats/srel.hpp"
#include "formats/world_db.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace ts2::content {

namespace {

constexpr std::size_t kObjectIdField = 0x0B;
constexpr std::uint32_t kRoomGraphInstance = 5;

// cWorldDB: the usual 64-byte name, class id, version and class name, then six ints. Versions from 7
// add a flag and, when it is set, the name of the lot's lighting file.
WorldBounds parseWorldBounds(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.skip(64);
    r.u32();
    r.u32();
    const auto name = r.bytes(r.u8());
    if (std::string(name.begin(), name.end()) != "cWorldDB") {
        throw std::runtime_error("cWorldDB: unexpected class name");
    }
    WorldBounds b;
    b.minX = r.i32();
    b.minY = r.i32();
    b.minLevel = r.i32();
    b.maxX = r.i32();
    b.maxY = r.i32();
    b.maxLevel = r.i32();
    // Far beyond any lot. A broken file's bounds could overflow the arithmetic done with them.
    constexpr std::int32_t kFarthest = 1 << 16;
    for (const std::int32_t v : {b.minX, b.minY, b.minLevel, b.maxX, b.maxY, b.maxLevel}) {
        if (v < -kFarthest || v > kFarthest) {
            throw std::runtime_error("cWorldDB: bounds out of range");
        }
    }
    if (b.maxX < b.minX || b.maxY < b.minY || b.maxLevel < b.minLevel) {
        throw std::runtime_error("cWorldDB: bounds the wrong way round");
    }
    return b;
}

// Lots the game shipped and never saved lack the wall layers later packs added. The game saves each
// as the lot's wall graph header with no points, room 0 alone and no walls, until walls go in, so
// the wall manager gets those to fill and a save to write. The stages' sides are one of them. A layer
// the file has but that couldn't be read is left out, so a save keeps the file's copy.
void addMissingWallLayers(Lot& lot, const std::vector<std::uint32_t>& unreadable) {
    const auto source = lot.wallLayers.find(kWallGraphInstance);
    if (source == lot.wallLayers.end()) {
        return;
    }
    for (const std::uint32_t instance : kWallLayerInstances) {
        if (lot.wallLayers.contains(instance) || std::ranges::find(unreadable, instance) != unreadable.end()) {
            continue;
        }
        wallgraph::WallGraph empty = source->second;
        empty.counters = {};
        empty.points.clear();
        empty.rooms = {0};
        empty.walls.clear();
        lot.wallLayers.emplace(instance, std::move(empty));
    }
}

// The game takes a version 2 wall graph's size from the lot's grids, as the record's is often wrong. A graph has
// one more corner than tiles along each side, as the floor height grid has.
void sizeOldWallGraphs(Lot& lot) {
    const auto grid = lot.grids.find(kFloorHeightGridInstance);
    if (grid == lot.grids.end()) {
        return;
    }
    const auto size = [&heights = grid->second](wallgraph::WallGraph& graph) {
        if (graph.version == wallgraph::kUnsizedVersion) {
            graph.width = static_cast<std::int32_t>(heights.width);
            graph.height = static_cast<std::int32_t>(heights.height);
            graph.version = wallgraph::kWrittenVersion;
        }
    };
    if (lot.roomGraph) {
        size(*lot.roomGraph);
    }
    if (lot.stageWalls) {
        size(*lot.stageWalls);
    }
    for (auto& [instance, graph] : lot.wallLayers) {
        size(graph);
    }
    for (auto& [instance, graph] : lot.layerGraphs) {
        size(graph);
    }
}

xobj::RecordKind recordKind(std::uint32_t resourceType) {
    return resourceType == types::kSavedPerson               ? xobj::RecordKind::Person
           : resourceType == types::kSavedObjectWithMaterial ? xobj::RecordKind::ObjectWithMaterial
                                                             : xobj::RecordKind::Object;
}

// A wall's place: its level and its two ends in half tiles, the lower end first.
using WallPlace = std::tuple<std::int32_t, std::int64_t, std::int64_t, std::int64_t, std::int64_t>;

std::optional<WallPlace> placeOf(const wallgraph::Wall& wall,
                                 const std::unordered_map<std::int32_t, const wallgraph::Point*>& points) {
    const auto a = points.find(wall.from), b = points.find(wall.to);
    if (a == points.end() || b == points.end()) {
        return std::nullopt;
    }
    auto halves = [](float v) -> std::optional<std::int64_t> {
        if (!std::isfinite(v) || std::fabs(v) > 1e6f) {
            return std::nullopt;
        }
        return std::llround(static_cast<double>(v) * 2);
    };
    const auto ax = halves(a->second->x), ay = halves(a->second->y), bx = halves(b->second->x), by = halves(b->second->y);
    if (!ax || !ay || !bx || !by) {
        return std::nullopt;
    }
    const WallPlace forward{a->second->level, *ax, *ay, *bx, *by}, backward{a->second->level, *bx, *by, *ax, *ay};
    return std::min(forward, backward);
}

std::unordered_map<std::int32_t, const wallgraph::Point*> pointsOf(const wallgraph::WallGraph& graph) {
    std::unordered_map<std::int32_t, const wallgraph::Point*> points;
    for (const auto& p : graph.points) {
        points.emplace(p.id, &p);
    }
    return points;
}

} // namespace

std::vector<walllayer::Entry> coveringsOfRoomWalls(const wallgraph::WallGraph& rooms, const wallgraph::WallGraph& walls,
                                                   const std::vector<walllayer::Entry>& coverings) {
    std::unordered_map<std::int32_t, const walllayer::Entry*> byWall;
    for (const auto& c : coverings) {
        byWall.emplace(static_cast<std::int32_t>(c.wall), &c);
    }
    const auto wallPoints = pointsOf(walls);
    std::map<WallPlace, const walllayer::Entry*> byPlace;
    for (const auto& w : walls.walls) {
        const auto place = placeOf(w, wallPoints);
        const auto covering = byWall.find(w.id);
        if (place && covering != byWall.end()) {
            byPlace.emplace(*place, covering->second);
        }
    }
    const auto roomPoints = pointsOf(rooms);
    std::vector<walllayer::Entry> out;
    for (const auto& w : rooms.walls) {
        const auto place = placeOf(w, roomPoints);
        const auto covering = place ? byPlace.find(*place) : byPlace.end();
        if (covering != byPlace.end()) {
            walllayer::Entry e = *covering->second;
            e.wall = static_cast<std::uint32_t>(w.id);
            out.push_back(e);
        }
    }
    return out;
}

void refreshRoomWalls(Lot& lot) {
    const auto rooms = lot.wallLayers.find(kRoomGraphInstance);
    if (rooms == lot.wallLayers.end()) {
        return;
    }
    lot.roomGraph = rooms->second;
    for (const std::uint32_t instance : kLayerGraphInstances) {
        if (const auto layer = lot.wallLayers.find(instance); layer != lot.wallLayers.end()) {
            lot.layerGraphs.insert_or_assign(instance, layer->second);
        }
    }
    if (const auto walls = lot.wallLayers.find(kWallGraphInstance); walls != lot.wallLayers.end()) {
        lot.wallCoverings = coveringsOfRoomWalls(*lot.roomGraph, walls->second, lot.savedWallCoverings);
    }
    if (const auto stage = lot.wallLayers.find(kStageWallGraphInstance); stage != lot.wallLayers.end()) {
        lot.stageWalls = stage->second;
    }
}

std::vector<CurvedPoolCorner> curvedPoolCorners(std::span<const std::uint8_t> data) {
    constexpr std::size_t kEntryWords = 4;
    constexpr std::uint32_t kMaxSide = 256;  // lots are at most this many tiles a side
    // More corners than 2 by 2 blocks fit on the largest lot is a broken file.
    constexpr std::size_t kMaxCorners = kMaxSide * kMaxSide / 4;
    const auto table = lotrecords::readWordTable(data);
    std::vector<CurvedPoolCorner> out;
    if (!table || table->type != lotrecords::kFourWordTableType) {
        return out;
    }
    for (std::size_t i = 0; i + kEntryWords <= table->words.size() && out.size() < kMaxCorners; i += kEntryWords) {
        const auto x = table->words[i + 1], y = table->words[i + 2], direction = table->words[i + 3];
        if (x < 1 || y < 1 || x >= kMaxSide || y >= kMaxSide || direction > 6 || direction % 2 != 0) {
            continue;
        }
        out.push_back({static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), static_cast<std::int32_t>(direction), table->words[i]});
    }
    return out;
}

void useFallbackTypes(Lot& lot, const std::function<bool(std::uint32_t)>& installed) {
    // The game deletes objects of these types as the lot loads.
    constexpr std::uint32_t kPlaceholder = 0x3C08965F, kTemplatePerson = 0x7FD96B54;
    for (LotObject& object : lot.objects) {
        if (!object.type || object.type->kind == objt::kPersonKind) {
            continue;
        }
        if (object.type->guid == kDebugHugGuid) {
            object.type->guid = 0;
            continue;
        }
        const std::uint32_t other = object.type->secondGuid;
        if (other == 0 || other == object.type->guid || other == kDebugHugGuid || other == kPlaceholder || other == kTemplatePerson ||
            installed(object.type->guid) || !installed(other)) {
            continue;
        }
        object.type->guid = other;
        object.fallback = true;
        // What the missing type's model was doing doesn't fit the model of this one.
        lot.objectModels.erase(object.id);
        lot.savedAnimations.erase(object.id);
        lot.savedJoints.erase(object.id);
        lot.savedBlends.erase(object.id);
    }
}

Lot loadLotGround(const std::filesystem::path& path) {
    dbpf::Package package{path};
    Lot lot;
    for (const auto& e : package.entries()) {
        try {
            if (e.key.type == types::kWallGraph && e.key.instance == kRoomGraphInstance) {
                lot.roomGraph = wallgraph::parse(package.read(e));
            } else if (e.key.type == types::kArray3D &&
                       (e.key.instance == kFloorGridInstance || e.key.instance == kFloorHeightGridInstance || e.key.instance == kSurfaceGridInstance)) {
                lot.grids.emplace(e.key.instance, array3d::parse(package.read(e)));
            } else if (e.key.type == types::kArray2D && e.key.instance == kWaterHeightGridInstance) {
                lot.flatGrids.emplace(e.key.instance, terrain::parseArray2D(package.read(e)));
            } else if (e.key.type == lotrecords::kFourWordTableType) {
                readCurvedPools(lot, package.read(e));
            }
        } catch (const std::exception& ex) {
            lot.problems.push_back({e.key.instance, std::string("ground: ") + ex.what()});
        }
    }
    sizeOldWallGraphs(lot);
    return lot;
}

Lot loadLot(const std::filesystem::path& path) {
    dbpf::Package package{path};
    Lot lot;
    std::optional<wallgraph::WallGraph> wallGraph;
    std::vector<std::uint32_t> unreadableLayers;
    bool haveTypes = false;
    bool haveMap = false;
    std::map<std::uint32_t, std::vector<const dbpf::IndexEntry*>> records;
    std::map<std::uint32_t, bool> personSceneRecords;  // whether each read scene record is a Sim's
    guid_table::Pairs guids;
    bool exportedRemap = false;
    std::map<std::uint32_t, std::vector<scenegraph::Link>> outfitReferences;  // the parts of the lot's outfits
    for (const auto& e : package.entries()) {
        if (e.key.type == types::kObjectTypeTable) {
            lot.types = objt::parse(package.read(e));
            haveTypes = true;
        } else if (e.key.type == types::kObjectMap && e.key.instance == 1) {
            lot.objectMap = objm::parse(package.read(e));
            haveMap = true;
        } else if (e.key.type == types::kObjectMap && e.key.instance == 2) {
            try {
                lot.objectGroups = objm::parseGroups(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("object groups: ") + ex.what()});
            }
        } else if (e.key.type == types::kWorldDatabase) {
            try {
                const auto body = package.read(e);
                lot.worldBounds = parseWorldBounds(body);
                if (auto record = worlddb::readRecord(body)) {
                    lot.lightingFile = std::move(record->text);
                }
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("world bounds: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallGraph && e.key.instance == kRoomGraphInstance) {
            lot.roomGraph = wallgraph::parse(package.read(e));
            lot.wallLayers.insert_or_assign(e.key.instance, *lot.roomGraph);
        } else if (e.key.type == types::kWallGraph && e.key.instance == kWallGraphInstance) {
            try {
                wallGraph = wallgraph::parse(package.read(e));
                lot.wallLayers.insert_or_assign(e.key.instance, *wallGraph);
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("wall graph: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallGraph && e.key.instance == kStageWallGraphInstance) {
            try {
                lot.stageWalls = wallgraph::parse(package.read(e));
                // The wall manager edits it with the other layers.
                lot.wallLayers.insert_or_assign(e.key.instance, *lot.stageWalls);
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("stage wall graph: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallLayer && e.key.instance == kArchWallLayerInstance) {
            try {
                lot.archCoverings = walllayer::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("arch wall layer: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallLayer && e.key.instance == kStageWallLayerInstance) {
            try {
                lot.stageWallCoverings = walllayer::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("stage wall layer: ") + ex.what()});
            }
        } else if (e.key.type == types::kPatternMap && e.key.instance == kStageWallPatternMapInstance) {
            try {
                lot.stageWallPatterns = stringmap::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("stage pattern map: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallGraph &&
                   std::ranges::find(kLayerGraphInstances, e.key.instance) != std::end(kLayerGraphInstances)) {
            lot.layerGraphs.insert_or_assign(e.key.instance, wallgraph::parse(package.read(e)));
            lot.wallLayers.insert_or_assign(e.key.instance, lot.layerGraphs.at(e.key.instance));
        } else if (e.key.type == types::kWallGraph &&
                   std::ranges::find(kWallLayerInstances, e.key.instance) != std::end(kWallLayerInstances)) {
            try {
                lot.wallLayers.insert_or_assign(e.key.instance, wallgraph::parse(package.read(e)));
            } catch (const std::exception& ex) {
                unreadableLayers.push_back(e.key.instance);
                lot.problems.push_back({e.key.instance, std::string("wall graph: ") + ex.what()});
            }
        } else if (e.key.type == lotrecords::kRoutingAggregateType) {
            if (auto aggregate = lotrecords::readRoutingAggregate(package.read(e))) {
                if (auto routes = lotrecords::readRouteObjects(*aggregate); routes && !routes->empty()) {
                    lot.savedRoutes.insert_or_assign(e.key.instance, std::move(*routes));
                    if (aggregate->extra) {
                        lot.savedRoutePauses.insert_or_assign(e.key.instance, *aggregate->extra);
                    }
                }
                if (!aggregate->list.empty()) {
                    lot.savedDestinations.insert_or_assign(e.key.instance, std::move(aggregate->list));
                }
            }
        } else if (e.key.type == types::kSceneObject) {
            try {
                const auto data = package.read(e);
                lot.objectModels[e.key.instance] = scenegraph::parseSceneObject(data).model;
                try {
                    auto saved = cobject::parse(data);
                    personSceneRecords[e.key.instance] = saved.outerTag == cobject::kPersonTag;
                    if (!saved.animations.empty()) {
                        lot.savedAnimations.emplace(e.key.instance, std::move(saved.animations));
                    }
                    if (saved.walks) {
                        lot.savedWalks.emplace(e.key.instance, std::move(*saved.walks));
                    }
                    if (saved.lastClip && saved.outerTag == cobject::kPersonTag) {
                        lot.savedLastClips.emplace(e.key.instance, *saved.lastClip);
                    }
                    if (!saved.joints.empty()) {
                        lot.savedJoints.emplace(e.key.instance, std::move(saved.joints));
                    }
                    if (!saved.blends.empty()) {
                        lot.savedBlends.emplace(e.key.instance, std::move(saved.blends));
                    }
                    if (saved.position) {
                        lot.savedPositions.emplace(e.key.instance, *saved.position);
                    }
                } catch (const std::exception& ex) {
                    lot.problems.push_back({e.key.instance, std::string("saved animations: ") + ex.what()});
                }
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("scene object: ") + ex.what()});
            }
        } else if (e.key.type == types::kSimRelationship) {
            const auto from = static_cast<std::int16_t>(e.key.instance >> 16);
            const auto to = static_cast<std::int16_t>(e.key.instance & 0xFFFF);
            try {
                lot.relationships[{from, to}] = srel::parse(package.read(e)).values;
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("relationship: ") + ex.what()});
            }
        } else if (e.key.type == types::kDataTables) {
            try {
                lot.dataTables.emplace(e.key.instance, datatables::parse(package.read(e)));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("data tables: ") + ex.what()});
            }
        } else if (e.key.type == types::kArray3D) {
            try {
                if (e.key.instance == kListGridInstance) {
                    lot.listGrids.emplace(e.key.instance, array3d::parseLists(package.read(e)));
                } else {
                    lot.grids.emplace(e.key.instance, array3d::parse(package.read(e)));
                }
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("grid: ") + ex.what()});
            }
        } else if (e.key.type == types::kArray2D) {
            try {
                lot.flatGrids.emplace(e.key.instance, e.key.instance == kByteListGridInstance
                                                          ? terrain::parseByteLists(package.read(e))
                                                          : terrain::parseArray2D(package.read(e)));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("flat grid: ") + ex.what()});
            }
        } else if (e.key.type == types::kLotTexture) {
            try {
                lot.terrainTextures = terrain::parseLotTexture(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("terrain textures: ") + ex.what()});
            }
        } else if (e.key.type == types::kPatternMap &&
                   (e.key.instance == kFloorPatternMapInstance || e.key.instance == kWallPatternMapInstance)) {
            try {
                (e.key.instance == kFloorPatternMapInstance ? lot.floorPatterns : lot.wallPatterns) =
                    stringmap::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("pattern map: ") + ex.what()});
            }
        } else if (e.key.type == types::kWallLayer && e.key.instance == kWallCoveringLayerInstance) {
            try {
                lot.wallCoverings = walllayer::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("wall layer: ") + ex.what()});
            }
        } else if (e.key.type == lotrecords::kPairTableType && e.key.instance == kStandInWallsInstance) {
            if (const auto table = lotrecords::readPairTable(package.read(e), false)) {
                lot.standInWalls.insert(table->numbers.begin(), table->numbers.end());
            }
        } else if (e.key.type == types::kFencePostLayer) {
            try {
                lot.fencePosts = fencepostlayer::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("fence posts: ") + ex.what()});
            }
        } else if (e.key.type == simi::kType) {
            try {
                const auto bytes = package.read(e);
                auto state = simi::parse(bytes);
                lot.globals = std::move(state.globals);
                lot.randomState = state.randomState;
                lot.simulatorTicks = state.ticks;
                if (const auto record = simi::readRecord(bytes)) {
                    lot.householdBudget = simi::budgetOf(*record);
                }
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("simulator state: ") + ex.what()});
            }
        } else if (e.key.type == lotrecords::kSgSystemType) {
            if (const auto system = lotrecords::readSgSystem(package.read(e))) {
                lot.savedClock = static_cast<std::int32_t>(system->values[0]);
            }
        } else if (e.key.type == lotrecords::kFourWordTableType) {
            readCurvedPools(lot, package.read(e));
        } else if (e.key.type == types::kRoofs) {
            try {
                lot.roofs = roofs::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("roofs: ") + ex.what()});
            }
        } else if (e.key.type == types::kGuidTable && e.key.instance == 1) {
            try {
                guids = guid_table::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("guid table: ") + ex.what()});
            }
        } else if (e.key.type == types::kImportSignature) {
            lot.importSignatures.push_back(e.key.instance);
        } else if (e.key.type == types::kNeighborRemapOther && e.key.instance == 2) {
            // The game looks for these tables first, so they win over the others. One that can't be
            // read at all, such as data that doesn't decompress, leaves the others in use.
            try {
                lot.neighborRemap = neighbor_remap::parseExport(package.read(e));
                exportedRemap = true;
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("neighbor remap: ") + ex.what()});
            }
        } else if (e.key.type == types::kNeighborRemap && e.key.instance == 2) {
            try {
                neighbor_remap::NeighborRemap tables = neighbor_remap::parse(package.read(e));
                lot.lotRemap = std::move(tables.lots);
                if (!exportedRemap) {
                    lot.neighborRemap = std::move(tables);
                }
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("neighbor remap: ") + ex.what()});
            }
        } else if (e.key.type == types::kAgeData && e.key.instanceHigh == types::kLotOutfitInstanceHigh) {
            lot.outfitNumbers.insert(e.key.instance);
            try {
                lot.outfits[e.key.instance].properties = propset::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("work outfit: ") + ex.what()});
            }
        } else if (e.key.type == reflist::kType && e.key.instanceHigh == types::kLotOutfitInstanceHigh) {
            try {
                outfitReferences[e.key.instance] = reflist::parse(package.read(e));
            } catch (const std::exception& ex) {
                lot.problems.push_back({e.key.instance, std::string("work outfit: ") + ex.what()});
            }
        } else if (e.key.type == types::kSavedObject || e.key.type == types::kSavedObjectWithMaterial ||
                   e.key.type == types::kSavedPerson) {
            records[e.key.instance].push_back(&e);
        }
    }
    for (auto& [number, outfit] : lot.outfits) {
        if (const auto parts = outfitReferences.find(number); parts != outfitReferences.end()) {
            outfit.references = std::move(parts->second);
        }
    }
    lot.savedWallCoverings = lot.wallCoverings;
    sizeOldWallGraphs(lot);
    addMissingWallLayers(lot, unreadableLayers);
    if (lot.roomGraph && wallGraph) {
        lot.wallCoverings = coveringsOfRoomWalls(*lot.roomGraph, *wallGraph, lot.wallCoverings);
    }
    if (!haveTypes && !haveMap && records.empty()) {
        return lot;
    }
    if (!haveTypes || !haveMap) {
        throw std::runtime_error("lot: missing object type table or object map");
    }
    // A lot copied from a template holds its Sims under their template GUIDs. The game takes each
    // object type's GUID through the lot's GUID table as it reads the types, so they load as the copies.
    for (objt::Entry& type : lot.types.entries) {
        type.guid = guid_table::map(guids, type.guid);
    }

    for (const auto& [id, candidates] : records) {
        const auto listed = lot.objectMap.typeIndexByObject.find(id);
        if (listed == lot.objectMap.typeIndexByObject.end()) {
            lot.staleRecords += candidates.size();
            continue;
        }
        const auto* type = lot.types.find(static_cast<std::uint16_t>(listed->second));
        if (!type) {
            lot.problems.push_back({id, "object map points at a missing type"});
            lot.staleRecords += candidates.size();
            continue;
        }
        const std::uint32_t wanted = type->kind == objt::kPersonKind ? types::kSavedPerson
                                     : (type->flag & 1)              ? types::kSavedObjectWithMaterial
                                                                     : types::kSavedObject;
        std::optional<LotObject> chosen;
        for (const auto* e : candidates) {
            if (e->key.type != wanted) {
                ++lot.staleRecords;
                continue;
            }
            std::optional<xobj::SavedObject> state;
            try {
                state = xobj::parse(package.read(*e), lot.objectMap.version, recordKind(e->key.type));
            } catch (const std::exception& ex) {
                lot.problems.push_back({id, ex.what()});
                continue;
            }
            if (static_cast<std::uint16_t>(state->data[kObjectIdField]) != id) {
                lot.problems.push_back({id, "object data field 0x0B is not the object's id"});
            }
            chosen = LotObject{id, e->key.type, *type, std::move(*state)};
        }
        if (!chosen) {
            lot.problems.push_back({id, "no record of the type the object table asks for"});
            continue;
        }
        lot.objects.push_back(std::move(*chosen));
    }
    // Ids are reused, so an object's scene record can be an older object's. A Sim's record under an
    // object, or an object's under a Sim, gives it no saved model, joints, morphs or animations.
    for (const auto& object : lot.objects) {
        const auto record = personSceneRecords.find(object.id);
        if (record != personSceneRecords.end() && object.type && record->second != (object.type->kind == objt::kPersonKind)) {
            lot.objectModels.erase(object.id);
            lot.savedJoints.erase(object.id);
            lot.savedBlends.erase(object.id);
            lot.savedAnimations.erase(object.id);
            lot.savedWalks.erase(object.id);
            lot.savedLastClips.erase(object.id);
            ++lot.staleRecords;
        }
    }
    for (const auto& [id, typeIndex] : lot.objectMap.typeIndexByObject) {
        if (!records.contains(id)) {
            lot.problems.push_back({id, "listed object has no saved record"});
        }
    }
    return lot;
}

int gridIndex(const Lot& lot, std::int64_t level) {
    // Clamped so that a broken save's values cannot overflow.
    constexpr std::int64_t kLimit = 1000;
    const std::int64_t lowest = lot.roomGraph ? lot.roomGraph->firstLevel : 0;
    return static_cast<int>(std::clamp<std::int64_t>(level - lowest, -kLimit, kLimit));
}

int gridLevel(const Lot& lot, std::int32_t storey) {
    return gridIndex(lot, std::int64_t{storey} - 1);
}

namespace {

void dropLevelsBelowGround(wallgraph::WallGraph& graph) {
    std::erase_if(graph.points, [](const wallgraph::Point& p) { return p.level < 0; });
    std::unordered_set<std::int32_t> kept;
    for (const auto& p : graph.points) {
        kept.insert(p.id);
    }
    std::erase_if(graph.walls, [&](const wallgraph::Wall& w) { return !kept.contains(w.from) || !kept.contains(w.to); });
    const std::int64_t levels = std::int64_t{graph.levels} + std::min(0, graph.firstLevel);
    graph.levels = static_cast<std::int32_t>(std::max<std::int64_t>(levels, 0));
    graph.firstLevel = 0;
}

} // namespace

Lot fromGroundStorey(const Lot& lot) {
    Lot view = lot;
    const int ground = groundGridLevel(lot);
    if (ground <= 0) {
        return view;
    }
    const std::uint32_t levels = lot.grids.at(kFloorGridInstance).levels;
    for (auto& [instance, grid] : view.grids) {
        if (grid.levels != levels) {
            continue;
        }
        const std::size_t below = std::min(grid.elements.size(), static_cast<std::size_t>(ground) * grid.width * grid.height * grid.elementSize);
        grid.elements.erase(grid.elements.begin(), grid.elements.begin() + static_cast<std::ptrdiff_t>(below));
        grid.levels -= static_cast<std::uint32_t>(ground);
    }
    for (auto& [instance, grid] : view.listGrids) {
        if (grid.levels != levels) {
            continue;
        }
        const std::size_t below = std::min(grid.cells.size(), static_cast<std::size_t>(ground) * grid.width * grid.height);
        grid.cells.erase(grid.cells.begin(), grid.cells.begin() + static_cast<std::ptrdiff_t>(below));
        grid.levels -= static_cast<std::uint32_t>(ground);
    }
    if (view.roomGraph) {
        dropLevelsBelowGround(*view.roomGraph);
    }
    for (auto& [instance, graph] : view.layerGraphs) {
        dropLevelsBelowGround(graph);
    }
    if (view.stageWalls) {
        dropLevelsBelowGround(*view.stageWalls);
    }
    std::erase_if(view.fencePosts, [](const fencepostlayer::Post& p) { return p.level < 0; });
    return view;
}

int groundGridLevel(const Lot& lot) {
    const int level = gridIndex(lot, 0);
    const auto floors = lot.grids.find(kFloorGridInstance);
    return floors != lot.grids.end() && level >= 0 && static_cast<std::uint32_t>(level) < floors->second.levels ? level : 0;
}

int topGridLevel(const Lot& lot) {
    if (!lot.worldBounds) {
        return -1;
    }
    const int level = gridIndex(lot, lot.worldBounds->maxLevel);
    const auto floors = lot.grids.find(kFloorGridInstance);
    return floors != lot.grids.end() && level >= 0 && static_cast<std::uint32_t>(level) < floors->second.levels ? level : -1;
}

bool isBeachLocation(const WorldBounds& bounds, std::optional<std::uint8_t> beachSide, double x, double y, int mask) {
    // The far edges are the last tiles' far sides.
    const double minX = bounds.minX, minY = bounds.minY;
    const double maxX = static_cast<double>(bounds.maxX) + 1, maxY = static_cast<double>(bounds.maxY) + 1;
    if (!beachSide || !std::isfinite(x) || !std::isfinite(y) || x < minX || y < minY || x > maxX || y > maxY) {
        return false;
    }
    // A band from `from` to `from` + `size` tiles off the beach side's edge, ends included.
    const auto band = [&](double from, double size) {
        switch (*beachSide) {
        case 0: return std::trunc(maxX - from) - size <= x && x <= std::trunc(maxX - from);
        case 1: return from <= y && y <= from + size;
        case 2: return from <= x && x <= from + size;
        case 3: return std::trunc(maxY - from) - size <= y && y <= std::trunc(maxY - from);
        default: return false;
        }
    };
    double from = 0, size = 0;
    bool in = false;
    if (mask & 4) {
        from = 12;
        size = 8;
        in = band(from, size);
    }
    if (!in && (mask & 2)) {
        from = 8;
        size = 4;
        in = band(from, size);
    }
    if (!in && (mask & 1)) {
        from = 0;
        size = 8;
    }
    // The game tests the last band asked for again (or the empty band with no mask) when none matched.
    return in || band(from, size);
}

} // namespace ts2::content
