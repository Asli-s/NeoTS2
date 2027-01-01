#include "game.hpp"

#include "game_shared.hpp"
#include "lot_daylight.hpp"
#include "lot_life.hpp"
#include "lot_light.hpp"
#include "lot_ui.hpp"
#include "lot_view.hpp"
#include "neighborhood.hpp"
#include "neighborhood_ui.hpp"
#include "report_upload.hpp"

#include "content/cameras.hpp"
#include "content/install.hpp"
#include "content/lighting_state.hpp"
#include "content/lot.hpp"
#include "content/material_scripts.hpp"
#include "content/neighborhood.hpp"
#include "content/storeys.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "platform/platform.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/object_lights.hpp"
#include "scene/pool_water.hpp"
#include "scene/season_dress.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace pf = ts2::platform;

namespace app {

namespace {

// The camera record saved in the lot for this camera. Empty when there is none or it can't be read.
std::optional<ts2::savedcamera::Record> savedLotCamera(const std::filesystem::path& lot, const ts2::camera::Config& rig) {
    try {
        ts2::dbpf::Package package{lot};
        const std::uint32_t instance = ts2::savedcamera::instanceOf(rig.name);
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::savedcamera::kType && e.key.instance == instance) {
                return ts2::savedcamera::readRecord(package.read(e));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("lot camera: the saved view can't be read: ") + ex.what());
    }
    return std::nullopt;
}

ts2::lotrecords::ViewRecord savedViewRecord(const std::filesystem::path& lot) {
    try {
        ts2::dbpf::Package package{lot};
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::lotrecords::kViewRecordType) {
                return ts2::lotrecords::readViewRecord(package.read(e)).value_or(ts2::lotrecords::ViewRecord{});
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("lot: how it was left can't be read: ") + ex.what());
    }
    return {};
}

// The season and snow a lot starts with (see lotWeather). `lived` says a household lives there.
ts2::scene::SeasonLook startingSeason(const std::filesystem::path& neighborhood, const std::filesystem::path& lot, std::uint32_t id, bool lived) {
    std::array<std::int32_t, 4> seasons = ts2::nhoodid::NeighborhoodId{}.seasons;
    bool home = lived;
    try {
        if (const auto identity = ts2::content::neighborhoodIdentity(neighborhood)) {
            seasons = identity->seasons;
        }
        ts2::dbpf::Package package(neighborhood);
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::nhood::kLotDescriptionType && e.key.instance == id) {
                home = home || ts2::nhood::parseLotDescription(package.read(e)).owner != 0;
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("lot: its season can't be told before it runs: ") + ex.what());
    }
    return ts2::scene::seasonLook(ts2::content::lotWeather(lot, seasons, home));
}

} // namespace

void Game::enterLot(std::uint32_t id, std::optional<app::MoveIn> moveIn) {
    if (freeCam_ && hoodOrbitBefore_) {
        toggleFreeCamera();
    }
    const auto file = openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(id).c_str())) + u8".package");
    ts2::diag::step(std::format("entering lot {}", id));
    if (!buildNeverEnteredLot(id, file)) {
        return;
    }
    if (!builtNewLot_) {
        reshapeMovedBeach(id, file);
    }
    enteredLot_ = id;
    // A household that moves in isn't the one travelling, whose trip goes on waiting for its lot.
    if (!moveIn && arrival() != nullptr) {
        travelTrip_ = arrival_->trip;
        arrival_.reset();
    }
    hoodSavedInLot_ = false;
    lotFile_ = file;
    // The lot reads its seasons from the neighborhood package, so picked ones are written first.
    saveSeasons();
    saveHoodCamera();
    buildLot(id, file, moveIn, {});
}

