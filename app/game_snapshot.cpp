#include "game.hpp"
#include "lot_life.hpp"

#include "content/lot_pictures.hpp"
#include "content/target_pictures.hpp"
#include "content/ui_meters.hpp"
#include "diag/log.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kGroup = 0xA99D8A11, kFrame = 0x6D3388D3, kMaterial = 0x49596978;
constexpr std::uint32_t kTallScript = 0x3C605F90, kSquareScript = 0x3C605F97, kWideScript = 0x3C605F95;
// Whatever the frame's shape, its picture is stretched to this size.
constexpr unsigned kWidth = 600, kHeight = 450;

// The part of `image` in the rectangle (in pixels) stretched to the picture's size, opaque.
ts2::tga::Pixels stretched(const ts2::scene::Image& image, float left, float top, float width, float height) {
    ts2::tga::Pixels out{kWidth, kHeight, std::vector<std::uint8_t>(std::size_t{kWidth} * kHeight * 4, 255)};
    const auto place = [](float at, unsigned side) {
        const float inside = std::clamp(at, 0.0f, static_cast<float>(side - 1));
        const auto low = static_cast<unsigned>(inside);
        return std::tuple{low, std::min(low + 1, side - 1), inside - static_cast<float>(low)};
    };
    for (unsigned y = 0; y < kHeight; ++y) {
        const auto [y0, y1, fy] = place(top + (static_cast<float>(y) + 0.5f) * height / kHeight - 0.5f, image.height);
        for (unsigned x = 0; x < kWidth; ++x) {
            const auto [x0, x1, fx] = place(left + (static_cast<float>(x) + 0.5f) * width / kWidth - 0.5f, image.width);
            const auto at = [&](unsigned px, unsigned py, std::size_t c) {
                return static_cast<float>(image.rgba[(std::size_t{py} * image.width + px) * 4 + c]);
            };
            for (std::size_t c = 0; c < 3; ++c) {
                const float upper = std::lerp(at(x0, y0, c), at(x1, y0, c), fx), lower = std::lerp(at(x0, y1, c), at(x1, y1, c), fx);
                out.rgba[(std::size_t{y} * kWidth + x) * 4 + c] = static_cast<std::uint8_t>(std::lround(std::lerp(upper, lower, fy)));
            }
        }
    }
    return out;
}

} // namespace

void Game::updateSnapshot() {
    using Frame = ts2::sim::World::SnapshotRequest::Frame;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.snapshotAsked();
    if (asked == nullptr) {
        closeSnapshot();
        return;
    }
    if (asked->portraitOf != 0) {
        std::optional<ts2::sim::World::Snapshot> made;
        try {
            if (const auto portrait = portraitOf(asked->portraitOf, asked->hateLetter)) {
                made = makeSnapshot(asked->material, *portrait);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::string("snapshot: a portrait can't be read: ") + ex.what());
        }
        world.answerSnapshot(std::move(made));
        return;
    }
    if (viewfinder_ < 0) {
        if (dialogOpen()) {
            return;
        }
        viewfinder_ = screen_.load(kGroup, asked->frame == Frame::Tall ? kTallScript : asked->frame == Frame::Square ? kSquareScript : kWideScript, 0, 0);
        if (viewfinder_ < 0) {
            ts2::diag::warnOnce("snapshot: the viewfinder's UI script is missing");
            world.answerSnapshot(std::nullopt);
            return;
        }
        screen_.raise(viewfinder_);
    }
    const int width = uiWidth_, height = uiHeight_;
    screen_.move(viewfinder_, (width - screen_.width(viewfinder_)) / 2, (height - screen_.height(viewfinder_)) / 2);
}

// C takes the picture and Escape gives up. Other keys go on to the camera.
bool Game::snapshotKey(const pf::Event& e) {
    if (viewfinder_ < 0 || !lotLife_ || e.repeat || (e.key != pf::Key::C && e.key != pf::Key::Escape)) {
        return false;
    }
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.snapshotAsked();
    world.answerSnapshot(asked != nullptr && e.key == pf::Key::C ? takeSnapshot(asked->material) : std::nullopt);
    closeSnapshot();
    return true;
}

std::optional<ts2::sim::World::Snapshot> Game::takeSnapshot(const std::string& material) {
    const int frame = screen_.find(viewfinder_, kFrame);
    if (frame < 0) {
        ts2::diag::warning("snapshot: the viewfinder has no frame");
        return std::nullopt;
    }
    auto shown = lotShown();
    for (const std::size_t instance : lotLife_->plumbobInstances(lot_)) {
        if (instance < shown.size()) {
            shown[instance] = 0;
        }
    }
    renderer_.show(std::move(shown));
    const auto view = renderer_.drawViewToImage(viewCamera(), static_cast<unsigned>(width_), static_cast<unsigned>(height_));
    renderer_.show(lotShown());
    if (!view || view->width == 0 || view->height == 0) {
        ts2::diag::warning("snapshot: the view can't be drawn into a picture");
        return std::nullopt;
    }
    const auto pixels = [this](int at) { return static_cast<float>(at) * uiScale_; };
    const auto corner = screen_.position(frame);
    return makeSnapshot(material, stretched(*view, pixels(corner[0]), pixels(corner[1]), pixels(screen_.width(frame)), pixels(screen_.height(frame))));
}

// The picture of a Sim (its saved portrait, or one drawn now without it) or of an object type. A hate
// letter's is always drawn now.
std::optional<ts2::tga::Pixels> Game::portraitOf(std::uint32_t guid, bool hateLetter) {
    const std::int16_t neighbor = lotLife_->simulation().world().neighborIdWithGuid(guid);
    if (neighbor == 0) {
        return drawObjectPicture(guid);
    }
    if (hateLetter) {
        return portraitToSave(neighbor, true);
    }
    if (const auto saved = lotLife_->neighborPortrait(neighbor)) {
        if (const auto portrait = ts2::content::readCharacterPortrait(saved->file, saved->instance)) {
            return ts2::content::unpremultiplied(*portrait);
        }
    }
    if (const auto npc = lotLife_->npcPortrait(neighbor)) {
        return npc;
    }
    return portraitToSave(neighbor);
}

// `image` as a new picture of the lot, on a copy of `material`.
std::optional<ts2::sim::World::Snapshot> Game::makeSnapshot(const std::string& material, const ts2::tga::Pixels& image) {
    const auto base = assets_.get()->byName(kMaterial, material + "_txmt");
    if (!base) {
        ts2::diag::warning("snapshot: no material " + material);
        return std::nullopt;
    }
    const std::uint32_t number = std::random_device{}();
    try {
        ts2::sim::World::Snapshot out{number, ts2::content::makeLotPicture(ts2::content::paintingName(number), *base, image)};
        assets_.get()->addLotPicture(out.picture);
        return out;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("snapshot: ") + ex.what());
        return std::nullopt;
    }
}

void Game::closeSnapshot() {
    if (viewfinder_ >= 0) {
        screen_.remove(viewfinder_);
        viewfinder_ = -1;
    }
}

} // namespace app
