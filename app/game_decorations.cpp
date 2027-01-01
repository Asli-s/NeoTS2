#include "game.hpp"

#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_records.hpp"
#include "formats/qfs.hpp"
#include "content/object_thumbnails.hpp"
#include "scene/builder.hpp"
#include "scene/cas_picture.hpp"
#include "scene/tree_detail.hpp"
#include "sim/decoration_place.hpp"
#include "sim/hood_save.hpp"
#include "sim/lot_place.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <format>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace app {

namespace pf = ts2::platform;

namespace {

// The neighborhood's placing messages, Neighborhood text 0x89, line by DecorationProblem.
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kPlacingMessages = 0x0089;  // leakcheck: ok
// A drag shorter than this (world x and y distance added) leaves the turn as it is.
constexpr float kTurnDrag = 16.0f;
constexpr std::array<float, 4> kRefusedColor{1, 0, 0, 1};
// The Eyedropper's tint on the plant or decoration it would take.
constexpr std::array<float, 4> kEyedropperColor{0, 0xC0 / 255.0f, 0x40 / 255.0f, 1};

std::vector<std::uint8_t> readWhole(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

void Game::startDecorating(std::uint32_t guid) {
    stopDecorating();
    auto& tool = decorating_;
    if (!moveLot_.data.valid()) {
        showMoveLot(false, 0);
    }
    if (!tool.hood) {
        std::string why;
        if (!readHoodOnce(moveLot_, openPackage_, tool.package, tool.hood, why)) {
            ts2::diag::error("decorations can't be placed: " + why);
            return;
        }
    }
    if (guid == 0) {
        return;
    }
    const auto data = moveLot_.data.get();
    if (!data) {
        return;
    }
    const auto type = data->catalog.find(guid);
    if (type == data->catalog.end() || type->second.model.empty()) {
        ts2::diag::warning(std::format("decoration {} has no catalog entry with a model", guid));
        return;
    }
    tool.guid = guid;
    tool.type = type->second;
    holdDecoration();
}

const DecorationTool::Model* Game::decorationModel(std::uint32_t guid, const std::string& name) {
    auto& tool = decorating_;
    if (const auto found = tool.models.find(guid); found != tool.models.end()) {
        return &found->second;
    }
    if (!assets_.valid()) {
        return nullptr;
    }
    auto& scene = hood_.scene;
    ts2::scene::SceneBuilder builder(*assets_.get());
    builder.setDrawShadows(true);
    builder.setSeason(hood_.stats.season);
    const std::string dressed = builder.seasonModel(name);
    const int mesh = builder.model(dressed, {});
    ts2::scene::Instance* placed = builder.place(mesh, dressed, ts2::scene::Transform{});
    if (placed == nullptr) {
        ts2::diag::warning("decoration model missing: " + name);
        return nullptr;
    }
    // Lit and mirrored in the water as the neighborhood's other decorations.
    placed->litOutdoors = true;
    placed->seaReflected = true;
    placed->detailMesh = ts2::scene::detailedPlant(builder, dressed, mesh);
    std::map<int, int> softened;
    std::vector<int> looks = ts2::scene::plantLooks(builder, dressed, mesh, placed->detailMesh, softened);
    placed->detailMesh = looks.front();
    builder.markSeasonal(*placed, {});
    std::array<float, 4> e{FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& p : builder.scene().meshes[static_cast<std::size_t>(mesh)].primitives) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            e[0] = std::min(e[0], p.positions[i]);
            e[1] = std::min(e[1], p.positions[i + 1]);
            e[2] = std::max(e[2], p.positions[i]);
            e[3] = std::max(e[3], p.positions[i + 1]);
        }
    }
    builder.scene().instances.resize(1);
    const std::size_t first = scene.instances.size();
    for (int& look : looks) {
        look += look >= 0 ? static_cast<int>(scene.meshes.size()) : 0;
    }
    app::appendScene(scene, std::move(builder.scene()), ts2::scene::Transform{});
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    DecorationTool::Model model;
    model.extents = e[0] <= e[2] ? e : std::array<float, 4>{};
    model.box = builder.modelBox(dressed);
    model.look = scene.instances[first];
    model.looks = std::move(looks);
    model.effectsList = ts2::scene::hasEffectsList(*assets_.get(), name);
    scene.instances.pop_back();
    return &tool.models.emplace(guid, std::move(model)).first->second;
}

