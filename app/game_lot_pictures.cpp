#include "game.hpp"
#include "lot_daylight.hpp"
#include "lot_life.hpp"

#include "content/cameras.hpp"
#include "content/lot_snapshots.hpp"
#include "diag/log.hpp"
#include "formats/jpeg.hpp"

#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace app {

// By day whatever the lot's clock shows, as in the original.
std::vector<ts2::content::LotSnapshotFile> Game::drawLotPictures(int facing) {
    std::vector<ts2::content::LotSnapshotFile> out;
    if (!lotContent_ || !lotContent_->worldBounds || !lot_.floorHeight) {
        return out;
    }
    const auto rig = ts2::content::lotSnapshotCamera(facing, [this](const std::string& name) { return ts2::content::findCamera(install_, name, options_.user); });
    auto place = rig ? ts2::content::lotSnapshotView(*rig, *lotContent_->worldBounds, 0) : std::nullopt;
    if (!place) {
        ts2::diag::warning("save: the lot's pictures are not drawn, as their camera can't be read from the game's files");
        return out;
    }
    const float ground = lot_.floorHeight(1, place->target[0], place->target[1]);
    place->target[2] += ground;
    place->eye[2] += ground;
    const auto started = std::chrono::steady_clock::now();

    ts2::scene::View view;
    view.eyeHeight = place->eye[2];
    ts2::render::Camera camera;
    camera.eye = place->eye;
    camera.target = place->target;
    lotPlace_.apply(camera.eye.data(), true);
    lotPlace_.apply(camera.target.data(), true);
    camera.fovX = place->fov * std::numbers::pi_v<float> / 180;
    camera.nearPlane = place->nearClip;
    camera.farPlane = place->farClip;
    camera.cutsFar = true;
    view.eye = std::array<float, 2>{camera.eye[0], camera.eye[1]};
    const float x = camera.target[0] - camera.eye[0], y = camera.target[1] - camera.eye[1], length = std::hypot(x, y);
    view.facing = length > 0 ? std::array<float, 2>{x / length, y / length} : view.facing;

    if (lotDaylight_) {
        lotDaylight_->hold(kImposterLighting, lotLife_->simulation().globals(), *assets_.get(), lot_, renderer_, *lotLife_);
    }
    fadeProps(place->eye);
    const auto fade = [this](const std::optional<ts2::scene::objectfade::View>& near) {
        lotLife_->fadeObjects(lot_, lotPose_, near);
        for (const std::size_t instance : lotLife_->shapeColored()) {
            renderer_.setShapeColor(instance, lot_.instances[instance].shapeColor);
            renderer_.setShapeAdds(instance, lot_.instances[instance].shapeAdds);
            renderer_.setShapeLight(instance, lot_.instances[instance].whiteAmbient, lot_.instances[instance].shapeSolid);
        }
    };
    fade({});
    renderer_.setHighlight(0, 0);
    renderer_.setTileHighlight({});
    for (const auto& picture : ts2::content::lotSnapshots(lotView_.top - lotView_.ground)) {
        view.level = lotView_.ground + picture.storey;
        view.walls = picture.wallsUp ? ts2::scene::WallView::Up : ts2::scene::WallView::Down;
        view.roofs = picture.roof;
        renderer_.show(lotShown(view));
        const auto image = renderer_.drawViewToImage(camera, ts2::content::kLotSnapshotSide, ts2::content::kLotSnapshotSide);
        if (!image) {
            ts2::diag::warning("save: the lot's pictures can't be drawn");
            out.clear();
            break;
        }
        out.push_back({ts2::content::lotSnapshotInstance(picture),
                       ts2::jpeg::encode({image->width, image->height, image->rgba}, ts2::content::kLotSnapshotQuality)});
    }
    if (lotDaylight_) {
        lotDaylight_->letGo(lotLife_->simulation().globals(), *assets_.get(), lot_, renderer_, *lotLife_);
    }
    fade(objectFade());
    renderer_.show(lotShown());
    ts2::diag::info(std::format("save: {} pictures of the lot drawn in {:.0f} ms", out.size(),
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()));
    return out;
}

} // namespace app
