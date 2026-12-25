#include "game.hpp"

#include "game_shared.hpp"

#include "content/lighting_state.hpp"
#include "content/lot.hpp"
#include "diag/timing.hpp"
#include "formats/weather.hpp"
#include "lot_snow_places.hpp"
#include "lot_view.hpp"
#include "lot_wall_rebuild.hpp"
#include "scene/builder.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/lot_snow.hpp"
#include "scene/roof_snow.hpp"
#include "scene/season_dress.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>

namespace app {

namespace {

// What the weather says lies on the ground.
constexpr std::int32_t kSnowLies = 1, kHailLies = 3;
constexpr const char* kLotSnow = "lot snow";  // the name of the instances that draw it

} // namespace

const ts2::scene::SnowImages& Game::snowImages() {
    if (!snow_.images) {
        auto& images = snow_.images.emplace();
        const auto add = [&](std::optional<ts2::scene::Image> image) {
            if (!image) {
                return -1;
            }
            lot_.images.push_back(std::move(*image));
            return static_cast<int>(lot_.images.size()) - 1;
        };
        images.first = add(assets_.get()->textureAsStored("snow-light-pass1"));
        images.second = add(assets_.get()->textureAsStored("snow-light-pass2"));
        images.hail = add(assets_.get()->textureAsStored("hail-ground-surface"));
        images.bump = add(assets_.get()->normalMap("snow-ground-bump"));
        images.roof = add(assets_.get()->textureAsStored("snow-light-roof-pass1"));
        images.noise = add(assets_.get()->textureAsStored("snow-object-noise"));
        renderer_.addMaterials(lot_);
    }
    return *snow_.images;
}

ts2::scene::SeasonLook Game::lotSeason() const {
    return lotLife_ ? ts2::scene::seasonLook(lotLife_->simulation().world().weather()) : hood_.stats.season;
}

// The plants follow the season and the snow in every mode, unlike the lot's own.
void Game::dressAroundLot() {
    bool tried = false;
    if (aroundDressed_.building.valid() && !loading(aroundDressed_.building)) {
        tried = true;
        if (auto built = finished(aroundDressed_.building, "plants around the lot")) {
            renderer_.addMaterials(lot_);
            renderer_.addMeshes(lot_);
            const std::size_t firstImage = lot_.images.size();
            ts2::scene::renumber(built->dresses, lot_.meshes.size());
            app::appendScene(lot_, std::move(built->scene), ts2::scene::Transform{});
            renderer_.addPrepared(lot_, std::move(built->gpu));
            for (std::size_t i = firstImage; i < lot_.images.size(); ++i) {
                lot_.images[i].rgba = {};
                lot_.images[i].smallerLevels = {};
                lot_.images[i].blockLevels = {};
            }
            tried = built->look == lotSeason();
            aroundDressed_.known[ts2::scene::seasonNumber(built->look)].merge(built->dresses);
        }
    }
    const ts2::scene::SeasonLook look = lotSeason();
    const std::size_t parts = surroundings_.size() + neighborHouses_.size();
    if ((look == aroundDressed_.look && parts == aroundDressed_.parts) || aroundDressed_.building.valid()) {
        return;
    }
    const auto& known = aroundDressed_.known[ts2::scene::seasonNumber(look)];
    if (auto wanted = ts2::scene::undressedFor(lot_, look, known); !wanted.empty() && !tried) {
        const ts2::render::IRenderer* uploader = renderer_.capabilities().threadedPrepare ? &renderer_ : nullptr;
        aroundDressed_.building = std::async(std::launch::async, [assets = assets_, look, wanted = std::move(wanted), uploader] {
            ts2::diag::Timer timer("lot: plants around it in another season");
            DressesBuilt built;
            built.look = look;
            ts2::scene::SceneBuilder builder(*assets.get());
            builder.setDrawShadows(true);
            builder.setSeason(look);
            built.dresses = ts2::scene::makeDresses(builder, wanted);
            built.scene = std::move(builder.scene());
            built.scene.instances.clear();
            for (auto& m : built.scene.materials) {
                m.partlyUnderwater = false;
            }
            if (uploader != nullptr) {
                ts2::scene::makeBlockLevels(built.scene);
                built.gpu = uploader->prepareAddition(built.scene, std::vector<int>(built.scene.images.size(), -1), false);
            }
            return built;
        });
        return;
    }
    for (const std::size_t i : ts2::scene::dressForSeason(lot_, look, known)) {
        renderer_.setInstance(lot_, i);
        lotPicker_.update(lot_, i);
    }
    aroundDressed_.look = look;
    aroundDressed_.parts = parts;
    snow_.skirtParts = 0;  // snow lies only on plants without a look of their own for it
}

// The land around the lot shows what lies on it at all times. The lot's own goes while Buy or Build
// mode is open, and with the Snow on Ground option off, as in the original. The option leaves the roofs'
// snow, and Buy and Build mode only take it away where it is deep. Objects and fences show snow of any
// depth, whatever the option, but not in Buy and Build mode.
void Game::updateLotSnow() {
    using ts2::weather::Weather;
    dressAroundLot();
    const auto& weather = lotLife_->simulation().world().weather().values;
    updatePondIce(weather[Weather::kPondFrozenState] == 1);
    const std::int32_t type = weather[Weather::kAccumulationType];
    ts2::scene::SnowState around;
    if (type == kSnowLies || type == kHailLies) {
        around.level = std::clamp<std::int32_t>(weather[Weather::kAccumulationLevel], 0, 2);
        around.hail = type == kHailLies;
        around.night = lotDaylight_ && ts2::content::stateTime(lotDaylight_->state()) == ts2::content::StateTime::Night;
    }
    if (around.level == 0) {
        around = {};
    }
    auto onLot = around;
    const bool snowOnGround = lotUi_.graphicsOptions().propOn("SnowOnGround", "showSnowOnGround");
    if (lotUi_.buyOrBuild() || !snowOnGround) {
        onLot = {};
    }
    if (snow_.around != around || snow_.skirtParts != surroundings_.size() + neighborHouses_.size()) {
        snow_.around = around;
        snow_.skirtParts = surroundings_.size() + neighborHouses_.size();
        for (const std::size_t i : ts2::scene::snowAroundLot(lot_, around, around.level > 0 ? snowImages() : ts2::scene::SnowImages{})) {
            renderer_.setInstance(lot_, i);
        }
        const auto onNeighbors = ts2::scene::snowOnNeighbors(lot_, around, around.level > 0 ? snowImages() : ts2::scene::SnowImages{});
        for (const std::size_t i : onNeighbors) {
            renderer_.setInstance(lot_, i);
        }
        if (!onNeighbors.empty()) {
            renderer_.show(lotShown());
        }
        for (const auto& [margin, part] : surroundings_) {
            for (const std::size_t i :
                 ts2::scene::snowOnProps(lot_, part.first, part.decorations, around, around.level > 0 ? snowImages() : ts2::scene::SnowImages{})) {
                renderer_.setInstance(lot_, i);
            }
        }
    }
    if (snow_.onLot != onLot) {
        snow_.onLot = onLot;
        layLotSnow(onLot);
    }
    auto onRoofs = around.hail ? ts2::scene::SnowState{} : around;
    if (onRoofs.level > 1 && lotUi_.buyOrBuild()) {
        onRoofs = {};
    }
    if (snow_.onRoofs != onRoofs) {
        layRoofSnow(onRoofs);
        snow_.onRoofs = onRoofs;
    }
    const bool onObjects = around.level > 0 && !around.hail && !lotUi_.buyOrBuild();
    // Walls keep the height they are cut down to in deep snow while Buy or Build mode hides it, as in the original.
    const float cutHeight = around.level > 1 && snowOnGround ? ts2::scene::kCutWallHeightInSnow : ts2::scene::kCutWallHeight;
    if (lot_.lotWalls && lot_.lightMaps && lotContent_ && lot_.lotWalls->groundCutHeight != cutHeight) {
        auto walls = std::make_shared<ts2::scene::LotWalls>(*lot_.lotWalls);
        walls->groundCutHeight = cutHeight;
        lot_.lotWalls = std::move(walls);
        redrawLotWalls();
        // The fences drawn again have lost their snow.
        if (onObjects) {
            snow_.objectsSnowy = false;
        }
    }
    updateObjectSnow(onObjects);
}

// The climate controller's scripts freeze and thaw ponds by the temperature. Their ice shows in every
// mode and whatever the Snow on Ground option says.
void Game::updatePondIce(bool frozen) {
    const std::size_t parts = surroundings_.size() + neighborHouses_.size();
    if (snow_.pondsFrozen == frozen && snow_.pondParts == parts) {
        return;
    }
    snow_.pondsFrozen = frozen;
    snow_.pondParts = parts;
    for (const std::size_t i : ts2::scene::freezePonds(lot_, frozen)) {
        renderer_.setInstance(lot_, i);
    }
}

// Objects are looked at again when they move. Where snow reaches is worked out once, as it only changes
// with what is built, and that happens in Buy and Build mode.
void Game::updateObjectSnow(bool lies) {
    if (!lies && !snow_.objectsSnowy) {
        return;
    }
    const auto& world = lotLife_->simulation().world();
    if (lies != snow_.objectsSnowy) {
        snow_.objectsSnowy = lies;
        snow_.reach.reset();
        snow_.objects.clear();
        if (lies && lotContent_) {
            snow_.reach.emplace(*lotContent_, world);
        }
        layFenceSnow();
    }
    const auto& images = snowImages();
    snow_.objects.resize(lot_.placedObjects.size());
    for (std::size_t i = 0; i < lot_.placedObjects.size(); ++i) {
        const auto& placed = lot_.placedObjects[i];
        if (placed.instance >= lot_.instances.size() || placed.object > static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max())) {
            continue;
        }
        const ts2::sim::SimObject* object = snow_.reach ? world.find(static_cast<std::int16_t>(placed.object)) : nullptr;
        auto& last = snow_.objects[i];
        LotSnowShown::ObjectPlace now;
        if (object != nullptr) {
            constexpr std::size_t kContainer = 2;
            now = {object->x, object->y, object->level, object->id, object->data[kContainer], last.lies};
            if (now != last) {
                now.lies = snow_.reach->liesOn(world, *object);
            }
        }
        last = now;
        auto& instance = lot_.instances[placed.instance];
        if (const auto cover = ts2::scene::objectSnow(images, now.lies); instance.snow != cover) {
            instance.snow = cover;
            renderer_.setInstance(lot_, placed.instance);
        }
    }
}