std::optional<ts2::tga::Pixels> Game::drawDecorationPicture(std::uint32_t guid, const std::string& name) {
    auto& tool = decorating_;
    const DecorationTool::Model* model = decorationModel(guid, name);
    if (model == nullptr || !model->box) {
        return std::nullopt;
    }
    const auto view = ts2::scene::modelPictureView(*assets_.get(), name + "_cres", model->box->first, model->box->second);
    if (!view) {
        return std::nullopt;
    }
    auto& scene = hood_.scene;
    std::size_t index = scene.instances.size();
    if (!tool.spare.empty()) {
        index = tool.spare.back();
        tool.spare.pop_back();
    } else {
        scene.instances.emplace_back();
    }
    // Drawn at the origin with only the picture's lights, its shadow groups showing.
    auto& instance = scene.instances[index];
    instance = model->look;
    instance.litOutdoors = false;
    instance.seaReflected = false;
    instance.part = ts2::scene::Part::Object;
    instance.shadow = ts2::scene::objectshadow::Kind::None;
    renderer_.setInstance(scene, index);
    std::vector<std::uint8_t> visible(scene.instances.size(), 0);
    visible[index] = 1;
    renderer_.show(std::move(visible));
    ts2::render::Camera camera;
    camera.eye = view->eye;
    camera.target = view->target;
    camera.up = view->up;
    camera.fovY = view->fovY;
    camera.nearPlane = view->nearPlane;
    camera.farPlane = view->farPlane;
    auto image = renderer_.drawInstancesToImage(camera, ts2::scene::kObjectPictureSize, ts2::scene::kObjectPictureSize, view->lighting, true);
    // The model leaves the neighborhood at once, so it is never drawn there.
    scene.instances[index].hidden = true;
    tool.spare.push_back(index);
    showHoodInstances();
    if (!image) {
        return std::nullopt;
    }
    ts2::tga::Pixels picture{image->width, image->height, std::move(image->rgba)};
    // The game files it in the user folder's cache the moment it is drawn.
    constexpr std::uint32_t kDecorationThumbnail = 0x4D533EDD;
    const auto cache = openFolder_.parent_path().parent_path() / "Thumbnails" / "CANHObjectsThumbnails.package";
    if (!ts2::content::storeThumbnail(cache, {kDecorationThumbnail, 0xFFFFFFFF, guid, 0}, picture)) {
        ts2::diag::warnOnce("decorations bin: drawn pictures can't be kept in the user folder's Thumbnails cache");
    }
    return picture;
}

void Game::holdDecoration() {
    auto& tool = decorating_;
    if (tool.guid == 0 || !tool.hood) {
        return;
    }
    const DecorationTool::Model* model = decorationModel(tool.guid, tool.type.model);
    if (model == nullptr) {
        tool.guid = 0;
        return;
    }
    auto& scene = hood_.scene;
    // A copy that went with the tool before is used again.
    std::size_t index = scene.instances.size();
    if (!tool.spare.empty()) {
        index = tool.spare.back();
        tool.spare.pop_back();
        scene.instances[index] = model->look;
    } else {
        scene.instances.push_back(model->look);
    }
    tool.instance = static_cast<int>(index);
    tool.picked = false;
    tool.held = {};
    tool.held.type = tool.guid;
    tool.held.angle = tool.angle;
    tool.cursor = app::Cursors::kHandHolding;
    renderer_.setInstance(scene, index);
    moveHeldDecoration();
    if (tool.type.sort == "effects") {
        addPlayingDecoration(index, tool.type.model);
    } else {
        dropPlayingDecoration(index);
    }
    if (const auto cube = hood_.stats.effectCubes.mark(scene, index, model->effectsList)) {
        renderer_.setInstance(scene, *cube);
    }
    showHoodInstances();
}

