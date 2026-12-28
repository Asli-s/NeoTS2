#include "sim/ground_edit.hpp"

#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

namespace {

constexpr float kTile = 10;  // world units

std::int32_t cornerOn(float at, std::uint32_t tiles) {
    if (tiles == 0 || !std::isfinite(at)) {
        return 0;
    }
    const float along = at / (static_cast<float>(tiles) * kTile);
    const float corner = along * static_cast<float>(tiles + 1);
    return static_cast<std::int32_t>(std::clamp(corner, 0.0f, static_cast<float>(tiles)));
}

// A broken file may name another size than its grid has.
TileRect onMap(const movedetail::Ground& ground, const TileRect& r) {
    return {std::clamp(r.x0, 0, ground.width()), std::clamp(r.y0, 0, ground.height()), std::clamp(r.x1, 0, ground.width()),
            std::clamp(r.y1, 0, ground.height())};
}

} // namespace

std::array<std::int32_t, 2> pickedCorner(const MoveHood& hood, float x, float y) {
    return {cornerOn(x, hood.terrain.width), cornerOn(y, hood.terrain.height)};
}

bool canEditGround(MoveHood& hood, const TileRect& corners) {
    const movedetail::Ground ground(hood);
    const TileRect around{corners.x0 - 1, corners.y0 - 1, corners.x1 + 1, corners.y1 + 1};
    return !ground.anyObjectIn(around, movedetail::kBridge) && ground.lotAt(around) == 0;
}

bool editGround(MoveHood& hood, const GroundEdit& edit) {
    movedetail::Ground ground(hood);
    const TileRect r = onMap(ground, edit.corners);
    if (!canEditGround(hood, r)) {
        return false;
    }
    if (edit.how == GroundEdit::How::Smooth) {
        constexpr float kShare = 0.005f;
        movedetail::smoothCorners(ground, r, 0, 1, kShare, false);
    } else {
        for (std::int32_t x = r.x0; x <= r.x1; ++x) {
            for (std::int32_t y = r.y0; y <= r.y1; ++y) {
                ground.setHeight(x, y, edit.how == GroundEdit::How::Level ? edit.height : ground.heightAt(x, y) + edit.height);
            }
        }
    }
    ground.refitChanged();
    return true;
}

} // namespace ts2::sim
