#include "game.hpp"

#include "diag/log.hpp"
#include "scene/neighborhood_scene.hpp"
#include "sim/cheat_words.hpp"
#include "sim/ground_edit.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <future>
#include <string>
#include <system_error>
#include <utility>

namespace app {

namespace pf = ts2::platform;

bool Game::canPickGround() const {
    const bool carrying = moveLot_.lot != 0 || placeLot_.hood.has_value() || decorating_.holding();
    return inNeighborhood_ && cheats_.modifyNeighborhoodTerrain && !neighborhoodCovered() && !dialogOpen() && !carrying && !freeCam_;
}

void Game::pickGroundMouse(const pf::Event& e, const std::array<float, 3>& ray, std::uint32_t lot, bool overPanels) {
    auto& tool = groundEdit_;
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == pf::Event::Type::MouseUp && left) {
        tool.dragging = false;
        return;
    }
    const bool press = e.type == pf::Event::Type::MouseDown && left;
    const bool drag = e.type == pf::Event::Type::MouseMotion && tool.dragging && tool.from;
    if ((!press && !drag) || !canPickGround() || overPanels || !hood_.scene.terrain) {
        return;
    }
    const auto& ground = *hood_.scene.terrain;
    const auto camera = orbit_.camera();
    const auto hit = app::hoodGroundHit(ground, {camera.eye[0], camera.eye[1], camera.eye[2]}, ray);
    if (press) {
        tool.dragging = true;
        tool.from.reset();
        std::string why;
        ts2::dbpf::PackageImage package;
        std::optional<ts2::sim::MoveHood> hood;
        if (lot == 0 && hit) {
            saveDecorations();
            if (readHoodOnce(moveLot_, openPackage_, package, hood, why) && moveLot_.read) {
                tool.from = ts2::sim::pickedCorner(moveLot_.read->hood, (*hit)[0], (*hit)[1]);
            } else {
                ts2::diag::error("the neighborhood's ground can't be changed: " + why);
            }
        }
    }
    if (tool.from && hit && moveLot_.read) {
        auto& hood = moveLot_.read->hood;
        const auto to = press ? *tool.from : ts2::sim::pickedCorner(hood, (*hit)[0], (*hit)[1]);
        const auto [x0, x1] = std::minmax((*tool.from)[0], to[0]);
        const auto [y0, y1] = std::minmax((*tool.from)[1], to[1]);
        tool.corners = {x0, y0, x1, y1};
        tool.allowed = ts2::sim::canEditGround(hood, tool.corners);
        if (press) {
            const auto at = static_cast<std::size_t>(to[1]) * ground.columns + static_cast<std::size_t>(to[0]);
            tool.startHeight = at < ground.heights.size() ? ground.heights[at] : 0.0f;
        }
    }
    markPickedGround();
}

bool Game::pickedGroundKey(std::uint16_t key) {
    using How = ts2::sim::GroundEdit::How;
    constexpr std::uint16_t kOpenBracket = 0xDB, kBackslash = 0xDC, kCloseBracket = 0xDD;
    constexpr std::size_t kMostWaiting = 64;  // a held key outruns the painting
    auto& tool = groundEdit_;
    if (!canPickGround()) {
        return false;
    }
    ts2::sim::GroundEdit edit;
    edit.corners = tool.corners;
    switch (key) {
    case 'P': edit.how = How::Smooth; break;
    case kOpenBracket: edit.height = 1; break;
    case kCloseBracket: edit.height = -1; break;
    case kBackslash:
        edit.how = How::Level;
        edit.height = tool.startHeight;
        break;
    default: return false;
    }
    if (tool.from && tool.allowed && tool.waiting.size() < kMostWaiting) {
        tool.waiting.push_back(edit);
    }
    return true;
}