void Game::moveHeldDecoration() {
    auto& tool = decorating_;
    const DecorationTool::Model* model = tool.holding() ? decorationModel(tool.held.type, tool.type.model) : nullptr;
    if (model == nullptr || !tool.hood) {
        return;
    }
    auto& held = tool.held;
    held.position = {tool.at[0], tool.at[1], ts2::sim::decorationHeight(*tool.hood, tool.at[0], tool.at[1], tool.type.surface)};
    held.bounds = ts2::sim::decorationBounds(model->extents, held.position, held.angle);
    const auto index = static_cast<std::size_t>(tool.instance);
    auto& instance = hood_.scene.instances[index];
    instance.transform = ts2::scene::Transform::at(held.position[0], held.position[1], held.position[2], held.angle * 3.14159265358979f / 180.0f);
    instance.ground = held.bounds;
    renderer_.setPlace(index, instance.transform);
    // The held decoration shows red where it may not be placed.
    tool.ok = ts2::sim::checkDecoration(*tool.hood, held, decorationRules(tool.type)) == ts2::sim::DecorationProblem::None;
    const auto color = tool.ok ? std::nullopt : std::optional(kRefusedColor);
    if (instance.shapeColor != color) {
        instance.shapeColor = color;
        renderer_.setShapeColor(index, color);
    }
}

int Game::decorationUnderMouse(const std::array<float, 3>& ray) {
    auto& tool = decorating_;
    auto& scene = hood_.scene;
    if (tool.pickerInstances != scene.instances.size()) {
        tool.picker.prepare(scene);
        tool.pickerInstances = scene.instances.size();
    }
    const auto camera = orbit_.camera();
    const std::array<float, 3> eye{camera.eye[0], camera.eye[1], camera.eye[2]};
    const std::vector<std::uint8_t> shown = hoodShown();
    const auto& cubes = hood_.stats.effectCubes;
    // Only plants and decorations are picked up, not roads, bridges or the lots' objects. An effect is
    // picked up by its cube.
    const auto hit = tool.picker.pickAmong(scene, shown, eye, ray, [&](const ts2::scene::Instance& i) {
        return (i.ground.has_value() && !i.hidden && !i.imposterLot) || cubes.decorationOf(static_cast<std::size_t>(&i - scene.instances.data()));
    });
    if (hit && scene.terrain && ts2::scene::groundInFront(*scene.terrain, eye, ray, hit->distance, {})) {
        return -1;
    }
    return hit ? static_cast<int>(cubes.decorationOf(hit->instance).value_or(hit->instance)) : -1;
}

// The record of a placed plant or decoration that `instance` draws, found by its place and bounds.
std::optional<std::pair<bool, std::size_t>> Game::placedRecordOf(std::size_t instance) {
    auto& tool = decorating_;
    const auto& drawn = hood_.scene.instances[instance];
    if (!tool.hood || !drawn.ground) {
        return std::nullopt;
    }
    std::array<float, 3> at{0, 0, 0};
    drawn.transform.apply(at.data(), true);
    for (const bool flora : {true, false}) {
        const auto& list = flora ? tool.hood->objects.flora : tool.hood->objects.decorations;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& r = list[i];
            if (r.bounds == *drawn.ground && std::abs(r.position[0] - at[0]) < 0.01f && std::abs(r.position[1] - at[1]) < 0.01f &&
                std::abs(r.position[2] - at[2]) < 0.01f) {
                return std::pair{flora, i};
            }
        }
    }
    return std::nullopt;
}

void Game::pickUpDecoration(std::size_t instance) {
    auto& tool = decorating_;
    const auto record = placedRecordOf(instance);
    if (!record || !moveLot_.data.valid()) {
        ts2::diag::warning("a decoration that isn't in the neighborhood's objects can't be picked up");
        return;
    }
    const auto& placed = (record->first ? tool.hood->objects.flora : tool.hood->objects.decorations)[record->second];
    const auto data = moveLot_.data.get();
    if (!data) {
        return;
    }
    const auto type = data->catalog.find(placed.type);
    if (type == data->catalog.end() || type->second.model.empty() || decorationModel(placed.type, type->second.model) == nullptr) {
        ts2::diag::warning(std::format("decoration {} has no catalog entry with a model", placed.type));
        return;
    }
    tool.type = type->second;
    tool.instance = static_cast<int>(instance);
    tool.picked = true;
    tool.pickedFlora = record->first;
    tool.original = placed;
    tool.held = placed;
    tool.at = {placed.position[0], placed.position[1]};
    tool.hovered = -1;
    tool.cursor = app::Cursors::kHandHolding;
}

