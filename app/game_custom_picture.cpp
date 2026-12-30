#include "game.hpp"
#include "game_shared.hpp"
#include "lot_life.hpp"

#include "content/lot_pictures.hpp"
#include "diag/log.hpp"

#include <cstdint>
#include <exception>
#include <optional>
#include <random>
#include <string>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 1;             // a string id, leakcheck: ok
constexpr std::uint32_t kPaintingInfo = 0x00E60030, kDraftInfo = 0x00E60056;                   // string ids, leakcheck: ok

} // namespace

void Game::updateCustomPicture() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.customPictureAsked();
    if (asked == nullptr) {
        closeCustomPicture();
        return;
    }
    if (customPicture_.isOpen()) {
        customPicture_.update(screen_);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    if (customPicture_.open(screen_, uiWidth_, uiHeight_, options_.user / "Paintings", asked->draft)) {
        endCameraDrag();
        customPicturePauses_ = true;
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("custom painting: the window's UI script is missing, nothing is painted");
        world.answerCustomPicture(std::nullopt);
    }
}

bool Game::customPictureEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (customPictureInfo_.isOpen()) {
        if (const auto clicked = clickAt(x, y); clicked && customPictureInfo_.clicked(screen_, *clicked)) {
            customPictureInfo_.close(screen_);
        }
        return true;
    }
    if (customPicture_.event(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    if (!clicked) {
        return true;
    }
    using Click = CustomPictureDialog::Click;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.customPictureAsked();
    const Click click = customPicture_.clicked(screen_, *clicked);
    if (click == Click::Info) {
        const bool draft = asked != nullptr && asked->draft;
        customPictureInfo_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kLiveText, draft ? kDraftInfo : kPaintingInfo),
                                {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
    } else if (click == Click::Accept && asked != nullptr) {
        world.answerCustomPicture(customPictureMade(asked->material, asked->draft));
        closeCustomPicture();
    } else if (click != Click::None) {
        world.answerCustomPicture(std::nullopt);
        closeCustomPicture();
    }
    return true;
}

bool Game::customPictureKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!customPicture_.isOpen() || !lotLife_ || quitBox_.isOpen() || e.type != Type::KeyDown || e.repeat || e.key != ts2::platform::Key::Escape) {
        return false;
    }
    if (customPictureInfo_.isOpen()) {
        customPictureInfo_.close(screen_);
    } else {
        lotLife_->simulation().world().answerCustomPicture(std::nullopt);
        closeCustomPicture();
    }
    return true;
}

// Nameless when the picture can't be made. The Sim paints all the same.
ts2::content::LotPicture Game::customPictureMade(const std::string& material, bool draft) {
    constexpr std::uint32_t kMaterial = 0x49596978;
    const auto base = assets_.get()->byName(kMaterial, material + "_txmt");
    if (!base) {
        ts2::diag::warning("custom painting: no material " + material);
        return {};
    }
    try {
        return ts2::content::makeLotPicture(ts2::content::customPictureName(std::random_device{}(), draft), *base, customPicture_.canvas());
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("custom painting: ") + ex.what());
        return {};
    }
}

void Game::closeCustomPicture() {
    if (!customPicture_.isOpen()) {
        return;
    }
    customPictureInfo_.close(screen_);
    // The easel's script has paused the lot itself, and only goes on once it runs again.
    if (lotLife_ && customPicturePauses_) {
        lotLife_->setPaused(false);
    }
    customPicturePauses_ = false;
    customPicture_.close(screen_);
}

} // namespace app