void Game::stepGroundEdits() {
    auto& tool = groundEdit_;
    auto& mover = moveLot_;
    if (tool.from && (!cheats_.modifyNeighborhoodTerrain || !mover.read || mover.read->file != openPackage_)) {
        tool.from.reset();
        tool.waiting.clear();
        markPickedGround();
    }
    const bool busy = mover.saved.valid() || mover.writing.valid() || placeLot_.saved.valid() || hoodRefreshing_.valid() || hoodSceneInUse();
    if (tool.from && !busy && tool.corners.x0 < tool.corners.x1 && tool.corners.y0 < tool.corners.y1 && !hoodOverlayMade(pickedGround_)) {
        markPickedGround();
    }
    if (tool.waiting.empty() || busy || !mover.read || !hood_.scene.terrain) {
        return;
    }
    if (options_.lock == nullptr) {
        ts2::diag::error("the neighborhood's ground could not be changed: the save folder is not held by this game");
        tool.waiting.clear();
        return;
    }
    loadLotRules();
    if (mover.data.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const auto data = mover.data.get();
    if (!data || !data->paints) {
        tool.waiting.clear();
        return;
    }
    saveDecorations();
    // What was saved since the ground was picked must not be written over.
    std::error_code ec;
    if (std::filesystem::last_write_time(openPackage_, ec) != mover.read->written || ec) {
        std::string why;
        ts2::dbpf::PackageImage package;
        std::optional<ts2::sim::MoveHood> hood;
        if (!readHoodOnce(mover, openPackage_, package, hood, why) || !mover.read) {
            ts2::diag::error("the neighborhood's ground could not be changed: " + why);
            tool.waiting.clear();
            return;
        }
    }
    // The undo history finds decorations by where they stand, so it ends here.
    decorating_.done.clear();
    decorating_.undone.clear();
    mover.placing = 0;
    mover.saved = std::async(std::launch::async, [edits = std::exchange(tool.waiting, {}), read = *mover.read, data, built = groundToRepaint(),
                                                  light = hood_.times.now().terrain, night = hood_.times.atNight,
                                                  deepenSea = options_.smoothLotSkirts]() mutable {
        app::MoveLotTool::Placed out;
        try {
            auto& hood = read.hood;
            const auto flora = hood.objects.flora;
            const auto decorations = hood.objects.decorations;
            for (const auto& edit : edits) {
                ts2::sim::editGround(hood, edit);
            }
            ts2::sim::writeMoveHood(hood, read.package);
            repaintPlaced(out, hood, std::move(built), *data->paints, light, night, deepenSea);
            plantChanges(flora, hood.objects.flora, out.plants);
            plantChanges(decorations, hood.objects.decorations, out.plants);
            out.read = std::move(read);
        } catch (const std::exception& ex) {
            out.problem = ex.what();
        }
        return out;
    });
}

void Game::changeTerrainType(const std::string& name) {
    const bool busy = moveLot_.saved.valid() || moveLot_.writing.valid() || placeLot_.saved.valid() || hoodRefreshing_.valid() || loadingScene() || collegeMaking_.valid();
    if (!inNeighborhood_ || options_.lock == nullptr || busy || moveLot_.lot != 0 || placeLot_.hood) {
        return;
    }
    loadLotRules();
    const auto data = moveLot_.data.get();
    if (!data || !data->paints) {
        return;
    }
    const auto type = std::ranges::find_if(data->paints->types, [&](const auto& t) { return ts2::sim::sameNoCase(t.first, name); });
    if (type == data->paints->types.end()) {
        return;
    }
    saveDecorations();
    std::string why;
    ts2::dbpf::PackageImage package;
    std::optional<ts2::sim::MoveHood> hood;
    if (!readHoodOnce(moveLot_, openPackage_, package, hood, why) || !hood || !moveLot_.read) {
        ts2::diag::error("the neighborhood's ground could not be changed: " + why);
        return;
    }
    hood->terrain.type = type->first;
    ts2::sim::writeMoveHood(*hood, package);
    moveLot_.read->hood = std::move(*hood);
    moveLot_.read->package = std::move(package);
    writeChangedHood();
    moveLot_.writing.wait();
    finishLotPlacing();
    refreshNeighborhood();
}

int Game::pickedGroundMaterial(const char* texture) {
    constexpr float kAlpha = 0.4f;
    auto& scene = hood_.scene;
    const auto made = std::ranges::find_if(scene.materials, [&](const ts2::scene::Material& m) { return m.name == texture && m.color[3] == kAlpha; });
    if (made != scene.materials.end()) {
        return static_cast<int>(made - scene.materials.begin());
    }
    auto image = assets_.get()->texture(texture);
    if (!image) {
        ts2::diag::warnOnce(std::string("ground highlight texture missing: ") + texture);
        return -1;
    }
    ts2::scene::Material material;
    material.name = texture;
    material.color = {1, 1, 1, kAlpha};
    material.unlit = true;
    material.image = static_cast<int>(scene.images.size());
    material.alpha = ts2::scene::AlphaMode::Blend;
    material.overSurface = true;
    scene.images.push_back(std::move(*image));
    scene.materials.push_back(std::move(material));
    renderer_.addMaterials(scene);
    return static_cast<int>(scene.materials.size()) - 1;
}

void Game::markPickedGround() {
    auto& tool = groundEdit_;
    ts2::scene::Mesh mesh;
    if (tool.from && hood_.scene.terrain && assets_.valid()) {
        constexpr std::uint8_t kNoFront = 4;
        const int material = pickedGroundMaterial(tool.allowed ? "lotselection-good" : "lotselection-bad");
        mesh = app::lotGhost(*hood_.scene.terrain, tool.corners, {}, kNoFront, 0, material, -1, -1);
    }
    showHoodOverlay(pickedGround_, std::move(mesh));
}

} // namespace app
