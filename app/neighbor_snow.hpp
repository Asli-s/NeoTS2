#pragma once

#include "content/lot.hpp"
#include "scene/assets.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace app {

// A neighbor's ground as it is drawn beside the played lot. Points are in its own tiles.
struct NeighborGround {
    std::optional<std::uint8_t> beachSide;
    std::function<bool(float x, float y)> leftOut;  // its road rows and what another lot covers
    std::function<float(float x, float y)> lift;    // how far it was moved onto the land around it
    std::function<std::array<float, 3>(float x, float y)> landNormal;  // which way the land around it faces there
    float paintLift = 0;                            // how far its paints lie over it
};

// Snow pieces of their own, which nothing joins.
struct NeighborSnowPieces {
    std::vector<ts2::scene::Primitive> surfaces;
    std::vector<ts2::scene::Instance> instances;
};

// Not in the original game, which shows no neighbor's house in lot view. Marks what snow can lie on in
// a neighbor's scene and makes the pieces for its ground, patios and roofs, all by the played lot's
// rules. Called once the ground lies where it is drawn and before the scene's parts are joined.
[[nodiscard]] NeighborSnowPieces markNeighborSnow(ts2::scene::Scene& scene, const std::shared_ptr<const ts2::content::Lot>& lot,
                                                  ts2::scene::Assets& assets, const NeighborGround& ground, bool poolStylePonds);

// Puts the pieces in the scene, hidden until snow lies (see scene::snowOnNeighbors).
void addNeighborSnow(ts2::scene::Scene& scene, NeighborSnowPieces pieces);

} // namespace app