void Game::layFenceSnow() {
    if (!lot_.lotWalls) {
        return;
    }
    const auto toLot = lotPlace_.rigidInverse();
    for (const std::size_t i : lot_.lotWalls->instances) {
        if (i >= lot_.instances.size()) {
            continue;
        }
        auto& instance = lot_.instances[i];
        const auto place = fencePlace(instance);
        if (!place) {
            continue;
        }
        float at[3] = {(*place)[0], (*place)[1], 0};
        toLot.apply(at, true);
        const auto cover = ts2::scene::objectSnow(snowImages(), snow_.reach && snow_.reach->open(instance.level - lot_.groundLevel, at[0], at[1]));
        if (instance.snow != cover) {
            instance.snow = cover;
            renderer_.setInstance(lot_, i);
        }
    }
}

void Game::layRoofSnow(const ts2::scene::SnowState& state) {
    using ts2::scene::SnowCover;
    for (const std::size_t i : ts2::scene::snowOnRoofs(lot_, state, state.level > 0 ? snowImages() : ts2::scene::SnowImages{})) {
        renderer_.setInstance(lot_, i);
    }
    std::vector<SnowPiece> pieces;
    if (state.level > 1 && lotContent_ && snowImages().bump >= 0) {
        ts2::diag::Timer timer("snow: lay on the roofs");
        if (snow_.roofMaterial < 0) {
            ts2::scene::Material deep;
            deep.name = "roof deep snow";
            deep.unlit = true;  // its shade has a light of its own
            deep.doubleSided = true;
            snow_.roofMaterial = static_cast<int>(lot_.materials.size());
            lot_.materials.push_back(std::move(deep));
            renderer_.addMaterials(lot_);
        }
        const ts2::scene::RoofHeights roofs(*lotContent_, assets_.get()->pagodaTuning());
        for (auto& snow : ts2::scene::deepRoofSnow(roofs, lotContent_->roomGraph ? lotContent_->roomGraph->firstLevel : 0)) {
            ts2::scene::Instance on;
            on.transform = lotPlace_;
            on.level = ts2::content::gridIndex(*lotContent_, snow.level) - 1;  // a roof shows with the storey under its eaves
            on.snow = {SnowCover::Kind::DeepRoof, state.night, {snowImages().bump, snowImages().bump}};
            snow.surface.material = snow_.roofMaterial;
            pieces.push_back({std::move(snow.surface), std::move(on)});
        }
    }
    showSnow(std::move(pieces), snow_.roofInstances, kRoofSnow, ts2::scene::Part::Roof);
}