void Game::buildLot(std::uint32_t id, const std::filesystem::path& file, std::optional<app::MoveIn> moveIn, const std::filesystem::path& neighborhoodPackage) {
    lotLoadStarted_ = ts2::platform::ticksNs();
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == id; });
    std::optional<ts2::scene::LotFootprint> footprint;
    if (where != hood_.stats.lotFootprints.end()) {
        footprint = *where;
    }
    const ts2::scene::Scene* hoodScene = &hood_.scene;
    const std::string terrainType = hood_.stats.terrainType;
    app::NameTexts names;
    names.newborns.babies = {data_.text(kLiveText, kBabyBoyText), data_.text(kLiveText, kBabyGirlText)};
    names.newborns.puppies = {data_.text(kLiveText, kMalePuppyText), data_.text(kLiveText, kFemalePuppyText)};
    names.newborns.kittens = {data_.text(kLiveText, kMaleKittenText), data_.text(kLiveText, kFemaleKittenText)};
    for (const std::uint16_t table : kNameTables) {
        names.tables[table] = data_.texts(kLiveText, table);
        names.languageTables[table] = data_.languageTexts(kLiveText, table);
    }
    lotSimBuilding_ = std::async(std::launch::async, [install = install_, file, neighborhoodPackage, last = lastHoodId_, moveIn, trip = std::exchange(travelTrip_, std::nullopt),
                                                      stations = audio_ ? audio_->customStationNames() : std::vector<std::string>{},
                                                      names = std::move(names), newLot = builtNewLot_, hoodSaved = hoodCameraSaved_,
                                                      catalogs = skinCatalogs_.latest(assets_)]() mutable {
        if (hoodSaved.valid()) {
            hoodSaved.wait();
        }
        auto loaded = app::loadSimulation(install, file, std::nullopt, last, moveIn, std::move(stations), trip, neighborhoodPackage, std::move(names), newLot);
        catalogs.wait();
        loaded.catalogs = std::move(catalogs);
        return loaded;
    });
    lotUi_.setObjectThumbnails(openFolder_.parent_path().parent_path() / "Thumbnails" / "ObjectThumbnails.package");
    const app::GameOptionsPanel::LotView lotViewOptions = lotView(lotUi_.gameOptions());
    for (HouseWorker& worker : houseWorkers_) {
        if (footprint && lotViewOptions.realHouses && !worker.assets && !worker.opening.valid()) {
            worker.opening = std::async(std::launch::async, [install = install_, first = &worker == houseWorkers_.data(), light = options_.user / "NeoTS2Cache" / "Houses"] {
                if (first) {
                    ts2::scene::trimHouseLight(light, kMostHouseLight);
                }
                ts2::diag::Timer timer("house: open assets");
                return std::make_shared<ts2::scene::Assets>(install);
            });
        }
    }
    lotCasters_.reset();
    if (footprint && app::neighborhoodSun() && lotViewOptions.realHouses) {
        std::vector<app::LotCasters::Lot> lots;
        for (const ts2::scene::LotFootprint& f : hood_.stats.lotFootprints) {
            lots.push_back({f.id, openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(f.id).c_str())) + u8".package"),
                            f.place, f.x0, f.y0, f.x1, f.y1});
        }
        lotCasters_ = std::make_shared<app::LotCasters>(std::move(lots));
    }
    const bool lived = moveIn || std::ranges::find(hoodUi_.occupiedLots(), id) != hoodUi_.occupiedLots().end();
    lotBuilding_ = std::async(std::launch::async, [assets = assets_, file, install = install_, user = options_.user, footprint, hoodScene, terrainType, &renderer = renderer_,
                                                 lotViewOptions, casters = lotCasters_, createSim = createSim_.has_value(),
                                                 poolStylePonds = realisticPonds_, poolStyleSea = realisticSea_,
                                                 smoothLotSkirts = options_.smoothLotSkirts, realisticSky = realisticSky_,
                                                 hoodSeason = hood_.stats.season, neighborhood = openPackage_, id, lived, hoodSaved = hoodCameraSaved_] {
        if (hoodSaved.valid()) {
            hoodSaved.wait();
        }
        assets.get()->setRealisticSky(realisticSky);
        LotBuilt built;
        const ts2::scene::SeasonLook season = createSim ? hoodSeason : startingSeason(neighborhood, file, id, lived);
        built.season = season;
        // The skirt meets these at the lot's edges.
        std::shared_ptr<const ts2::scene::Heights> lotHeights;
        int groundLevel = 0;
        std::optional<ts2::content::WorldBounds> worldBounds;  // for the beach the skirt's sea covers
        ts2::scene::LotGroundLook groundLook;                  // blended onto the skirt with smooth lot skirts
        {
            ts2::scene::SceneBuilder builder(*assets.get());
            builder.setPoolStylePonds(poolStylePonds);
            builder.setSeason(season);
            builder.setSmoothLotSkirts(smoothLotSkirts);
            auto lot = ts2::content::loadLot(file);
            ts2::scene::useFallbackTypes(lot, *assets.get());
            // Pools are dug on the storey under the ground, which most lots come without. Saving leaves it
            // out again when nothing was built there.
            if (!createSim) {
                ts2::content::openStoreyBelow(lot);
            }
            worldBounds = lot.worldBounds;
            if (footprint && hoodScene->terrain) {
                builder.setLotSea(ts2::scene::lotSea(*hoodScene->terrain, *footprint, worldBounds ? &*worldBounds : nullptr));
            }
            if (smoothLotSkirts) {
                groundLook = ts2::scene::lotGroundLook(lot);
            }
            if (const ts2::scene::Heights heights(lot); heights.grid() != nullptr) {
                lotHeights = std::make_shared<const ts2::scene::Heights>(std::make_shared<const ts2::array3d::Array3D>(*heights.grid()));
                groundLevel = ts2::content::groundGridLevel(lot);
            }
            const auto support = app::floorSupport(lot, *assets.get());
            builder.setFloorAllowed([&support](int level, int x, int y) { return support.allowed(level, x, y); });
            ts2::scene::addLot(builder, lot, file);
            builder.setFloorAllowed({});
            built.lightState = createSim ? app::kCreateSimLighting : app::savedLightingState(*assets.get()->lightingFor(lot.lightingFile), lot);
            const auto standing = footprint ? std::optional<app::LotStanding>(app::LotStanding{footprint->id, footprint->place, casters}) : std::nullopt;
            built.light = app::lightLot(*assets.get(), builder.scene(), lot, file, built.lightState, true, standing ? &*standing : nullptr);
            built.imageKeys = builder.imageKeys();
            built.lot = std::move(builder.scene());
            built.content = std::make_shared<ts2::content::Lot>(std::move(lot));
        }
        built.routeModels = app::readRouteModels(*assets.get(), file);
        built.view.start(built.lot, built.camera);
        if (!createSim) {
            const ts2::lotrecords::ViewRecord left = savedViewRecord(file);
            built.view.view.level = built.view.ground + std::clamp(left.storey, 0, built.view.top - built.view.ground);
            built.view.setWallMode(left.wallMode);
        }
        if (auto rig = ts2::content::findCamera(install, "Live", user); rig && !rig->levels.empty()) {
            built.camera.maxDistance = rig->levels.front().distance;
            built.camera.minDistance = rig->levels.back().distance;
            constexpr float kDefaultPivotHeight = 1.2f;
            built.camera.pivotHeight = rig->param("pivotheightabovefloor", kDefaultPivotHeight);
            built.camera.rig = std::move(rig);
            built.camera.pitchBlend = built.camera.pitchBlendGoal = 0.15f;
            built.camera.zoomTo(built.camera.distance);
            built.camera.distanceGoal = built.camera.distance;
            built.camera.levelKeys = true;
            if (const auto record = savedLotCamera(file, *built.camera.rig)) {
                built.savedView = ts2::savedcamera::savedView(*record, *built.camera.rig);
                for (std::size_t slot = 1; slot < ts2::savedcamera::kSlots; ++slot) {
                    built.savedAngles[slot] = ts2::savedcamera::savedView(*record, *built.camera.rig, slot);
                }
            }
            if (built.savedView) {
                app::restoreView(built.camera, built.view, ts2::savedcamera::swappedAxes(*built.savedView));
            }
            // Saved on its ground storey, but mirrors show the walls above too.
            if (createSim) {
                built.view.view.level = built.view.top;
            }
        }
        built.freeRig = ts2::content::findCamera(install, "CameraMan", user);
        if (built.freeRig) {
            if (const auto record = savedLotCamera(file, *built.freeRig)) {
                // Slot 0 is only where the free camera was left.
                for (std::size_t slot = 1; slot < ts2::savedcamera::kSlots; ++slot) {
                    if (record->free[slot]) {
                        built.savedFreeAngles[slot] = ts2::savedcamera::freeState(*record->free[slot]);
                    }
                }
            }
        }
        if (footprint) {
            ts2::scene::Scene skirt;
            ts2::scene::SkirtArea area;
            if (hoodScene->terrain) {
                auto source = std::make_shared<SkirtSource>();
                source->assets = assets.get();
                source->hood = hoodScene;
                source->footprint = *footprint;
                source->terrainType = terrainType;
                source->roadTextures = ts2::content::lotSkirtRoadTextures(ts2::content::findProducts(install));
                source->lotHeights = lotHeights;
                source->groundLevel = groundLevel;
                source->worldBounds = worldBounds;
                source->groundLook = groundLook;
                source->poolStyleSea = poolStyleSea;
                source->smoothLotSkirts = smoothLotSkirts;
                source->defaultMargin = app::lotSkirtMargin(install);
                source->hoodParts = app::partsOf(*hoodScene);
                built.margin = app::marginWithin(*hoodScene->terrain, *footprint, lotViewOptions.skirtMargin.value_or(source->defaultMargin));
                std::tie(skirt, area) = makeSkirt(*source, built.margin);
                built.skirt = std::move(source);
            }
            built.lot = app::lotInNeighborhood(*hoodScene, std::move(built.lot), std::move(skirt), *footprint, area, &built.decorations,
                                               &built.surroundings, &built.firstImage);
            if (const auto wanted = ts2::scene::undressedFor(built.lot, season, {}); !wanted.empty()) {
                ts2::diag::Timer timer("lot: plants around it in its season");
                ts2::scene::SceneBuilder plants(*assets.get());
                plants.setDrawShadows(true);
                plants.setSeason(season);
                built.dresses = ts2::scene::makeDresses(plants, wanted);
                ts2::scene::renumber(built.dresses, built.lot.meshes.size());
                plants.scene().instances.clear();
                app::appendScene(built.lot, std::move(plants.scene()), ts2::scene::Transform{});
                ts2::scene::dressForSeason(built.lot, season, built.dresses);
            }
            if (built.lot.terrain) {
                ts2::scene::markSeaCover(*built.lot.terrain, *footprint, worldBounds ? &*worldBounds : nullptr);
            }
            ts2::scene::lightLotSkirt(built.lot, built.lightState);
            app::placeCamera(built.camera, *footprint);
            built.place = footprint->place;
            built.camera.minFar = 2000;
            if (lotViewOptions.realHouses) {
                built.streetArea = app::streetShadowArea(footprint->x0, footprint->y0, footprint->x1, footprint->y1);
                if (built.streetArea.valid()) {
                    built.streetShadow = static_cast<int>(built.lot.images.size());
                    built.lot.images.push_back(app::emptyStreetShadow(built.streetArea));
                }
            }
        }
        ts2::scene::poolwater::lightPoolWater(built.lot, ts2::content::stateTime(built.lightState) != ts2::content::StateTime::Night);
        {
            ts2::diag::Timer timer("lot: make texture levels");
            ts2::scene::makeBlockLevels(built.lot);
        }
        built.gpu = renderer.prepare(built.lot);
        ts2::scene::dropPixelsDrawnFromBlocks(built.lot);
        return built;
    });
}

