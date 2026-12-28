#include "game.hpp"

#include "content/install.hpp"
#include "content/nhood_catalog.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "scene/neighborhood_scene.hpp"
#include "sim/lot_move.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <chrono>
#include <format>
#include <future>
#include <memory>
#include <utility>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr float kTile = 10;

// The tool's materials (Materials.package, "Shaders for neighborhood"): the house rect's
// housePlacementOKHighlight and NotOK (lotselection-good/-bad at 0.15 alpha), the road rows'
// roadIndicatorOK and NotOK (lothighlight-roadghost-good/-bad at 0.75) and the front arrow's
// lotPlacementArrow (lot-placement-arrow, unlit and drawn without a depth test).
struct GhostMaterial {
    const char* texture;
    float alpha;
    bool arrow;  // drawn without a depth test
};
constexpr GhostMaterial kGhostMaterials[5] = {
    {"lotselection-good", 0.15f, false},
    {"lotselection-bad", 0.15f, false},
    {"lothighlight-roadghost-good", 0.75f, false},
    {"lothighlight-roadghost-bad", 0.75f, false},
    {"lot-placement-arrow", 1, true},
};

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

// An object the catalog doesn't list may stand on a lot, as in the game. Whether placing a lot takes
// it away is not known yet, and it stays.
ts2::sim::CatalogRules catalogRules(const std::map<std::uint32_t, ts2::content::NeighborhoodObjectType>& types) {
    ts2::sim::CatalogRules rules;
    rules.allowedOnLot = [&types](std::uint32_t guid) {
        const auto t = types.find(guid);
        return t == types.end() || t->second.allowedOnLot;
    };
    rules.removedByLot = [&types](std::uint32_t guid) {
        const auto t = types.find(guid);
        return t != types.end() && t->second.removedByLot;
    };
    return rules;
}

