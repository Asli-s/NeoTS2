#include "game.hpp"
#include "lot_life.hpp"

#include "content/story_album.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "platform/platform.hpp"

#include <cstdint>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // the text file, leakcheck: ok

} // namespace

void Game::openStoryEditor() {
    constexpr std::uint32_t kOwnerText = 0x00A90005, kFamilyTitle = 0x00160008, kHouseholdTitle = 0x00C80001, kNeighborhoodTitle = 0x0084000F;  // string ids, leakcheck: ok
    constexpr std::uint32_t kNoFamilyShots = 0x00A9002D, kNoHouseholdShots = 0x00CB0002, kNoNeighborhoodShots = 0x00A9002E;  // string ids, leakcheck: ok
    constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A;
    if (storyEditor_.isOpen() || options_.lock == nullptr || createSim_ || (inLot_ ? !lotLife_ : !inNeighborhood_)) {
        return;
    }
    finishSnapshot();
    StoryEditorDialog::Setup setup;
    setup.storytelling = openPackage_.parent_path() / "Storytelling";
    const std::uint32_t number = snapshotAlbum();
    if (number == 0) {
        return;
    }
    const auto* const world = inLot_ ? &lotLife_->simulation().world() : nullptr;
    const auto family = world != nullptr ? world->playedFamily() : std::nullopt;
    const std::string familyName = family ? world->familyName(*family) : std::string();
    setup.household = family.has_value();
    setup.owner = ts2::content::formatted(data_.text(kUiText, kOwnerText), {family ? familyName : openName_});
    if (family) {
        const bool student = world->studentHousehold(*family);
        setup.noSnapshotsText = student ? kNoHouseholdShots : kNoFamilyShots;
        setup.defaultTitle = ts2::content::formatted(data_.text(kUiText, student ? kHouseholdTitle : kFamilyTitle), {familyName});
    } else {
        setup.noSnapshotsText = kNoNeighborhoodShots;
        setup.defaultTitle = ts2::content::formatted(data_.text(kNeighborhoodText, kNeighborhoodTitle), {openName_});
    }
    if (auto album = ts2::content::readAlbum(setup.storytelling, number)) {
        setup.album = std::move(*album);
    } else if (ts2::content::hasAlbum(setup.storytelling, number)) {
        // Closing the window would write over the player's album.
        ts2::diag::warning(std::format("story editor: the album {:08x} can't be read, so it isn't opened", number));
        return;
    } else {
        setup.album.number = number;
        setup.album.neighborhoodName = openName_;
        setup.album.title = setup.defaultTitle;
        if (family) {
            setup.album.family = *family;
            setup.album.familyName = familyName;
            setup.album.lot = static_cast<std::uint32_t>(world->lotNumber().value_or(0));
            setup.album.lotName = world->lotName(world->lotNumber().value_or(0));
        }
    }
    if (!storyEditor_.open(screen_, uiWidth_, uiHeight_, std::move(setup))) {
        ts2::diag::warnOnce("story editor: the window's UI script is missing");
        return;
    }
    if (lotLife_ && inLot_) {
        endCameraDrag();
        pausedBeforeStoryEditor_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
}

void Game::closeStoryEditor() {
    if (!storyEditor_.isOpen()) {
        return;
    }
    storyEditor_.close(screen_);
    if (lotLife_ && pausedBeforeStoryEditor_) {
        lotLife_->setPaused(*pausedBeforeStoryEditor_);
    }
    pausedBeforeStoryEditor_.reset();
    if (storyAlbum_.isOpen() && hood_.id) {
        storyAlbum_.setPages(screen_, ts2::content::readStoryAlbum(openPackage_.parent_path(), *hood_.id));
    }
}

void Game::saveAndCloseStoryEditor() {
    if (storyEditor_.save(screen_)) {
        closeStoryEditor();
    }
}

void Game::updateStoryEditor(std::uint64_t ms) {
    storyAlbum_.tick(screen_, ms);
    storyEditor_.tick(screen_, ms);
    if (storyEditor_.takeCloseAsked()) {
        saveAndCloseStoryEditor();
    }
}

bool Game::storyEditorEvent(const ts2::platform::Event& e) {
    if ((!storyEditor_.isOpen() && !storyAlbum_.isOpen()) || quitBox_.isOpen()) {
        return false;
    }
    const auto [x, y] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
    return storyEditor_.isOpen() ? storyEditor_.event(screen_, e, x, y) : storyAlbum_.event(screen_, e, x, y, ts2::platform::ticksNs() / 1000000);
}

} // namespace app