void Game::takeLotScene(LotBuilt& built) {
    lot_ = std::move(built.lot);
    pixelsKeptFrom_ = lot_.images.size();
    sharedImages_.clear();
    for (std::size_t i = 0; i < built.imageKeys.size(); ++i) {
        if (!built.imageKeys[i].empty() && built.firstImage + i < lot_.images.size()) {
            sharedImages_.emplace(built.imageKeys[i], static_cast<int>(built.firstImage + i));
        }
    }
    lotRouteModels_ = std::move(built.routeModels);
    lotContent_ = std::move(built.content);
    if (lotContent_) {
        seabedPaint_.remember(*lotContent_);
        cliffPaint_.remember(*lotContent_, assets_.get()->cliffRules());
    }
    roofPattern_ = lotContent_ && !lotContent_->roofs.empty() ? lotContent_->roofs.back().pattern : 0;
}

void Game::forgetBuildWork() {
    wallManager_.reset();
    wallBuilder_.reset();
    floorBuilder_.reset();
    groundBuilder_.reset();
    poolBuilder_.reset();
    roofBuilder_.reset();
    roofPreviewShown_ = false;
    roofStart_.reset();
    toolView_.reset();
    awningsBuilt_.clear();
    awningPlan_ = {};
    awningStart_.reset();
    awningPlanned_.reset();
    awningMisfits_.reset();
    roofAnglePressed_ = false;
    selectionImages_.clear();
    smashLit_.reset();
    floorsLaid_.clear();
    paintsDone_.clear();
    paintPlan_.clear();
    paintPlanCost_ = 0;
    paintPlanKey_.clear();
    paintPlanMode_.clear();
    paintSoundSide_.clear();
    paintHover_.reset();
    paintHeld_ = false;
    paintOutline_.reset();
    floorPlan_.clear();
    floorPlanWas_.clear();
    floorPlanKey_.clear();
    floorStart_.reset();
    floorHover_.reset();
    floorSupport_.reset();
    gridSupport_.reset();
    supportColumns_.clear();
    wallPlanned_.clear();
    wallPlanWanted_.clear();
    wallsBuilt_.clear();
    platformsSmashed_.clear();
    roofsBuilt_.clear();
    levelled_.clear();
    stairsLevelled_ = false;
    stairsBuilt_.clear();
    shipDecks_.clear();
    railingPlan_.clear();
    railingPlanKey_.clear();
    railingsDone_.clear();
    wallPlanGround_ = {};
    handFloors_ = {};
    wallPlanOk_ = true;
    wallDemolished_.clear();
    wallDemolishWanted_.clear();
    wallDemolishSold_.clear();
    wallDemolishOk_ = true;
    wallRefund_ = 0;
    cutsOf_.clear();
    liveDoorways_.reset();
    postTransModels_.clear();
}

