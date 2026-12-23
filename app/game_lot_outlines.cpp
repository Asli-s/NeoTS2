#include "game.hpp"

#include "diag/log.hpp"
#include "scene/assets.hpp"
#include "scene/neighborhood_scene.hpp"

#include <algorithm>
#include <array>

namespace app {

namespace {

constexpr const char* kFirstMaterialName = "lotoutline-res-corner1";

// Adds the outlines' materials to the scene, one for each piece of an ordinary lot's outline and then
// of a dorm's, and returns the first one's index. A piece whose texture is missing keeps a
// see-through material.
int addOutlineMaterials(ts2::scene::Scene& scene, ts2::scene::Assets& assets) {
    // In the order of ts2::scene::OutlinePiece.
    constexpr std::array<const char*, ts2::scene::kOutlinePieces> kPieces{"corner1", "corner4", "corner3", "corner2", "edge4",  "edge3",
                                                                          "edge2",   "edge1",   "short4",  "short3",  "short2", "short1"};
    const int first = static_cast<int>(scene.materials.size());
    for (std::size_t i = 0; i < 2 * kPieces.size(); ++i) {
        ts2::scene::Material m;
        m.name = std::string(i < kPieces.size() ? "lotoutline-res-" : "lotoutline-dorm-") + kPieces[i % kPieces.size()];
        m.color = {1, 1, 1, 0};
        m.alpha = ts2::scene::AlphaMode::Blend;
        m.unlit = true;
        m.clamp = true;
        m.layer = 17;  // blended surfaces, drawn after the highlights
        if (auto image = assets.texture(m.name)) {
            m.color[3] = 1;
            m.image = static_cast<int>(scene.images.size());
            scene.images.push_back(std::move(*image));
        } else {
            ts2::diag::warnOnce("lot outline texture missing: " + m.name);
        }
        scene.materials.push_back(std::move(m));
    }
    return first;
}

} // namespace

void Game::showMoveInOutlines() {
    auto& outlines = moveInOutlines_;
    auto& scene = hood_.scene;
    std::vector<std::uint32_t> lots;
    const auto* family = hoodUi_.movingFamily();
    const bool movingOut = hoodUi_.tool() == NeighborhoodUi::Tool::MoveFamily;
    const Arrival* here = family == nullptr && !movingOut ? arrival() : nullptr;
    if (here != nullptr && scene.terrain && assets_.valid()) {
        for (const auto& footprint : hood_.stats.lotFootprints) {
            if (std::ranges::find(here->choice.lots, static_cast<std::int32_t>(footprint.id)) != here->choice.lots.end()) {
                lots.push_back(footprint.id);
            }
        }
    }
    if ((family != nullptr || movingOut) && scene.terrain && assets_.valid()) {
        for (const auto& footprint : hood_.stats.lotFootprints) {
            const auto* card = hoodUi_.card(footprint.id);
            // Move Family outlines every lot somebody lives on.
            if (card != nullptr && (movingOut ? card->family != 0 || !card->households.empty()
                                              : hoodUi_.moveInRefusal(*card, *family) == ts2::sim::MoveInRefusal::None)) {
                lots.push_back(footprint.id);
            }
        }
    }
    // The neighborhood's scene may have been built again without them.
    if (lots == outlines.lots && (lots.empty() || hoodOverlayMade(outlines.overlay))) {
        return;
    }
    outlines.lots = std::move(lots);
    ts2::scene::Mesh mesh;
    if (!outlines.lots.empty()) {
        const auto first = static_cast<std::size_t>(outlines.firstMaterial);
        if (outlines.firstMaterial < 0 || first >= scene.materials.size() || scene.materials[first].name != kFirstMaterialName) {
            outlines.firstMaterial = addOutlineMaterials(scene, *assets_.get());
        }
        std::array<ts2::scene::Primitive, ts2::scene::kOutlinePieces> pieces, dormPieces;
        for (const auto& footprint : hood_.stats.lotFootprints) {
            if (std::ranges::find(outlines.lots, footprint.id) != outlines.lots.end()) {
                const auto* card = hoodUi_.card(footprint.id);
                const bool dorm = card != nullptr && card->lotType == ts2::sim::lot_type::kDorm;
                ts2::scene::addLotOutline(*scene.terrain, footprint, dorm ? dormPieces : pieces);
            }
        }
        for (std::size_t i = 0; i < 2 * pieces.size(); ++i) {
            auto& piece = i < pieces.size() ? pieces[i] : dormPieces[i - pieces.size()];
            if (!piece.indices.empty()) {
                piece.material = outlines.firstMaterial + static_cast<int>(i);
                mesh.primitives.push_back(std::move(piece));
            }
        }
    }
    showHoodOverlay(outlines.overlay, std::move(mesh));
}

} // namespace app