void Game::decorationMouse(const pf::Event& e, const std::array<float, 3>& ray, bool overPanels) {
    auto& tool = decorating_;
    if (!hood_.scene.terrain || !tool.hood) {
        return;
    }
    const bool left = e.button == pf::MouseButton::Left;
    const bool free = !neighborhoodCovered() && !dialogOpen() && !overPanels;
    const auto camera = orbit_.camera();
    const auto hit = app::hoodGroundHit(*hood_.scene.terrain, {camera.eye[0], camera.eye[1], camera.eye[2]}, ray);
    const float width = static_cast<float>(tool.hood->terrain.width) * 10, height = static_cast<float>(tool.hood->terrain.height) * 10;
    const auto onMap = [&](const std::array<float, 2>& p) { return p[0] > 0 && p[0] < width && p[1] > 0 && p[1] < height; };
    if (!tool.holding() && tool.eyedropper) {
        // The plant or decoration under the mouse is tinted green, its name shown at the ground point
        // under the mouse. A release over it holds a new copy of it, at the turn the last placing
        // left. A release anywhere else does nothing.
        const int under = free && hit ? decorationUnderMouse(ray) : -1;
        const auto record = under >= 0 ? placedRecordOf(static_cast<std::size_t>(under)) : std::nullopt;
        const std::uint32_t guid = record ? (record->first ? tool.hood->objects.flora : tool.hood->objects.decorations)[record->second].type : 0;
        eyedropDecoration(record ? under : -1);
        showEyedropTip(record ? hoodUi_.decorationName(guid) : std::string{}, hit ? *hit : std::array<float, 3>{});
        if (e.type == pf::Event::Type::MouseUp && left && record) {
            ts2::diag::info(std::format("eyedropper took decoration {}", guid));
            startDecorating(guid);
        }
        return;
    }
    if (!tool.holding()) {
        // The Hand Tool: the hand opens over a placed plant or decoration, closes on a press there,
        // and a release picks it up.
        if (e.type == pf::Event::Type::MouseMotion) {
            if (!tool.pressed) {
                tool.hovered = free ? decorationUnderMouse(ray) : -1;
                tool.cursor = tool.hovered >= 0 ? app::Cursors::kHandOpen : app::Cursors::kArrow;
            }
        } else if (e.type == pf::Event::Type::MouseDown && left && free && tool.hovered >= 0) {
            tool.pressed = true;
            tool.cursor = app::Cursors::kHandHolding;
        } else if (e.type == pf::Event::Type::MouseUp && left && tool.pressed) {
            tool.pressed = false;
            if (free && tool.hovered >= 0 && hit && onMap({(*hit)[0], (*hit)[1]})) {
                pickUpDecoration(static_cast<std::size_t>(tool.hovered));
            } else {
                tool.cursor = app::Cursors::kArrow;
            }
        }
        return;
    }
    // Away from the ground the mouse does nothing.
    if (!hit) {
        return;
    }
    const std::array<float, 2> at{(*hit)[0], (*hit)[1]};
    if (e.type == pf::Event::Type::MouseMotion) {
        if (tool.turnFrom) {
            // A drag turns it to face away from the press, staying where it was pressed.
            const float dx = at[0] - (*tool.turnFrom)[0], dy = at[1] - (*tool.turnFrom)[1];
            if (std::abs(dx) + std::abs(dy) >= kTurnDrag) {
                tool.angle = static_cast<float>((std::atan2(dy, dx) + 3.1415927f) * 180.0f * 0.31830987f);
                tool.held.angle = tool.angle;
                moveHeldDecoration();
            }
            return;
        }
        tool.at = at;
        moveHeldDecoration();
        return;
    }
    if (e.type == pf::Event::Type::MouseDown && left) {
        if (!free) {
            return;
        }
        tool.turnFrom = at;
        tool.at = at;
        moveHeldDecoration();
        return;
    }
    if (e.type != pf::Event::Type::MouseUp || !left || !tool.turnFrom) {
        return;
    }
    tool.turnFrom.reset();
    if (!free || !onMap(at)) {
        return;
    }
    const auto problem = ts2::sim::checkDecoration(*tool.hood, tool.held, decorationRules(tool.type));
    if (problem != ts2::sim::DecorationProblem::None) {
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        const auto line = static_cast<std::uint32_t>(problem);
        showWorldTip(data_.text(kNeighborhoodText, (kPlacingMessages << 16) | line), tool.held.position);
        return;
    }
    placeHeldDecoration();
}