void Game::connectBuyHand() {
    buyHand_.setLotPlan(handPlan());
    buyHand_.setChimneys(chimneyPlanner());
    buyHand_.setWalls([this](std::uint32_t id, bool in) { toggleBuiltWalls(id, in); });
    buyHand_.setShaft([this](std::uint32_t object, bool stands) { return changeShaft(object, stands); });
    buyHand_.setFloors([this](std::uint32_t id, bool in) { toggleFloors(id, in); });
    buyHand_.setPlatforms([this](std::uint32_t id, bool in) { togglePlatform(id, in); });
    buyHand_.setRoofs([this](std::uint32_t id, bool in) { toggleRoofs(id, in); });
    buyHand_.setAwnings([this](std::uint32_t id, bool in) { toggleAwnings(id, in); });
    buyHand_.setTerrain([this](std::uint32_t id, bool in) { toggleLevelled(id, in); });
    buyHand_.setPaint([this](std::uint32_t id, bool in) { togglePaint(id, in); });
    buyHand_.setStairs([this](std::uint32_t id, bool in) { toggleStairs(id, in); });
    buyHand_.setRailings([this](std::uint32_t id, bool in) { toggleRailings(id, in); });
    buyHand_.setDecks([this](std::uint32_t object, bool stands) { return changeShipDecks(object, stands); },
                      [this](std::uint32_t id, bool in) { toggleShipDecks(id, in); });
    // Putting one down uses a career token, an inventory item or aspiration points. Undo gives them
    // back.
    buyHand_.setCareerUsed([this](std::uint32_t guid, std::int16_t owner, bool placed) {
        if (lotLife_) {
            lotLife_->useCareerReward(owner, guid, !placed);
        }
    });
    buyHand_.setTakenOut([this](std::uint32_t object, std::int16_t owner, bool reward, bool placed) {
        if (!lotLife_) {
            return;
        }
        if (reward) {
            lotLife_->spendRewardPoints(owner, object, !placed);
            return;
        }
        if (placed) {
            lotLife_->inventoryPlaced(object);
        } else {
            lotLife_->inventoryUnplaced(object);
        }
        if (owner == lotLife_->selected()) {
            lotUi_.inventoryItemPutDown();
        }
    });
}

void Game::takeLotLight(LotBuilt& built) {
    const auto* state = ts2::content::findState(built.light ? app::lotLighting(*built.light) : assets_.get()->lighting(), built.lightState);
    const std::array<float, 3> environment = state ? state->environment : std::array<float, 3>{1, 1, 1};
    renderer_.setImposterLight(environment);
    lotDaylight_ = std::make_unique<app::LotDaylight>(std::move(built.light), built.lightState, environment, built.place, !createSim_);
}