namespace {

// The ground's paint rules from the newest NeighborhoodTerrain.ini, none when it isn't there.
std::optional<ts2::nhood::PaintRules> readPaintRules(const std::filesystem::path& install) {
    const auto ini = ts2::content::newestDataFile(ts2::content::findProducts(install), "Sys/NeighborhoodTerrain.ini");
    if (!ini) {
        return std::nullopt;
    }
    std::ifstream in(*ini, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return ts2::nhood::parsePaintRules(text);
}

} // namespace

ts2::nhood::Terrain sceneTerrain(const ts2::nhood::TerrainRecord& r) {
    ts2::nhood::Terrain t;
    t.width = r.width;
    t.height = r.height;
    t.seaLevel = r.seaLevel;
    t.type = r.type;
    t.columns = r.heightColumns;
    t.rows = r.heightRows;
    t.heights = r.heights;
    return t;
}
std::vector<ts2::nhood::RoadTile> sceneRoads(const ts2::nhood::ObjectsRecord& objects) {
    std::vector<ts2::nhood::RoadTile> roads;
    for (const auto& r : objects.roads) {
        roads.push_back({r.center, r.bounds, r.corners, r.piece, r.sides});
    }
    return roads;
}

// A placing only takes entries out and changes heights, so the lists are walked side by side.
void plantChanges(const std::vector<ts2::nhood::PlacedRecord>& before, const std::vector<ts2::nhood::PlacedRecord>& after,
                  std::vector<app::MoveLotTool::Placed::Plant>& out) {
    std::size_t j = 0;
    for (const auto& b : before) {
        if (j < after.size() && after[j].type == b.type && after[j].position[0] == b.position[0] && after[j].position[1] == b.position[1]) {
            if (after[j].position[2] != b.position[2]) {
                out.push_back({b.position, b.bounds, after[j].position[2]});
            }
            ++j;
        } else {
            out.push_back({b.position, b.bounds, std::nullopt});
        }
    }
}

void Game::turnCarriedLot(int param) {
    const bool busy = neighborhoodCovered() || dialogOpen() || hoodRefreshing_.valid() || hoodSceneInUse() || loading(lotSimBuilding_) ||
                      moveLot_.saved.valid() || moveLot_.writing.valid() || placeLot_.saved.valid();
    if (busy) {
        return;
    }
    const auto step = static_cast<std::uint8_t>(param <= 0 ? 3 : 1);
    if (placeLot_.carrying()) {
        placeLot_.spot.facing = static_cast<std::uint8_t>((placeLot_.spot.facing + step) & 3);
        carryNewLot();
    } else if (moveLot_.lot != 0) {
        moveLot_.spot.facing = static_cast<std::uint8_t>((moveLot_.spot.facing + step) & 3);
        carryLot();
    }
}

void Game::moveLotMouse(const ts2::platform::Event& e, float x, float y, const std::array<float, 3>& ray, std::uint32_t under) {
    auto& tool = moveLot_;
    const auto [ux, uy] = toUi(x, y);
    const bool free = !neighborhoodCovered() && !dialogOpen() && !bulldozeAsk_.isOpen() && !bulldozingPopup_.isOpen() && !hoodRefreshing_.valid() &&
                      !hoodSceneInUse() && !loading(lotSimBuilding_) && !tool.saved.valid() && !tool.writing.valid();
    const auto ground = [&]() -> std::optional<std::array<float, 3>> {
        if (!hood_.scene.terrain) {
            return std::nullopt;
        }
        const auto camera = orbit_.camera();
        return app::hoodGroundHit(*hood_.scene.terrain, {camera.eye[0], camera.eye[1], camera.eye[2]}, ray);
    };
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == pf::Event::Type::MouseDown && left) {
        if (!free || screen_.over(ux, uy)) {
            return;
        }
        if (tool.lot == 0) {
            // A press over a movable lot shows the closed hand.
            showMoveLot(false, under);
            tool.pressed = tool.hover != 0;
            if (tool.pressed) {
                tool.cursor = app::Cursors::kHandHolding;
            }
        } else if (const auto at = ground()) {
            tool.turnFrom = std::array<float, 2>{(*at)[0], (*at)[1]};
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseMotion && tool.lot != 0) {
        const auto at = ground();
        if (!at) {
            return;
        }
        if (tool.turnFrom) {
            const auto facing = app::facingFromDrag((*tool.turnFrom)[0], (*tool.turnFrom)[1], (*at)[0], (*at)[1]);
            if (facing && *facing != tool.spot.facing) {
                tool.spot.facing = *facing;
                carryLot();
                tool.cursor = app::turnCursor(*facing);
            }
            return;
        }
        const auto tx = static_cast<std::int32_t>(std::floor((*at)[0] / 10)), ty = static_cast<std::int32_t>(std::floor((*at)[1] / 10));
        if (tx != tool.spot.x || ty != tool.spot.y || tool.instance < 0) {
            tool.spot.x = tx;
            tool.spot.y = ty;
            carryLot();
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseUp && left) {
        if (tool.lot != 0) {
            // A release while carrying places the lot where it fits, and keeps carrying it otherwise.
            tool.turnFrom.reset();
            if (free && !screen_.over(ux, uy)) {
                carryLot();
                if (tool.ok) {
                    placeCarriedLot();
                }
            }
            return;
        }
        const bool pressed = tool.pressed;
        tool.pressed = false;
        showMoveLot(false, under);
        if (pressed && free && !screen_.over(ux, uy) && tool.hover != 0) {
            pickUpLot(tool.hover);
        }
    }
}

void Game::loadLotRules() {
    auto& tool = moveLot_;
    if (!tool.data.valid()) {
        // Without the rules the tools can't check a spot, so a lot is never dropped then.
        tool.data = std::async(std::launch::async, [install = install_]() -> std::shared_ptr<const app::MoveLotTool::Data> {
                        try {
                            auto data = std::make_shared<app::MoveLotTool::Data>();
                            data->catalog = ts2::content::neighborhoodObjectTypes(ts2::content::findProducts(install));
                            data->tunables = app::readLotPlopTunables(install);
                            data->paints = readPaintRules(install);
                            return data;
                        } catch (const std::exception& e) {
                            ts2::diag::error(std::string("lots can't be moved or placed: their rules can't be read: ") + e.what());
                            return nullptr;
                        }
                    }).share();
    }
}

void Game::showMoveLot(bool overPanels, std::uint32_t lot) {
    auto& tool = moveLot_;
    loadLotRules();
    if (tool.lot == 0) {
        // A lot can be moved when its package is there, as the game asks of it.
        if (lot != 0 && !tool.movable.contains(lot)) {
            const auto file = openFolder_ / "Lots" /
                              (openFolder_.filename().u8string() + u8"_Lot" + std::filesystem::path(std::to_string(lot)).u8string() + u8".package");
            std::error_code ec;
            tool.movable[lot] = std::filesystem::exists(file, ec);
        }
        tool.hover = lot != 0 && tool.movable[lot] ? lot : 0;
        if (!tool.pressed) {
            tool.cursor = tool.hover != 0 ? app::Cursors::kHandOpen : app::Cursors::kArrow;
        }
    }
    hoodCursor_ = overPanels ? app::Cursors::kArrow : (tool.cursor != 0 ? tool.cursor : app::Cursors::kArrow);
    if (!dragFrom_ && !turnFrom_) {
        cursors_.show(hoodCursor_);
    }
}

bool readHoodOnce(app::MoveLotTool& tool, const std::filesystem::path& file, ts2::dbpf::PackageImage& package, std::optional<ts2::sim::MoveHood>& hood,
                  std::string& why) {
    std::error_code ec;
    const auto written = std::filesystem::last_write_time(file, ec);
    if (tool.read && !ec && tool.read->file == file && tool.read->written == written) {
        package = tool.read->package;
        hood = tool.read->hood;
        return true;
    }
    tool.read.reset();
    try {
        package = ts2::dbpf::readImage(readFile(file));
        hood = ts2::sim::readMoveHood(package, why);
    } catch (const std::exception& ex) {
        why = ex.what();
        hood.reset();
    }
    if (hood && !ec) {
        tool.read = app::MoveLotTool::ReadHood{file, written, package, *hood};
    }
    return hood.has_value();
}

void Game::pickUpLot(std::uint32_t lot) {
    auto& tool = moveLot_;
    saveDecorations();
    std::string why;
    readHoodOnce(tool, openPackage_, tool.package, tool.hood, why);
    if (tool.hood && !tool.hood->lots.contains(static_cast<std::int32_t>(lot))) {
        why = "it is not in the neighborhood";
        tool.hood.reset();
    }
    if (!tool.hood) {
        ts2::diag::error(std::format("lot {} could not be picked up: {}", lot, why));
        tool.hood.reset();
        return;
    }
    if (!tool.data.valid()) {
        showMoveLot(false, 0);
    }
    tool.lot = static_cast<std::int32_t>(lot);
    const auto& record = tool.hood->lots.at(tool.lot);
    tool.spot = {static_cast<std::int32_t>(record.x), static_cast<std::int32_t>(record.y), record.facing};
    tool.ok = false;
    tool.moved = {};
    hoodUi_.showTag(0, 0, 0);
}

void Game::carryLot() {
    auto& tool = moveLot_;
    if (tool.lot == 0 || !tool.hood || !hood_.scene.terrain) {
        return;
    }
    const auto& record = tool.hood->lots.at(tool.lot);
    const auto data = tool.data.get();
    if (!data) {
        tool.ok = false;
        return;
    }
    const auto rules = catalogRules(data->catalog);
    // MaxLotSlope is in degrees. The game turns it into the slope's tangent with this factor.
    const float maxSlope = std::tan(data->tunables.maxSlope * 0.0174444f);
    tool.ok = ts2::sim::checkLotSpot(*tool.hood, tool.lot, tool.spot, rules, maxSlope).ok;

    // The imposter follows, standing on the highest corner of the ground under it. Off the map it
    // stays where it was.
    float elevation = 0;
    std::memcpy(&elevation, &record.elevation, sizeof elevation);
    const auto rect = ts2::sim::lotRectAt(record, tool.spot);
    if (const auto highest = app::highestCorner(*hood_.scene.terrain, rect)) {
        const ts2::sim::LotSpot built{static_cast<std::int32_t>(record.x), static_cast<std::int32_t>(record.y), record.facing};
        moveCarriedImposter(tool.lot, app::imposterPlace(record, tool.spot, *highest) * app::imposterPlace(record, built, elevation).rigidInverse());
    }

    // The ghost marks the lot's own road sides, turned to the spot.
    const unsigned turn = (static_cast<unsigned>(tool.spot.facing) - record.own.ownFacing + 4) & 3;
    std::array<bool, 4> roadSides{};
    for (unsigned i = 0; i < 4; ++i) {
        roadSides[(turn + i) % 4] = (record.own.roadSides >> i & 1) != 0;
    }
    showLotGhost(rect, roadSides, tool.spot.facing, tool.ok);
}

void Game::showLotGhost(const ts2::sim::TileRect& rect, const std::array<bool, 4>& roadSides, std::uint8_t facing, bool ok) {
    auto& tool = moveLot_;
    if (!hood_.scene.terrain || !tool.data.valid()) {
        return;
    }
    const auto data = tool.data.get();
    if (!data) {
        return;
    }
    auto& scene = hood_.scene;
    const bool made = tool.mesh >= 0 && static_cast<std::size_t>(tool.mesh) < scene.meshes.size() && scene.meshes[tool.mesh].name == "lot move ghost" &&
                      tool.instance >= 0 && static_cast<std::size_t>(tool.instance) < scene.instances.size() &&
                      scene.instances[tool.instance].mesh == tool.mesh;
    if (!made) {
        for (std::size_t i = 0; i < tool.materials.size(); ++i) {
            tool.materials[i] = -1;
            const auto& m = kGhostMaterials[i];
            if (auto image = assets_.get()->texture(m.texture)) {
                ts2::scene::Material material;
                material.name = m.texture;
                material.color = {1, 1, 1, m.alpha};
                material.image = static_cast<int>(scene.images.size());
                material.alpha = ts2::scene::AlphaMode::Blend;
                material.unlit = true;
                // The game draws the arrow without a depth test, so the road and the carried house never hide it.
                material.overSurface = !m.arrow;
                material.depthTestOff = m.arrow;
                scene.images.push_back(std::move(*image));
                tool.materials[i] = static_cast<int>(scene.materials.size());
                scene.materials.push_back(std::move(material));
            } else {
                ts2::diag::warnOnce(std::string("lot move texture missing: ") + m.texture);
            }
        }
    }
    auto mesh = app::lotGhost(*scene.terrain, rect, roadSides, facing, data->tunables.highlightOffset, tool.materials[ok ? 0 : 1],
                              tool.materials[ok ? 2 : 3], tool.materials[4]);
    if (mesh.primitives.empty()) {
        // Off the map: an empty quad keeps the mesh drawable.
        ts2::scene::Primitive p;
        p.material = tool.materials[1];
        p.positions = {0, 0, 0, 0, 0, 0, 0, 0, 0};
        p.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
        p.uvs = {0, 0, 0, 0, 0, 0};
        p.indices = {0, 1, 2};
        mesh.primitives.push_back(std::move(p));
    }
    if (!made) {
        renderer_.addMaterials(scene);
        scene.meshes.push_back(std::move(mesh));
        tool.mesh = static_cast<int>(scene.meshes.size() - 1);
        renderer_.addMeshes(scene);
        auto& instance = scene.instances.emplace_back();
        instance.mesh = tool.mesh;
        instance.name = "lot move ghost";
        instance.neighborhoodOnly = true;
        instance.litOutdoors = true;
        tool.instance = static_cast<int>(scene.instances.size() - 1);
        renderer_.setInstance(scene, static_cast<std::size_t>(tool.instance));
    } else {
        scene.meshes[tool.mesh] = std::move(mesh);
        renderer_.replaceMeshes(scene, {static_cast<std::size_t>(tool.mesh)});
    }
    showHoodInstances();
}

void Game::moveCarriedImposter(std::int32_t carried, const ts2::scene::Transform& to) {
    moveImposter(carried, to, moveLot_.moved);
}

void Game::moveImposter(std::int32_t carried, const ts2::scene::Transform& to, ts2::scene::Transform& moved) {
    if (!hood_.scene.terrain) {
        return;
    }
    const ts2::scene::Transform step = to * moved.rigidInverse();
    moved = to;
    const auto lot = static_cast<std::uint32_t>(carried);
    for (auto& part : hood_.scene.terrain->imposters) {
        if (part.lot != lot) {
            continue;
        }
        for (std::size_t v = 0; v + 7 <= part.vertices.size(); v += 7) {
            step.apply(&part.vertices[v], true);
        }
    }
    renderer_.addImposters(hood_.scene);
    for (std::size_t i = 0; i < hood_.scene.instances.size(); ++i) {
        auto& instance = hood_.scene.instances[i];
        if (instance.imposterLot == lot) {
            instance.transform = step * instance.transform;
            renderer_.setPlace(i, instance.transform);
        }
    }
}

void Game::putLotBack() {
    auto& tool = moveLot_;
    if (tool.lot == 0) {
        return;
    }
    moveCarriedImposter(tool.lot, {});
    tool.lot = 0;
    tool.hood.reset();
    tool.package = {};
    tool.turnFrom.reset();
    tool.cursor = app::Cursors::kArrow;
    showHoodInstances();
}

ts2::scene::PaintedTerrain Game::groundToRepaint() const {
    ts2::scene::PaintedTerrain built;
    if (const auto& ground = hood_.scene.terrain) {
        built.columns = ground->columns;
        built.rows = ground->rows;
        built.alphaSize = ground->alphaSize;
        built.paintIds = ground->paintIds;
        built.roads = ground->roads;
        built.plantShades = ground->plantShades;
    }
    return built;
}

void repaintPlaced(MoveLotTool::Placed& out, const ts2::sim::MoveHood& hood, ts2::scene::PaintedTerrain built, const ts2::nhood::PaintRules& paints,
                   const ts2::scene::NeighborhoodLight& light, bool night, bool deepenSea) {
    if (built.columns == 0) {
        return;
    }
    if (deepenSea) {
        built.beachLots = app::beachLotsOf(hood);
    }
    out.beachLots = built.beachLots;
    out.ground = ts2::scene::repaintGround(built, sceneTerrain(hood.terrain), sceneRoads(hood.objects), paints, light);
    out.night = night;
}

void Game::placeCarriedLot() {
    auto& tool = moveLot_;
    if (options_.lock == nullptr) {
        ts2::diag::error("the lot could not be moved: the save folder is not held by this game");
        putLotBack();
        return;
    }
    tool.placing = tool.lot;
    // The game writes a moved lot's neighborhood only at its next save. This writes the package once
    // the lot is shown placed (see finishLotPlacing).
    tool.saved = std::async(std::launch::async, [file = openPackage_, data = tool.data.get(), lot = tool.lot, spot = tool.spot,
                                                 hood = std::move(*tool.hood), package = std::move(tool.package), built = groundToRepaint(),
                                                 light = hood_.times.now().terrain, night = hood_.times.atNight,
                                                 deepenSea = options_.smoothLotSkirts]() mutable {
        app::MoveLotTool::Placed out;
        try {
            const auto flora = hood.objects.flora;
            const auto decorations = hood.objects.decorations;
            ts2::sim::placeLot(hood, lot, spot, catalogRules(data->catalog));
            ts2::sim::writeMoveHood(hood, package);
            if (data->paints) {
                repaintPlaced(out, hood, std::move(built), *data->paints, light, night, deepenSea);
            }
            plantChanges(flora, hood.objects.flora, out.plants);
            plantChanges(decorations, hood.objects.decorations, out.plants);
            out.read = app::MoveLotTool::ReadHood{file, {}, std::move(package), std::move(hood)};
        } catch (const std::exception& ex) {
            out.problem = ex.what();
        }
        return out;
    });
    // The imposter stays where it was dropped until the lot is shown placed.
    tool.lot = 0;
    tool.hood.reset();
    tool.package = {};
    tool.cursor = app::Cursors::kArrow;
    hoodUi_.hideCard();
    showHoodInstances();
}

void Game::finishLotPlacing() {
    auto& tool = moveLot_;
    // When writing the moved neighborhood failed, it is read again from its file, so the view shows
    // what is saved.
    if (tool.writing.valid() && tool.writing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        if (const std::string problem = tool.writing.get(); !problem.empty()) {
            ts2::diag::error("the neighborhood could not be saved: " + problem);
            tool.read.reset();
            refreshNeighborhood();
        } else if (tool.read) {
            std::error_code ec;
            tool.read->written = std::filesystem::last_write_time(tool.read->file, ec);
            if (ec) {
                tool.read.reset();
            }
        }
    }
    if (!tool.saved.valid() || tool.saved.wait_for(std::chrono::seconds(0)) != std::future_status::ready || hoodSceneInUse()) {
        return;
    }
    auto placed = tool.saved.get();
    const std::int32_t lot = std::exchange(tool.placing, 0);
    if (!placed.problem.empty()) {
        if (lot == 0) {
            ts2::diag::error("the neighborhood's ground could not be changed: " + placed.problem);
            return;
        }
        ts2::diag::error("the lot could not be moved: " + placed.problem);
        moveCarriedImposter(lot, {});
        return;
    }
    ts2::diag::info(lot != 0 ? std::format("moved lot {}", lot) : "changed the neighborhood's ground");
    tool.movable.clear();
    const bool shown = showPlacedLot(lot, placed);
    tool.read = std::move(placed.read);
    if (shown && groundEdit_.from) {
        markPickedGround();
    }
    if (!tool.read || options_.lock == nullptr) {
        return;
    }
    writeChangedHood();
    if (!shown) {
        // The neighborhood built again reads the file, so it is written first.
        tool.writing.wait();
        finishLotPlacing();
        if (!hoodRefreshing_.valid()) {
            ts2::diag::info("the neighborhood is built again to show the change");
            refreshNeighborhood();
        }
    }
}

void Game::writeChangedHood() {
    auto& tool = moveLot_;
    tool.writing = std::async(std::launch::async, [lock = options_.lock, file = tool.read->file, package = tool.read->package]() {
        try {
            ts2::content::SaveWriter writer(*lock);
            writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            writer.commit();
            return std::string();
        } catch (const std::exception& ex) {
            return std::string(ex.what());
        }
    });
}

bool Game::showPlacedGround(app::MoveLotTool::Placed& placed) {
    auto& scene = hood_.scene;
    if (!placed.ground || !placed.read || !scene.terrain || placed.ground->waterTiles != scene.terrain->waterTiles) {
        return false;
    }
    const auto translation = [](const ts2::scene::Transform& t) { return std::array<float, 3>{t.m[3], t.m[7], t.m[11]}; };
    // A decoration that plays effects would need them moved too, which only a new build does.
    for (const auto& plant : placed.plants) {
        for (const auto& d : hood_.stats.effectDecorations) {
            if (d.pose.position == plant.from) {
                return false;
            }
        }
    }
    // The plants' instances, found by the ground they cover and where they stood.
    std::vector<std::pair<std::size_t, const app::MoveLotTool::Placed::Plant*>> plants;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const auto& instance = scene.instances[i];
        if (!instance.ground) {
            continue;
        }
        for (const auto& plant : placed.plants) {
            if (*instance.ground == plant.bounds && translation(instance.transform) == plant.from) {
                plants.emplace_back(i, &plant);
                break;
            }
        }
    }
    // The ground, lit as the neighborhood is now.
    auto& ground = *scene.terrain;
    auto& repaint = *placed.ground;
    ground.beachLots = std::move(placed.beachLots);
    ground.heights = std::move(repaint.heights);
    ground.normals = std::move(repaint.normals);
    ground.alphas = std::move(repaint.alphas);
    ground.roads = std::move(repaint.roads);
    ground.lightMap = placed.night == hood_.times.atNight
                          ? std::move(repaint.lightMap)
                          : ts2::scene::neighborhoodLightMap(ground.columns, ground.rows, ground.heights, ground.normals, ground.tileSize,
                                                             hood_.times.now().terrain, ground.plantShades);
    renderer_.setTerrainGround(ground);
    for (const auto& [i, plant] : plants) {
        auto& instance = scene.instances[i];
        if (!plant->z) {
            instance.hidden = true;
            continue;
        }
        instance.transform.m[11] = *plant->z;
        renderer_.setPlace(i, instance.transform);
    }
    placed.ground.reset();
    // The decorations bin's tool goes on from the neighborhood as saved, so the Hand Tool finds the
    // plants that are left.
    if (decorating_.hood) {
        decorating_.hood = placed.read->hood;
        decorating_.package = placed.read->package;
    }
    decorating_.pickerInstances = 0;
    return true;
}

// Changes the neighborhood view in place, as the game does: the ground and roads repainted, the
// plants moved or removed, and the moved lots' imposters, highlights, plumbobs and places.
bool Game::showPlacedLot(std::int32_t lot, app::MoveLotTool::Placed& placed) {
    auto& tool = moveLot_;
    auto& scene = hood_.scene;
    if (!placed.read || !scene.terrain) {
        return false;
    }
    const auto& hood = placed.read->hood;
    // The moved lots' descriptions, as the scene reads them.
    std::vector<std::pair<std::size_t, ts2::nhood::LotDescription>> lots;
    std::set<std::int32_t> moved = hood.changedLots;
    moved.insert(lot);
    for (const std::int32_t id : moved) {
        const auto record = hood.lots.find(id);
        const auto footprint = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                            [&](const ts2::scene::LotFootprint& f) { return f.id == static_cast<std::uint32_t>(id); });
        if (record == hood.lots.end() || footprint == hood_.stats.lotFootprints.end()) {
            continue;
        }
        try {
            lots.emplace_back(static_cast<std::size_t>(footprint - hood_.stats.lotFootprints.begin()),
                              ts2::nhood::parseLotDescription(ts2::nhood::writeLotDescriptionRecord(record->second)));
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("lot {} placed: {}", id, ex.what()));
            return false;
        }
    }

    if (!showPlacedGround(placed)) {
        return false;
    }
    auto& ground = *scene.terrain;
    for (const auto& [index, lotInfo] : lots) {
        auto& f = hood_.stats.lotFootprints[index];
        const ts2::scene::LotFootprint before = f;
        // As the scene places a lot: its tiles, turned as placed, and where the lot itself goes.
        const bool turned = ((static_cast<unsigned>(lotInfo.facing) - lotInfo.ownFacing) & 1) != 0;
        const float w = static_cast<float>(turned ? lotInfo.depth : lotInfo.width), d = static_cast<float>(turned ? lotInfo.width : lotInfo.depth);
        f.x0 = static_cast<float>(lotInfo.x) * kTile;
        f.y0 = static_cast<float>(lotInfo.y) * kTile;
        f.x1 = (static_cast<float>(lotInfo.x) + w) * kTile;
        f.y1 = (static_cast<float>(lotInfo.y) + d) * kTile;
        f.z = lotInfo.elevation;
        f.top = before.top + (lotInfo.elevation - before.z);
        const auto& record = hood.lots.at(static_cast<std::int32_t>(f.id));
        f.place = app::imposterPlace(record, {static_cast<std::int32_t>(lotInfo.x), static_cast<std::int32_t>(lotInfo.y), lotInfo.facing}, lotInfo.elevation);
        const auto rect = ts2::scene::effectTiles(lotInfo);
        f.highlightTiles = rect;
        // Its plumbob starts 2 above the top of its box, over the middle of its tiles less its road rows.
        f.effectAnchor = {static_cast<float>(rect[0] + rect[2]) * kTile / 2, static_cast<float>(rect[1] + rect[3]) * kTile / 2, f.top + 2};
        hood_.plumbobs.move(before.effectAnchor, f.effectAnchor);
        if (f.hasImposter) {
            // Only the carried lot's imposter moved while carried. Another starts where the scene has it.
            ts2::scene::Transform notCarried;
            const bool carried = static_cast<std::int32_t>(f.id) == lot;
            moveImposter(static_cast<std::int32_t>(f.id), f.place * before.place.rigidInverse(), carried ? tool.moved : notCarried);
        }
        for (const int instance : {f.highlight, f.placeholder}) {
            if (instance < 0 || static_cast<std::size_t>(instance) >= scene.instances.size()) {
                continue;
            }
            const auto mesh = static_cast<std::size_t>(scene.instances[static_cast<std::size_t>(instance)].mesh);
            if (mesh < scene.meshes.size() && !scene.meshes[mesh].primitives.empty()) {
                auto highlight = ts2::scene::lotHighlightMesh(ground, f, scene.meshes[mesh].primitives.front().material, instance == f.placeholder);
                if (!highlight.primitives.empty()) {
                    scene.meshes[mesh] = std::move(highlight);
                    renderer_.replaceMeshes(scene, {mesh});
                }
            }
        }
        for (auto& imposterLot : hood_.stats.imposterLots) {
            if (imposterLot.lot.id == f.id) {
                imposterLot.lot = lotInfo;
            }
        }
    }
    tool.moved = {};
    // A baker under way holds the lots as they were.
    if (imposterBaker_) {
        startImposterBaker(highImposters_);
    }
    showHoodInstances();
    return true;
}

} // namespace app