void Game::layLotSnow(const ts2::scene::SnowState& state) {
    using ts2::scene::SnowCover;
    std::vector<SnowPiece> pieces;
    snow_.byCursor.reset();
    if (state.level > 0 && lotContent_) {
        ts2::diag::Timer timer("snow: lay on the lot");
        const auto& images = snowImages();
        const auto& world = lotLife_->simulation().world();
        const auto places = lotSnowPlaces(lotContent_, world, realisticPonds_);
        if (snow_.thinMaterial < 0) {
            ts2::scene::Material thin;
            thin.name = "lot snow";
            thin.alpha = ts2::scene::AlphaMode::Blend;
            thin.layer = ts2::scene::kThinSnowLayer;
            ts2::scene::Material deep;
            deep.name = "lot deep snow";
            ts2::scene::Material byCursor;
            byCursor.name = "lot deep snow by the cursor";
            byCursor.alpha = ts2::scene::AlphaMode::Blend;
            snow_.thinMaterial = static_cast<int>(lot_.materials.size());
            snow_.deepMaterial = snow_.thinMaterial + 1;
            snow_.byCursorMaterial = snow_.thinMaterial + 2;
            lot_.materials.push_back(std::move(thin));
            lot_.materials.push_back(std::move(deep));
            lot_.materials.push_back(std::move(byCursor));
            renderer_.addMaterials(lot_);
        }
        const std::array<int, 2> thinImages = state.hail ? std::array{images.hail, images.hail} : std::array{images.second, images.first};
        if (thinImages[0] >= 0 && thinImages[1] >= 0) {
            for (auto& piece : ts2::scene::thinSnow(lot_, places)) {
                ts2::scene::Instance on = lot_.instances[piece.on];
                on.incidenceMap = -1;
                on.snow = {SnowCover::Kind::Alone, state.night, thinImages,
                           state.hail ? std::array{4.0f, 3.0f} : std::array{23.0f, 17.0f}, piece.road, true};
                piece.surface.material = snow_.thinMaterial;
                pieces.push_back({std::move(piece.surface), std::move(on)});
            }
        }
        if (state.level > 1 && images.bump >= 0) {
            auto surface = ts2::scene::deepSnow(places);
            const auto terrain = std::ranges::find_if(lot_.instances, [](const auto& i) { return i.name == "terrain" && !i.neighborHouse; });
            if (!surface.indices.empty() && terrain != lot_.instances.end()) {
                ts2::scene::Instance on = *terrain;
                on.transform = lotPlace_;
                on.snow = {SnowCover::Kind::Deep, state.night, {images.bump, images.bump}};
                on.snow.landLight = true;
                on.snow.byCursor = SnowCover::ByCursor::Solid;
                surface.material = snow_.deepMaterial;
                pieces.push_back({surface, on});
                surface.material = snow_.byCursorMaterial;
                on.snow.byCursor = SnowCover::ByCursor::SeeThrough;
                snow_.byCursor = pieces.size();
                pieces.push_back({std::move(surface), std::move(on)});
            }
        }
    }
    showSnow(std::move(pieces), snow_.instances, kLotSnow, ts2::scene::Part::Floor);
    clearSnowByCursor(std::nullopt);
}