void Game::placeHeldDecoration() {
    auto& tool = decorating_;
    using Kind = ts2::sim::DecorationChange::Kind;
    ts2::sim::DecorationChange change;
    if (tool.picked) {
        change = {Kind::Move, tool.pickedFlora, tool.original, tool.held};
    } else {
        // Plants from the bin's Flora sort join the neighborhood's plants, the others its decorations.
        change = {Kind::Add, tool.type.sort == "flora", {}, tool.held};
    }
    ts2::sim::applyDecorationChanges(tool.hood->objects, {change});
    tool.unsaved.push_back(change);
    tool.done.push_back({change, static_cast<std::size_t>(tool.instance)});
    tool.undone.clear();
    if (audio_) {
        (void)audio_->playUi("ui_build_garden_plop");
    }
    ts2::diag::info(std::format("{} decoration {} at {:.1f} {:.1f} {:.1f}, turned {:.0f}", tool.picked ? "moved" : "placed", tool.held.type,
                                tool.held.position[0], tool.held.position[1], tool.held.position[2], tool.held.angle));
    const auto index = static_cast<std::size_t>(tool.instance);
    showPlantLook(index, tool.held);
    if (index < tool.pickerInstances) {
        tool.picker.update(hood_.scene, index);
    }
    tool.instance = -1;
    tool.picked = false;
    tool.cursor = app::Cursors::kArrow;
    holdDecoration();
}

void Game::deleteHeldDecoration() {
    auto& tool = decorating_;
    if (!tool.holding()) {
        return;
    }
    if (tool.picked) {
        const ts2::sim::DecorationChange change{ts2::sim::DecorationChange::Kind::Remove, tool.pickedFlora, tool.original, {}};
        ts2::sim::applyDecorationChanges(tool.hood->objects, {change});
        tool.unsaved.push_back(change);
        tool.done.push_back({change, static_cast<std::size_t>(tool.instance)});
        tool.undone.clear();
        ts2::diag::info(std::format("deleted decoration {}", tool.original.type));
    }
    const auto index = static_cast<std::size_t>(tool.instance);
    hood_.scene.instances[index].hidden = true;
    // A deleted one's instance stays its own, for Undo to show it again.
    if (!tool.picked) {
        tool.spare.push_back(index);
    }
    // The bin's decoration is let go too, so the Hand Tool is left.
    tool.instance = -1;
    tool.picked = false;
    tool.guid = 0;
    tool.turnFrom.reset();
    tool.cursor = app::Cursors::kArrow;
    showHoodInstances();
}

void Game::stopDecorating() {
    auto& tool = decorating_;
    if (tool.holding() && tool.picked) {
        // A picked-up one goes back where it was.
        // BUGFIX: the game puts back only its place, so one turned while held kept the new turn.
        tool.held = tool.original;
        auto& instance = hood_.scene.instances[static_cast<std::size_t>(tool.instance)];
        instance.transform = ts2::scene::Transform::at(tool.original.position[0], tool.original.position[1], tool.original.position[2],
                                                       tool.original.angle * 3.14159265358979f / 180.0f);
        instance.ground = tool.original.bounds;
        instance.shapeColor.reset();
        renderer_.setPlace(static_cast<std::size_t>(tool.instance), instance.transform);
        renderer_.setShapeColor(static_cast<std::size_t>(tool.instance), std::nullopt);
    } else if (tool.holding()) {
        // A held copy goes with the tool.
        hood_.scene.instances[static_cast<std::size_t>(tool.instance)].hidden = true;
        tool.spare.push_back(static_cast<std::size_t>(tool.instance));
        showHoodInstances();
    }
    if (tool.eyedropper) {
        eyedropDecoration(-1);
        showEyedropTip({}, {});
    }
    tool.instance = -1;
    tool.picked = false;
    tool.guid = 0;
    tool.eyedropper = false;
    tool.hovered = -1;
    tool.pressed = false;
    tool.cursor = 0;
    tool.turnFrom.reset();
}

void Game::eyedropDecoration(int instance) {
    auto& tool = decorating_;
    if (instance == tool.hovered) {
        return;
    }
    const auto& scene = hood_.scene;
    for (const int i : {tool.hovered, instance}) {
        if (i >= 0 && static_cast<std::size_t>(i) < scene.instances.size()) {
            const auto color = i == instance ? std::optional(kEyedropperColor) : std::nullopt;
            hood_.scene.instances[static_cast<std::size_t>(i)].shapeColor = color;
            renderer_.setShapeColor(static_cast<std::size_t>(i), color);
        }
    }
    tool.hovered = instance;
}