void Game::takeSurroundings(const LotBuilt& built) {
    surroundings_.clear();
    skirtSource_ = built.skirt;
    margin_ = surroundingsKey(built.margin, skirtSource_ && skirtSource_->poolStyleSea);
    if (skirtSource_) {
        Surroundings& first = surroundings_[margin_];
        first.count = built.surroundings;
        first.decorations = built.decorations;
        if (lot_.terrain) {
            first.imposters = lot_.terrain->imposters;
            first.seaHazesGround = lot_.terrain->seaHazesGround;
        }
    }
}

void Game::takeLotView(LotBuilt& built) {
    applyLotViewOptions();
    hoodOrbit_ = orbit_;
    const bool ceilings = lotView_.view.ceilings;
    lotView_ = built.view;
    lotView_.view.ceilings = ceilings;
    orbit_ = built.camera;
    lotCameras_ = {};
    lotCamera_ = buyCamera_ = LotCamera::Live;
    orbit_.smoothFollow = options_.smoothFollow;
    orbit_.goal = orbit_.target;
    orbit_.useRigEasing();
    cameraHeight_ = {};
    lotPlace_ = built.place;
    snow_ = {};
    aroundDressed_ = {};
    aroundDressed_.look = built.season;
    aroundDressed_.known.emplace(ts2::scene::seasonNumber(built.season), std::move(built.dresses));
    lotAngles_ = {};
    lotFreeAngles_ = {};
    liveAnglesNew_ = lotFreeAnglesNew_ = {};
    for (std::size_t slot = 1; slot < built.savedAngles.size(); ++slot) {
        if (built.savedAngles[slot]) {
            lotAngles_[static_cast<std::size_t>(LotCamera::Live)][slot] = app::loadedAngle(*built.savedAngles[slot], lotPlace_);
        }
        if (built.savedFreeAngles[slot]) {
            lotFreeAngles_[slot] = app::loadedFreeAngle(*built.savedFreeAngles[slot], lotPlace_);
        }
    }
    streetShadow_ = built.streetShadow;
    streetArea_ = built.streetArea;
    renderer_.setStreetShadow(streetShadow_, app::streetShadowRows(streetArea_));
    applyNeighborHouses();
    if (orbit_.rig) {
        orbit_.limitGoal = keepNearLot(orbit_.rig->param("constraintwidth", 0));
        // A saved target is kept near the lot.
        if (built.savedView && orbit_.limitGoal) {
            orbit_.limitGoal(*orbit_.goal);
            orbit_.target = *orbit_.goal;
        }
    }
    loadedView_.reset();
    if (built.savedView) {
        loadedView_ = LoadedView{*built.savedView, orbit_.target, orbit_.yaw};
    }
    freeCam_.reset();
    freeRig_ = std::move(built.freeRig);
    playerPaused_ = false;
    rememberedView_ = shownView();
}

void Game::openLotPanels() {
    lotUi_.setTestingCheats(cheats_.testingCheats());
    lotUi_.open();
    if (options_.bin == "audiooptions") {
        waitForAudioIndex();
        lotUi_.showOptions(true);
        lotUi_.audioOptions().show(true);
    }
    if (std::exchange(lotAfterColleges_, std::nullopt) == enteredLot_) {
        lotUi_.showOptions(true);
    }
    lotUi_.setNeighborhood(openName_, mainHoodName());
    lotUi_.setChoosersWithoutPlus(app::choosersWithoutPlus(openFolder_));
}