// Deep snow gives way round the cursor, so the ground under it can be seen.
void Game::clearSnowByCursor(std::optional<std::array<float, 3>> ground) {
    if (!snow_.byCursor) {
        ground.reset();
    }
    renderer_.setSnowCursor(ground);
    if (!snow_.byCursor) {
        return;
    }
    const std::size_t at = snow_.instances[*snow_.byCursor];
    if (lot_.instances[at].hidden == ground.has_value()) {
        lot_.instances[at].hidden = !ground;
        renderer_.setInstance(lot_, at);
        renderer_.show(lotShown());
    }
}

// Where the mouse's ray meets the ground or floor outdoors, looking through the snow on it. None when
// something else is in front.
std::optional<std::array<float, 3>> Game::openGround(const std::vector<std::uint8_t>& shown, const std::array<float, 3>& ray) const {
    const auto& eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pickAmong(lot_, shown, eye, ray, [](const ts2::scene::Instance& i) { return i.name != kLotSnow; });
    if (!hit || hit->object != 0 || !lot_.roomAt) {
        return std::nullopt;
    }
    const auto& under = lot_.instances[hit->instance];
    if (under.name != "terrain" && under.part != ts2::scene::Part::Floor) {
        return std::nullopt;
    }
    const std::array<float, 3> ground{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
    float at[3] = {ground[0], ground[1], ground[2]};
    lotPlace_.rigidInverse().apply(at, true);
    return lot_.roomAt(under.level - lot_.groundLevel, at[0], at[1]) == 0 ? std::optional(ground) : std::nullopt;
}

// The pieces laid before are used again, and those left over draw nothing.
void Game::showSnow(std::vector<SnowPiece> pieces, std::vector<std::size_t>& instances, const char* name, ts2::scene::Part part) {
    if (pieces.empty() && instances.empty()) {
        return;
    }
    std::vector<std::size_t> replaced, changed;
    for (std::size_t n = 0; n < std::max(pieces.size(), instances.size()); ++n) {
        if (n >= pieces.size()) {
            lot_.instances[instances[n]].hidden = true;
            changed.push_back(instances[n]);
            continue;
        }
        ts2::scene::Mesh mesh;
        mesh.name = name;
        mesh.primitives.push_back(std::move(pieces[n].surface));
        auto& instance = pieces[n].instance;
        instance.name = name;
        instance.part = part;
        instance.hidden = false;
        if (n < instances.size()) {
            const std::size_t at = instances[n];
            instance.mesh = lot_.instances[at].mesh;
            lot_.meshes[static_cast<std::size_t>(instance.mesh)] = std::move(mesh);
            replaced.push_back(static_cast<std::size_t>(instance.mesh));
            lot_.instances[at] = std::move(instance);
            changed.push_back(at);
        } else {
            instance.mesh = static_cast<int>(lot_.meshes.size());
            lot_.meshes.push_back(std::move(mesh));
            instances.push_back(lot_.instances.size());
            changed.push_back(lot_.instances.size());
            lot_.instances.push_back(std::move(instance));
        }
    }
    renderer_.addMeshes(lot_);
    if (!replaced.empty()) {
        renderer_.replaceMeshes(lot_, replaced);
    }
    for (const std::size_t i : changed) {
        renderer_.setInstance(lot_, i);
    }
    renderer_.show(lotShown());
}

} // namespace app