void Game::startEyedropper() {
    startDecorating(0);
    decorating_.eyedropper = true;
    decorating_.cursor = app::Cursors::kEyedropper;
}

// A plant has the look of its place, as when the neighborhood loads.
void Game::showPlantLook(std::size_t instance, const ts2::nhood::PlacedRecord& record) {
    const auto model = decorating_.models.find(record.type);
    if (model == decorating_.models.end() || model->second.looks.empty()) {
        return;
    }
    const auto& looks = model->second.looks;
    hood_.scene.instances[instance].detailMesh = looks[ts2::scene::plantLookAt(record.position, looks.size())];
    renderer_.setInstance(hood_.scene, instance);
}

void Game::showDecorationStep(std::size_t instance, const ts2::nhood::PlacedRecord* record) {
    auto& tool = decorating_;
    if (instance >= hood_.scene.instances.size()) {
        return;
    }
    auto& drawn = hood_.scene.instances[instance];
    drawn.hidden = record == nullptr;
    if (record != nullptr) {
        drawn.transform = ts2::scene::Transform::at(record->position[0], record->position[1], record->position[2],
                                                    record->angle * 3.14159265358979f / 180.0f);
        drawn.ground = record->bounds;
        drawn.shapeColor.reset();
        renderer_.setPlace(instance, drawn.transform);
        renderer_.setShapeColor(instance, std::nullopt);
        showPlantLook(instance, *record);
    }
    if (instance < tool.pickerInstances) {
        tool.picker.update(hood_.scene, instance);
    }
    showHoodInstances();
}

void Game::stepDecorationHistory(bool back) {
    auto& tool = decorating_;
    auto& from = back ? tool.done : tool.undone;
    if (!tool.hood || from.empty()) {
        return;
    }
    // A picked-up one goes back first, as switching tools puts it back.
    if (tool.holding() && tool.picked) {
        stopDecorating();
    }
    const DecorationTool::Step step = from.back();
    from.pop_back();
    using Kind = ts2::sim::DecorationChange::Kind;
    ts2::sim::DecorationChange change = step.change;
    if (back) {
        change.kind = change.kind == Kind::Add ? Kind::Remove : change.kind == Kind::Remove ? Kind::Add : Kind::Move;
        std::swap(change.before, change.after);
    }
    if (ts2::sim::applyDecorationChanges(tool.hood->objects, {change}) != 0) {
        ts2::diag::warning("a decoration to undo or redo is no longer in the neighborhood");
    }
    tool.unsaved.push_back(change);
    showDecorationStep(step.instance, change.kind == Kind::Remove ? nullptr : &change.after);
    (back ? tool.undone : tool.done).push_back(step);
    ts2::diag::info(std::format("{} decoration {}", back ? "undid" : "redid", step.change.after.type != 0 ? step.change.after.type : step.change.before.type));
    if (audio_) {
        (void)audio_->playUi(back ? "ui_undo" : "ui_redo");
    }
}

void Game::changeNeighborhoodInfo(const std::filesystem::path& file,
                                  const std::function<void(ts2::lotrecords::NeighborhoodInfo&)>& change) {
    if (options_.lock == nullptr) {
        throw std::runtime_error("the save folder is not held by this game");
    }
    waitForHoodCamera();
    if (moveLot_.writing.valid()) {
        moveLot_.writing.wait();
    }
    ts2::dbpf::PackageImage package = ts2::dbpf::readImage(readWhole(file));
    const auto record = std::ranges::find(package.resources, ts2::lotrecords::kNeighborhoodInfoType,
                                          [](const ts2::dbpf::StoredResource& r) { return r.key.type; });
    if (record == package.resources.end()) {
        throw std::runtime_error("the neighborhood has no identity record");
    }
    auto info = ts2::lotrecords::readNeighborhoodInfo(record->compressed ? ts2::qfs::decompress(record->bytes) : record->bytes);
    if (!info) {
        throw std::runtime_error("its identity record can't be read");
    }
    change(*info);
    // The record is written with the newest pack installed.
    if (installedPacks_ != 0) {
        info->products = 31u - static_cast<std::uint32_t>(std::countl_zero(installedPacks_));
    }
    *record = ts2::dbpf::storeResource(record->key, ts2::lotrecords::writeNeighborhoodInfo(*info));
    ts2::content::SaveWriter writer(*options_.lock);
    writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
    writer.commit();
}

