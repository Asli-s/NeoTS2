#include "game.hpp"

#include "placement_errors.hpp"
#include "platform/platform.hpp"
#include "platform_area.hpp"

#include "content/round_pool_corner.hpp"
#include "content/terrain_edit.hpp"
#include "scene/curved_pool.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace app {

namespace {

constexpr std::int32_t kRoundCorner = 5;  // the product in deckfoundations.txt
constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
constexpr int kPoolStorey = -1;
constexpr int kDirections = 8;  // a corner's direction goes by two
// Placement errors (UI text table 0x89, see placement_errors.cpp).
constexpr int kCantAfford = 0x16, kUpstairs = 0x8B;

PlatformArea tilesOf(const ts2::content::CurvedPoolCorner& c) { return PlatformArea::square(c.x - 1, c.y - 1, c.x + 1, c.y + 1); }

} // namespace

bool Game::roundCornerPicked() const {
    const auto choice = lotUi_.mode() == app::LotUi::Mode::Build && buyTool_ == app::LotUi::Tool::Platform ? lotUi_.platformChoice() : std::nullopt;
    return choice && choice->kind.product == kRoundCorner;
}

void Game::turnRoundCorner(int quarters) { roundCornerTurn_ = (roundCornerTurn_ + 2 * quarters + kDirections) % kDirections; }

void Game::aimRoundCorner(const std::array<float, 2>& at, int level) {
    if (!platformStart_) {
        platformCorner_ = PlatformCorner{static_cast<std::int32_t>(std::floor(at[0] + 0.5f)), static_cast<std::int32_t>(std::floor(at[1] + 0.5f)), level};
        return;
    }
    if (platformMouse_ == roundCornerMouse_) {
        return;
    }
    roundCornerMouse_ = platformMouse_;
    // The corner's own axes are the tool's y and x.
    const float dx = at[1] - static_cast<float>(platformStart_->y), dy = at[0] - static_cast<float>(platformStart_->x);
    constexpr float kQuarter = std::numbers::pi_v<float> / 2;
    const long quarter = std::lround((std::atan2(dy, dx) - kQuarter) / kQuarter);
    roundCornerTurn_ = static_cast<int>((quarter % 4 + 4) % 4) * 2;
    roundCornerDragged_ = true;
    cursors_.show(buyToolCursor());
}

std::optional<ts2::content::TerrainRefusal> Game::roundCornerRefusal(const ts2::content::CurvedPoolCorner& corner, int level, float& rim) {
    if (level != 0) {
        return ts2::content::TerrainRefusal{kUpstairs, static_cast<float>(corner.x - 1), static_cast<float>(corner.y - 1), level};
    }
    startWallManager();
    ts2::content::TerrainChanges unused;
    const ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, assets_.get()->buildScripts(),
                                         [this](std::int32_t x, std::int32_t y, std::int32_t l) { return terrainObjects(x, y, l); }, unused,
                                         lotLife_->simulation().world().lotShape().beachSide);
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    rim = edit.height({corner.x + bounds.minX, corner.y + bounds.minY, 0});
    return edit.roundCornerRefusal(corner, rim);
}

void Game::showRoundCorner() {
    if (!platformStart_) {
        platformDemolish_ = ts2::platform::ctrlHeld();
    }
    const auto& at = *platformCorner_;
    const RoundCornerShown wanted{at, roundCornerTurn_, platformDemolish_};
    if (roundCornerShown_ == wanted) {
        return;
    }
    roundCornerShown_ = wanted;
    const ts2::content::CurvedPoolCorner corner{at.y, at.x, roundCornerTurn_};
    float rim = 0;
    if (platformDemolish_) {
        showPlatformMarker("wallDrawDemolishActive");
    } else {
        const bool fits = lotLife_->canPay(buildFree() ? 0 : lotUi_.platformPrice(kRoundCorner)) && !roundCornerRefusal(corner, at.level, rim);
        showPlatformMarker(fits ? "curvedPoolShapeCursor" : "curvedPoolShapeCursorInvalid");
    }
    if (platformMarker_) {
        const auto m = (lotPlace_ * ts2::scene::Transform::at(0, 0, 0, ts2::scene::curvedpool::turn(corner))).m;
        auto place = ts2::scene::EmitterPlace::at(lotLife_->scenePointAt(static_cast<float>(at.x), static_cast<float>(at.y), at.level + 1, lot_));
        place.rotation = {m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
        platformMarker_->place(place);
    }
}

void Game::roundCornerButton(bool down) {
    if (down) {
        if (platformCorner_) {
            platformStart_ = platformCorner_;
            roundCornerMouse_ = platformMouse_;
            roundCornerDragged_ = false;
        }
        return;
    }
    if (!platformStart_) {
        return;
    }
    const PlatformCorner at = *platformStart_;
    platformStart_.reset();
    roundCornerShown_.reset();
    roundCornerDragged_ = false;
    cursors_.show(buyToolCursor());
    const auto tell = [&](int code, float gx, float gy, int level) {
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, code, 0, 0);
        if (!text.empty()) {
            showWorldTip(text, lotLife_->scenePointAt(gy, gx, level + 1, lot_));
        }
    };
    const std::int32_t price = buildFree() ? 0 : lotUi_.platformPrice(kRoundCorner);
    if (!platformDemolish_ && !lotLife_->canPay(price)) {
        tell(kCantAfford, static_cast<float>(at.y), static_cast<float>(at.x), at.level);
        return;
    }
    if (audio_) {
        (void)audio_->playUi("ui_build_pool_mup");
    }
    if (platformDemolish_) {
        // One that can't go stays without a word.
        if (const auto corner = ts2::content::curvedPoolAtCorner(*lotContent_, at.y, at.x); corner && !roundCornerStays(*corner)) {
            (void)demolishPlatform(tilesOf(*corner), kPoolStorey, ts2::content::BuildScripts::Platform::Kind::Pool, &*corner);
        }
        return;
    }
    const ts2::content::CurvedPoolCorner corner{at.y, at.x, roundCornerTurn_};
    float rim = 0;
    if (const auto refusal = roundCornerRefusal(corner, at.level, rim)) {
        if (refusal->code != 0) {
            tell(refusal->code, refusal->x, refusal->y, refusal->level);
        }
        return;
    }
    buildPlatform(kRoundCorner, tilesOf(corner), kPoolStorey, rim, price, &corner);
}

std::optional<int> Game::roundCornerStays(const ts2::content::CurvedPoolCorner& corner) {
    for (std::int32_t x = corner.x - 1; x <= corner.x; ++x) {
        for (std::int32_t y = corner.y - 1; y <= corner.y; ++y) {
            if (const auto why = poolTileRefusal(kPoolStorey, x, y)) {
                return why;
            }
        }
    }
    return std::nullopt;
}

} // namespace app