void Game::showLot(LotBuilt& built) {
    endCameraDrag();
    // Play changes households, so their pictures are read again later.
    hoodPictures_.reset();
    tenantPortraits_.reset();
    unsavedHoodPictures_.clear();
    takeLotScene(built);
    forgetBuildWork();
    connectBuyHand();
    takeLotLight(built);
    takeSurroundings(built);
    takeLotView(built);
    householdShown_ = false;
    hadSelectableSims_ = false;
    stepTaken_ = true;
    hood_.gpu = renderer_.swap(std::move(built.gpu));
    if (renderer_.capabilities().threadedPrepare) {
        hoodLeft_ = std::move(hood_.gpu);
        hood_.gpu = {};
    }
    lotPicker_.prepare(lot_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    lotShown_ = ts2::platform::ticksNs();
    lotRealSeconds_ = 0;
    ts2::diag::info(std::format("lot {} shown after {:.1f} s", enteredLot_, secondsSince(lotLoadStarted_)));
    if (audio_ && !createSim_) {
        audio_->lotShown();
        musicMode_ = app::LotUi::Mode::Live;
    }

    if (hoodEffectPlayer_) {
        hoodEffectPlayer_->suspendSounds();
    }
    hoodUi_.hideAll(false);
    screen_.setVisible(hoodUi_.root(), false);
    hoodUi_.showOptions(false);
    dropHoodFade();
    hoodUi_.showBin(app::NeighborhoodUi::Bin::None);
    hoodUi_.showTag(0, 0, 0);
    if (createSim_) {
        inNeighborhood_ = false;
        inLot_ = true;
        return;
    }
    openLotPanels();
    inNeighborhood_ = false;
    inLot_ = true;
}

void Game::leaveLot() {
    ts2::diag::step("back to the neighborhood");
    closeStoryEditor();
    closeCreateSim();
    restoreUnsavedNewLot();
    saveDecorations();
    if (audio_) {
        audio_->stopAll();
        audio_->endPreviews();
        // The neighborhood's music plays from the loading screen on, and starts anew once it shows.
        if (options_.shot.empty()) {
            audio_->enterMusic(ts2::audio::Music::Neighborhood);
        }
    }
    endCameraDrag();
    moneyText_.hide(screen_);
    for (app::MoneyText& text : movedMoney_) {
        text.hide(screen_);
    }
    inLot_ = false;
    // Running builds finish on the freeing thread, so leaving doesn't wait.
    std::future<SurroundingsBuilt> surroundingsBuilding = std::move(surroundingsBuilding_);
    surroundingsBuilding_ = {};
    std::future<DressesBuilt> dressesBuilding = std::move(aroundDressed_.building);
    aroundDressed_ = {};
    neighborsToBuild_.clear();
    std::vector<std::shared_ptr<ts2::scene::Assets>> houseAssets;
    std::vector<std::future<std::shared_ptr<ts2::scene::Assets>>> houseAssetsOpening;
    std::vector<std::future<NeighborBuilt>> housesBuilding;
    for (HouseWorker& worker : houseWorkers_) {
        if (worker.building.valid()) {
            housesBuilding.push_back(std::move(worker.building));
        }
        houseAssets.push_back(std::move(worker.assets));
        houseAssetsOpening.push_back(std::move(worker.opening));
        worker = {};
    }
    neighborHouses_.clear();
    housesShown_.clear();
    streetShadow_ = -1;
    renderer_.setStreetShadow(-1, {});
    sharedImages_.clear();
    neighborGrounds_.clear();
    renderer_.setNeighborGrounds(neighborGrounds_);
    renderer_.setImpostersLeftOut({});
    surroundings_.clear();
    skirtSource_.reset();
    unfadeImposters();
    // Freed in the background, as it takes a fifth of a second.
    lotLeft_ = renderer_.swap(std::move(hood_.gpu));
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    stopLotEffects();
    lotFreeing_ = std::async(std::launch::async, [scene = std::move(lot_), life = std::move(lotLife_), daylight = std::move(lotDaylight_), houseAssets = std::move(houseAssets),
                                                 houseAssetsOpening = std::move(houseAssetsOpening), tv = std::move(tvStations_),
                                                 surroundingsBuilding = std::move(surroundingsBuilding), dressesBuilding = std::move(dressesBuilding), housesBuilding = std::move(housesBuilding)]() mutable {
        if (surroundingsBuilding.valid()) {
            surroundingsBuilding.wait();
        }
        if (dressesBuilding.valid()) {
            dressesBuilding.wait();
        }
        for (auto& house : housesBuilding) {
            house.wait();
        }
        housesBuilding.clear();
        daylight.reset();
        scene = {};
        // The lot's materials still point at the TV stations.
        life.reset();
        tv.reset();
        houseAssets.clear();
        houseAssetsOpening.clear();
    });
    lot_ = {};
    // The next lot reuses object ids.
    lotPose_ = {};
    lotRouteModels_.reset();
    endCutsceneView();
    dropCrossFade();
    if (freeCam_) {
        freeCam_.reset();
        freeMouse_.reset();
        lotUi_.hideForFreeCamera(false);
        pf::showCursor();
    }
    closePicture();
    pictureWindow_.close();
    lotUi_.hideForScripts(false);
    lotUi_.close();
    shopFrom_.reset();
    pieMenu_.close();
    babyNames_.close(screen_);
    pausedBeforeBabyNames_.reset();
    pausedBeforePhoneBook_.reset();
    phoneBook_.close(screen_);
    pausedBeforeTypePicker_.reset();
    typePicker_.close(screen_);
    pausedBeforeSimPicker_.reset();
    simPicker_.close(screen_);
    pausedBeforeTripPlan_.reset();
    tripPlanner_.close(screen_);
    pausedBeforeVacationBenefits_.reset();
    vacationBenefitsAsk_.close(screen_);
    vacationBenefits_.close(screen_);
    vacationMementos_.close(screen_);
    pausedBeforeLifetimeBenefits_.reset();
    secondaryAspiration_.close(screen_);
    lifetimeBenefits_.close(screen_);
    pausedBeforeAspiration_.reset();
    aspiration_.close(screen_);
    pausedBeforePrice_.reset();
    price_.close(screen_);
    pausedBeforeMajor_.reset();
    major_.close(screen_);
    pausedBeforePurchase_.reset();
    purchase_.close(screen_);
    pausedBeforeLeftovers_.reset();
    leftovers_.close(screen_);
    pausedBeforeNaming_.reset();
    pausedBeforeAdoption_.reset();
    pausedBeforeGroups_.reset();
    closeGroups();
    pausedBeforeRoommates_.reset();
    closeRoommates();
    pausedBeforeCustomClothing_.reset();
    closeCustomClothing();
    petLook_.pausedBefore.reset();
    closePetLook();
    closeRecolour();
    recolour_.next = 0;
    recolour_.slots.clear();
    pausedBeforeBreed_.reset();
    closeBreed();
    pausedBeforeCagePet_.reset();
    closeCagePet();
    pausedBeforePhotoOrder_.reset();
    closePhotoOrder();
    pausedBeforePhotoAlbum_.reset();
    closePhotoAlbum();
    customPicturePauses_ = false;
    closeCustomPicture();
    pausedBeforeNovel_.reset();
    closeNovel();
    closeSnapshot();
    pausedBeforeBugBox_.reset();
    closeBugBox();
    pausedBeforeProgress_.reset();
    closeProgressWindow();
    pausedBeforeSong_.reset();
    closeSong();
    pausedBeforeSpellbook_.reset();
    closeSpellbook();
    pausedBeforeBusinessInfo_.reset();
    closeBusinessInfo();
    closeNaming();
    closeAdoption();
    pausedBeforeGift_.reset();
    closeGift();
    pausedBeforeHiring_.reset();
    closeHiring();
    pausedBeforeRack_.reset();
    rack_.close(screen_);
    pausedBeforeStock_.reset();
    stock_.close(screen_);
    pausedBeforeChangeAppearance_.reset();
    changeAppearance_.close(screen_);
    surgery_.shown.reset();
    surgery_.shownFace.reset();
    surgery_.drag.reset();
    surgery_.pausedBefore.reset();
    surgery_.sim.reset();
    surgery_.window.close(screen_);
    pausedBeforePlanOutfit_.reset();
    planOutfitSim_.reset();
    planOutfitShown_.reset();
    businessOutfit_.shown.reset();
    buyClothes_.shown.reset();
    appearanceShown_.reset();
    pieHead_.reset();
    planOutfit_.close(screen_);
    businessOutfit_.window.close(screen_);
    businessOutfit_.sim.reset();
    businessOutfit_.pausedBefore.reset();
    shopWindow().close(screen_);
    buyClothes_.sim.reset();
    buyClothes_.pausedBefore.reset();
    pausedBeforeMessage_.reset();
    messageBox_.close(screen_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    renderer_.setHighlight(0, 0);
    changeAppearanceSim_.reset();
    renderer_.setTileHighlight({});
    renderer_.setImposterLight(hood_.times.now().imposters);
    portraitRedraw_.reset();
    portraitFromData_ = false;
    // Back to the light the neighborhood opened with, not the Day/Night Toggle's.
    renderer_.setObjectLighting(hood_.times.now().objects);
    if (!hood_.times.now().sky.empty()) {
        renderer_.setNeighborhoodSky(hood_.times.now().sky);
    }
    renderer_.setImpostersShown(true);
    orbit_ = hoodOrbit_;
    orbit_.dragSpeed = {0, 0};
    orbit_.letGoOfKeys();
    screen_.setVisible(hoodUi_.root(), true);
    inNeighborhood_ = true;
    if (audio_ && options_.shot.empty()) {
        audio_->enterMusic(ts2::audio::Music::Neighborhood);
    }
    if (hoodHighImposters() != highImposters_ || imposterToRedraw_) {
        startImposterBaker(hoodHighImposters());
    }
    if (hoodWaterStale()) {
        refreshNeighborhood();
    }
}

void Game::startLotLife() {
    auto loaded = finished(lotSimBuilding_, "lot's simulation");
    if (loaded && !loaded->sim && options_.shot.empty()) {
        app::crash::offerReport("This lot's Sims couldn't be loaded", "You can look around, but nothing on the lot will move.\n\nThe problem: " + loaded->problem,
                                "This lot's Sims couldn't be loaded: " + loaded->problem, ts2::diag::file().parent_path());
    }
    if (loaded && loaded->sim) {
        stepTaken_ = true;
        ts2::diag::info(std::format("lot {}: its Sims are ready after {:.1f} s", enteredLot_, secondsSince(lotLoadStarted_)));
        lotLife_ = std::make_unique<app::LotLife>(std::move(*loaded), *assets_.get(), lotRouteModels_);
        lotLife_->loadSimsInBackground(install_, openFolder_.parent_path().parent_path() / "PetBreeds");
        lotLife_->setNeighborhoodFolder(openFolder_);
        lotLife_->setDownloads(openFolder_.parent_path().parent_path() / "Downloads");
        ts2::sim::setLimitsForLot(cheats_, lotLife_->simulation().world().lotType());
        lotUi_.setFreeWill(lotLife_->simulation().globals()[ts2::sim::global::kFreeWill] != 0);
        auto& world = lotLife_->simulation().world();
        world.setAsksNames(true);
        world.setAsksPhoneBook(true);
        world.setAsksTypePicker(true);
        world.setAsksSimPicker(true);
        world.setAsksTripPlan(true);
        world.setAsksVacationBenefits(true);
        world.setAsksAspiration(true);
        world.setAsksPrice(true);
        world.setAsksMajor(true);
        world.setAsksPurchase(true);
        world.setAsksGift(true);
        world.setAsksHire(true);
        world.setAsksLeftovers(true);
        world.setAsksRack(true);
        world.setAsksNaming(true);
        world.setAsksAdoption(true);
        world.setAsksGroups(true);
        world.setAsksRoommate(true);
        world.setAsksCustomClothing(true);
        world.setAsksPetLook(true);
        world.setAsksBreed(true);
        world.setAsksCagePet(true);
        world.setAsksPhotoOrder(true);
        world.setAsksPhotoAlbum(true);
        world.setAsksNovel(true);
        world.setAsksCustomPicture(true);
        world.setAsksSnapshot(true);
        world.setAsksBugBox(true);
        world.setProgressWindows(
            [this](const ts2::sim::World::ProgressWindow& change) { return changeProgressWindow(change); });
        world.setAsksSong(true);
        world.setAsksSpellbook(true);
        world.setAsksBusinessInfo(true);
        world.setAsksStock(true);
        world.setAsksDestination(true);
        world.setAsksChangeAppearance(true);
        world.setAsksPlanOutfit(true);
        world.setAsksSuggestOutfit(true);
        world.setAsksBusinessOutfit(true);
        world.setAsksBuyClothes(true);
        world.setAsksMessages(true);
        lotLife_->simulation().setTextTables([this](std::uint32_t group, std::uint16_t instance) { return data_.texts(group, instance); });
        lotLife_->simulation().setPostTransTest([this](const std::string& model) { return modelHasPostTrans(model); });
        lotLife_->simulation().setFenceKinds([this](std::uint32_t style) -> std::optional<ts2::sim::LotSimulation::FenceKind> {
            const auto* fence = assets_.get()->fence(style);
            if (fence == nullptr) {
                return std::nullopt;
            }
            return ts2::sim::LotSimulation::FenceKind{fenceHeight(style, *fence), fence->greenhouse};
        });
        lotLife_->simulation().setHiddenPosts([this](std::int32_t level, std::int32_t x, std::int32_t y) {
            return lot_.lotWalls && lotContent_ &&
                   lot_.lotWalls->hiddenPosts.contains({ts2::content::gridIndex(*lotContent_, level), static_cast<float>(x), static_cast<float>(y)});
        });
        lotLife_->simulation().setFloorLight([this](const ts2::sim::SimObject& sim) -> std::optional<float> {
            if (!lot_.lightMaps) {
                return std::nullopt;
            }
            // A position's x and y run along the scene's y and x.
            const auto tiles = [](std::int32_t position) { return static_cast<float>(position) / 65536.0f; };
            return ts2::scene::objectlights::floorBrightness(lot_, sim.level - 1, tiles(sim.y), tiles(sim.x)).value_or(0.0f);
        });
        giveCutscenes();
        lotLife_->simulation().world().setWantTexts([this](const ts2::swaf::Want& want) { return lotUi_.wantText(*lotLife_, want); });
        giveGiftRewards();
        lotLife_->simulation().world().setDeclinesGameTips(options_.noGameTips);
        lotLife_->simulation().world().setGameWideInventory(gameWide_->inventory());
        ensureAudio();
        lotLife_->simulation().world().setSoundEvents([this](const ts2::sim::SoundEvent& event) { onSoundEvent(event); });
        lotLife_->simulation().world().setCustomStationNames([this] {
            return audio_ ? audio_->customStationNames() : std::vector<std::string>{};
        });
        lotLife_->simulation().world().setSoundStopAll([this](std::int16_t object) {
            if (audio_) {
                audio_->stopObject(object);
            }
        });
        lotLife_->simulation().world().setAnimationSound([this](std::int16_t object, const std::string& name) { onAnimationSound(object, name); });
        startTvStations();
        lotLife_->traceIn(lot_, lotPose_, lotVisible_);
        startLotEffects();
        if (createSim_) {
            startCreateSim();
            return;
        }
        playerPaused_ = rememberedView_.paused = !options_.unpaused && !lotLife_->simulation().movedIn();
        // A lot just moved into or placed is saved before its first tick, so leaving can't undo it.
        if (lotLife_->simulation().savesAfterLoad()) {
            if (const std::string why = saveLot(); !why.empty()) {
                ts2::diag::error("the lot could not be saved as it opened: " + why);
            }
        }
        // A lot opens paused after 10 loading ticks, which start the Sims' main loops. Their ray tests
        // need the scene added first. Live mode's tool turns on before them.
        lotLife_->simulation().setLiveTool(lotUi_.mode() == app::LotUi::Mode::Live);
        constexpr int kLoadTicks = 10;
        for (int i = 0; i < kLoadTicks; ++i) {
            lotLife_->simulation().tick();
        }
        // A lot just moved into keeps running, so its scripts can make the family. It opens on the
        // family's scene, which starts as the scripts ask for the lot to be shown. The limit is for
        // lots whose scripts never do.
        const bool movedIn = lotLife_->simulation().movedIn();
        constexpr int kMostMoveInTicks = 300;
        for (int i = kLoadTicks; movedIn && i < kMostMoveInTicks && !lotLife_->simulation().askedToShow(); ++i) {
            lotLife_->simulation().tick();
        }
        lotLife_->setPaused(!options_.unpaused && !movedIn);
        pausedBeforeRewards_ = lotLife_->paused();
        if (options_.speed) {
            lotLife_->setSpeed(*options_.speed);
        }
        // With no Sim selected, the lot starts in Buy mode.
        if (lotLife_->selected() == 0 && lotUi_.liveMode() && !movedIn) {
            lotAction(lotUi_.modeKey(app::LotUi::Mode::Buy));
        }
        lotUi_.setFamily(lotLife_->hasFamily());
        lotRan_ = false;
        buyHand_.lotSaved();
        ts2::diag::step(std::format("the lot's simulation is ready after {:.1f} s", secondsSince(lotLoadStarted_)));
    }
}

} // namespace app
