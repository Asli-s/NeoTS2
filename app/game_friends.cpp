#include "game.hpp"

#include "diag/log.hpp"
#include "scene/friend_arc.hpp"
#include "scene/neighborhood_scene.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

constexpr const char* kArcMaterialName = "relationshiparchgreen";

// Where a lot's arcs end: the middle of its tiles, 2 under the ground at its first corner.
std::optional<std::array<float, 3>> arcEnd(const ts2::scene::PaintedTerrain& ground, const ts2::scene::LotFootprint& lot) {
    constexpr float kTile = 10, kUnderGround = 2;
    const long x = std::lround(lot.x0 / kTile), y = std::lround(lot.y0 / kTile);
    if (x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= ground.columns || static_cast<std::uint32_t>(y) >= ground.rows) {
        return std::nullopt;
    }
    const std::size_t corner = static_cast<std::size_t>(y) * ground.columns + static_cast<std::size_t>(x);
    if (corner >= ground.heights.size()) {
        return std::nullopt;
    }
    return std::array<float, 3>{(lot.x0 + lot.x1) / 2, (lot.y0 + lot.y1) / 2, ground.heights[corner] - kUnderGround};
}

} // namespace

// The arcs and the highlights over the friends' lots are one mesh, made again when the household changes.
void Game::showFriendArcs() {
    auto shown = hoodUi_.shownFriends();
    auto& arcs = friendArcs_;
    auto& scene = hood_.scene;
    // The neighborhood's scene may have been built again without them.
    if (shown == arcs.shown && (!shown || !arcs.overlay.visible || hoodOverlayMade(arcs.overlay))) {
        return;
    }
    arcs.shown = std::move(shown);
    ts2::scene::Mesh mesh;
    if (arcs.shown && scene.terrain) {
        const bool materials = arcs.arcMaterial >= 0 && static_cast<std::size_t>(arcs.arcMaterial) < scene.materials.size() &&
                               scene.materials[static_cast<std::size_t>(arcs.arcMaterial)].name == kArcMaterialName;
        if (!materials) {
            addFriendMaterials();
        }
        const auto& ground = *scene.terrain;
        const auto& lots = hood_.stats.lotFootprints;
        const auto lotOf = [&](std::uint32_t id) { return std::find_if(lots.begin(), lots.end(), [&](const auto& f) { return f.id == id; }); };
        const auto home = lotOf(arcs.shown->home);
        const auto from = home != lots.end() ? arcEnd(ground, *home) : std::nullopt;
        std::vector<ts2::scene::Primitive> tubes;
        for (const std::uint32_t id : arcs.shown->lots) {
            const auto lot = lotOf(id);
            const auto to = lot != lots.end() ? arcEnd(ground, *lot) : std::nullopt;
            if (!from || !to) {
                continue;
            }
            if (arcs.highlightMaterial >= 0) {
                if (auto p = ts2::scene::friendLotHighlight(ground, *lot, arcs.highlightMaterial)) {
                    mesh.primitives.push_back(std::move(*p));
                }
            }
            if (auto tube = ts2::scene::friendArc(*from, *to, arcs.arcMaterial); !tube.indices.empty()) {
                tubes.push_back(std::move(tube));
            }
        }
        std::ranges::move(tubes, std::back_inserter(mesh.primitives));
    }
    showHoodOverlay(arcs.overlay, std::move(mesh));
}

bool Game::hoodOverlayMade(const HoodOverlay& overlay) const {
    const auto& scene = hood_.scene;
    return overlay.mesh >= 0 && static_cast<std::size_t>(overlay.mesh) < scene.meshes.size() &&
           scene.meshes[static_cast<std::size_t>(overlay.mesh)].name == overlay.name && overlay.instance >= 0 &&
           static_cast<std::size_t>(overlay.instance) < scene.instances.size() &&
           scene.instances[static_cast<std::size_t>(overlay.instance)].mesh == overlay.mesh;
}

void Game::showHoodOverlay(HoodOverlay& overlay, ts2::scene::Mesh mesh) {
    auto& scene = hood_.scene;
    overlay.visible = !mesh.primitives.empty();
    if (overlay.visible) {
        mesh.name = overlay.name;
        if (hoodOverlayMade(overlay)) {
            scene.meshes[static_cast<std::size_t>(overlay.mesh)] = std::move(mesh);
            renderer_.replaceMeshes(scene, {static_cast<std::size_t>(overlay.mesh)});
        } else {
            renderer_.addMaterials(scene);
            scene.meshes.push_back(std::move(mesh));
            overlay.mesh = static_cast<int>(scene.meshes.size() - 1);
            renderer_.addMeshes(scene);
            auto& instance = scene.instances.emplace_back();
            instance.mesh = overlay.mesh;
            instance.name = overlay.name;
            instance.neighborhoodOnly = true;
            instance.litOutdoors = true;
            overlay.instance = static_cast<int>(scene.instances.size() - 1);
            renderer_.setInstance(scene, static_cast<std::size_t>(overlay.instance));
        }
    }
    showHoodInstances();
}

void Game::addFriendMaterials() {
    auto& scene = hood_.scene;
    ts2::scene::Material arc;
    arc.name = kArcMaterialName;
    arc.color = {0.3f, 1, 0.3f, 0.6f};
    arc.specCoef = {1, 1, 1};
    arc.specPower = 20;
    arc.alpha = ts2::scene::AlphaMode::Blend;
    arc.layer = 17;  // blended surfaces, drawn after the highlights
    friendArcs_.arcMaterial = static_cast<int>(scene.materials.size());
    scene.materials.push_back(std::move(arc));

    friendArcs_.highlightMaterial = -1;
    constexpr const char* kTexture = "lotselection-good";
    auto image = assets_.get()->texture(kTexture);
    if (!image) {
        ts2::diag::warnOnce(std::string("lot highlight texture missing: ") + kTexture);
        return;
    }
    ts2::scene::Material highlight;
    highlight.name = kTexture;
    highlight.color = {1, 1, 1, 0.25f};
    highlight.unlit = true;
    highlight.image = static_cast<int>(scene.images.size());
    highlight.alpha = ts2::scene::AlphaMode::Blend;
    highlight.overSurface = true;  // it lies on the ground of a lot without an imposter
    scene.images.push_back(std::move(*image));
    friendArcs_.highlightMaterial = static_cast<int>(scene.materials.size());
    scene.materials.push_back(std::move(highlight));
}

} // namespace app