void Game::saveNight() {
    // A lot being moved or placed writes the neighborhood it read before.
    if (!unsavedNight_ || moveLot_.saved.valid() || placeLot_.saved.valid()) {
        return;
    }
    const auto& [file, night] = *unsavedNight_;
    try {
        changeNeighborhoodInfo(file, [picked = night](ts2::lotrecords::NeighborhoodInfo& info) { info.value3 = picked ? 1u : 0u; });
        unsavedNight_.reset();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood's day or night could not be saved, it is tried again at the next save: ") + ex.what());
    }
}

void Game::saveSeasons() {
    if (!unsavedSeasons_ || moveLot_.saved.valid() || placeLot_.saved.valid()) {
        return;
    }
    const auto& [file, seasons] = *unsavedSeasons_;
    try {
        changeNeighborhoodInfo(file, [&picked = seasons](ts2::lotrecords::NeighborhoodInfo& info) {
            for (std::size_t q = 0; q < picked.size(); ++q) {
                info.bytes[q] = static_cast<std::uint8_t>(picked[q]);
            }
        });
        ts2::diag::info(std::format("saved the neighborhood's seasons {} {} {} {}", seasons[0], seasons[1], seasons[2], seasons[3]));
        unsavedSeasons_.reset();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood's seasons could not be saved, they are tried again at the next save: ") + ex.what());
    }
}

void Game::saveCardTexts() {
    const auto& typed = hoodUi_.typedTexts();
    // A lot being moved or placed writes the neighborhood it read before.
    if (typed.empty() || moveLot_.saved.valid() || placeLot_.saved.valid()) {
        return;
    }
    if (moveLot_.writing.valid()) {
        moveLot_.writing.wait();
        finishLotPlacing();
        if (typed.empty()) {
            return;
        }
    }
    waitForHoodCamera();
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        const auto households = ts2::content::neighborhoodPackage(openFolder_);
        std::map<std::filesystem::path, ts2::dbpf::PackageImage> packages;
        const auto package = [&](const std::filesystem::path& file) -> ts2::dbpf::PackageImage& {
            const auto known = packages.find(file);
            return known != packages.end() ? known->second : packages.emplace(file, ts2::dbpf::readImage(readWhole(file))).first->second;
        };
        const std::uint8_t language = ts2::str::textLanguage();
        for (const auto& [family, bio] : typed.bios) {
            if (!ts2::sim::setHouseholdBio(package(households), family, bio, language)) {
                ts2::diag::error(std::format("the bio of household {} could not be saved: its texts can't be written", family));
            }
        }
        if (!typed.aspirations.empty()) {
            ts2::sim::giveAspirations(package(households), typed.aspirations);
        }
        if (!typed.descriptions.empty()) {
            auto& lots = package(openPackage_);
            std::string why;
            auto hood = ts2::sim::readMoveHood(lots, why);
            if (!hood) {
                throw std::runtime_error(why);
            }
            for (const auto& [lot, description] : typed.descriptions) {
                if (!ts2::sim::describeLot(*hood, lots, static_cast<std::int32_t>(lot), description, language)) {
                    ts2::diag::error(std::format("the description of lot {} could not be saved: its records can't be written", lot));
                }
            }
        }
        ts2::content::SaveWriter writer(*options_.lock);
        for (const auto& [file, changed] : packages) {
            writer.add(file, ts2::dbpf::writeImage(changed), ts2::content::SaveTarget::Replace);
        }
        writer.commit();
        ts2::diag::info(std::format("saved {} household bios, {} lot descriptions and {} new aspirations", typed.bios.size(), typed.descriptions.size(),
                                    typed.aspirations.size()));
        hoodUi_.forgetTypedTexts();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the texts typed on the cards could not be saved, they are tried again at the next save: ") + ex.what());
    }
}

std::optional<Game::HoodCameraView> Game::hoodCameraToSave() const {
    const app::Orbit& orbit = hoodOrbitBefore_ ? *hoodOrbitBefore_ : orbit_;
    if (!inNeighborhood_ || hoodFlight_ || !options_.shot.empty() || !orbit.rig || hoodAnglesOf_ != openPackage_) {
        return std::nullopt;
    }
    ts2::savedcamera::ViewState state;
    state.target = orbit.target;
    state.distance = orbit.distance;
    state.zoomingTo = orbit.distanceGoal;
    state.yaw = app::wrapAngle(orbit.yaw);
    state.pitchBlend = orbit.pitchBlend;
    state.freeZoom = orbit.freeZoom;
    return HoodCameraView{*orbit.rig, state};
}

void Game::putHoodCamera(ts2::dbpf::PackageImage& hood) const {
    if (const auto view = hoodCameraToSave()) {
        (void)ts2::sim::putNeighborhoodCamera(hood, view->rig, view->state);
    }
}

void Game::saveHoodCamera() {
    // A lot being moved or placed writes the neighborhood it read before.
    if (options_.lock == nullptr || lotSaveRunning()) {
        return;
    }
    auto view = hoodCameraToSave();
    if (!view) {
        return;
    }
    waitForHoodCamera();
    hoodCameraSaved_ = std::async(std::launch::async, [lock = options_.lock, file = openPackage_, view = std::move(*view)] {
        try {
            ts2::dbpf::PackageImage package = ts2::dbpf::readImage(readWhole(file));
            if (!ts2::sim::putNeighborhoodCamera(package, view.rig, view.state)) {
                return;
            }
            ts2::content::SaveWriter writer(*lock);
            writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            writer.commit();
            ts2::diag::info("saved the neighborhood camera's view");
        } catch (const std::exception& ex) {
            ts2::diag::error(std::string("the neighborhood camera's view could not be saved: ") + ex.what());
        }
    }).share();
}

void Game::waitForHoodCamera() const {
    if (hoodCameraSaved_.valid()) {
        hoodCameraSaved_.wait();
    }
}

void Game::dropCardTexts() {
    const auto& typed = hoodUi_.typedTexts();
    if (!typed.empty()) {
        ts2::diag::error(std::format("{} household bios, {} lot descriptions and {} new aspirations that could not be saved are lost", typed.bios.size(),
                                     typed.descriptions.size(), typed.aspirations.size()));
        hoodUi_.forgetTypedTexts();
    }
}

// Writes the picked seasons and the texts typed on the cards too.
void Game::saveDecorations() {
    saveNight();
    saveSeasons();
    saveCardTexts();
    auto& tool = decorating_;
    if (tool.unsaved.empty()) {
        return;
    }
    const std::size_t count = tool.unsaved.size();
    waitForHoodCamera();
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        // Read again, as the lot's save may have changed the neighborhood since the tool read it. The
        // open neighborhood's own package keeps its decorations, a college's or a downtown's too.
        const auto file = openPackage_;
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(readWhole(file));
        std::string why;
        auto hood = ts2::sim::readMoveHood(package, why);
        if (!hood) {
            throw std::runtime_error(why);
        }
        if (const std::size_t missing = ts2::sim::applyDecorationChanges(hood->objects, tool.unsaved); missing != 0) {
            ts2::diag::warning(std::format("{} moved or deleted decorations were no longer in the neighborhood", missing));
        }
        ts2::sim::writeMoveHood(*hood, package);
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        writer.commit();
        ts2::diag::info(std::format("saved {} decoration changes", count));
        tool.hood = std::move(hood);
        tool.package = std::move(package);
        tool.unsaved.clear();
        tool.failedSave.clear();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("{} decoration changes could not be saved, they are tried again at the next save: {}", count, ex.what()));
        tool.failedSave = openPackage_;
    }
}

void Game::forgetDecorating() {
    auto& tool = decorating_;
    tool.instance = -1;
    tool.picked = false;
    tool.guid = 0;
    tool.hovered = -1;
    tool.pressed = false;
    tool.cursor = 0;
    tool.turnFrom.reset();
    tool.models.clear();
    tool.spare.clear();
    tool.picker = {};
    tool.pickerInstances = 0;
    tool.hood.reset();
    tool.package = {};
    if (tool.failedSave.empty() || tool.failedSave != openPackage_) {
        if (!tool.failedSave.empty() && !tool.unsaved.empty()) {
            ts2::diag::error(std::format("{} decoration changes that could not be saved are lost", tool.unsaved.size()));
        }
        tool.unsaved.clear();
        tool.failedSave.clear();
    }
    tool.done.clear();
    tool.undone.clear();
    tool.eyedropper = false;
}

} // namespace app
