#include "game.hpp"
#include "game_shared.hpp"
#include "cursors.hpp"
#include "neighborhood_ui.hpp"

#include "content/delete_neighborhood.hpp"
#include "content/neighborhood.hpp"
#include "content/ui_text.hpp"
#include "sim/delete_place.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <future>
#include <string>
#include <system_error>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kYesText = 0x8E << 16 | 3, kNoText = 0x8E << 16 | 4;  // a string id, leakcheck: ok
constexpr std::uint32_t kQuestion = 0xC9 << 16 | 0x1B, kPlaceQuestion = 0x86 << 16 | 0x37, kQuestionTitle = 0x87 << 16 | 6;
constexpr std::uint32_t kLoadedText = 0x83 << 16 | 0x19, kPlaceLoadedText = 0xC9 << 16 | 0x1C, kLastText = 0x83 << 16 | 0x21;

} // namespace

void Game::askToDeleteNeighborhood() {
    if (chosen_ >= hoods_.size()) {
        return;
    }
    placeToDelete_.clear();
    const std::string text = ts2::content::formatted(data_.text(kNeighborhoodText, kQuestion), {hoods_[chosen_].name});
    deleteHoodAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kQuestionTitle), text,
                        {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
}

void Game::answerDeleteNeighborhood(bool yes) {
    deleteHoodAsk_.close(screen_);
    if (const auto place = std::exchange(placeToDelete_, {}); !place.empty()) {
        if (yes) {
            answerDeletePlace(place);
        }
        return;
    }
    if (!yes || chosen_ >= hoods_.size()) {
        return;
    }
    description_.unfocus(screen_);
    screen_.setVisible(preview_, false);
    screen_.setModal(-1);
    const auto refuse = [&](const std::string& text) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kOk, data_.text(kUiText, kOkText)}}, nullptr);
    };
    if ((inNeighborhood_ || inLot_) && chosen_ == openHood_) {
        const bool placeOpen = openPackage_ != ts2::content::neighborhoodPackage(openFolder_);
        refuse(data_.text(kNeighborhoodText, placeOpen ? kPlaceLoadedText : kLoadedText));
        return;
    }
    if (hoods_.size() == 1) {
        refuse(data_.text(kNeighborhoodText, kLastText));
        return;
    }
    // The tile's video is read on another thread, and its open file would keep the folder in place.
    if (chosen_ < videos_.size() && videos_[chosen_].valid()) {
        videos_[chosen_].wait();
    }
    const auto folder = hoods_[chosen_].folder;
    const std::string name = ts2::diag::utf8(folder.filename());
    const auto deleted = options_.lock != nullptr ? ts2::content::deleteNeighborhood(*options_.lock, folder)
                                                  : ts2::content::DeletedNeighborhood{"the save folder is not held by this game", {}};
    if (!deleted.problem.empty()) {
        ts2::diag::error("neighborhood " + name + " is not deleted: " + deleted.problem);
        showHoodMessage("The neighborhood could not be deleted: " + deleted.problem + ".");
        return;
    }
    ts2::diag::info("neighborhood " + name + " deleted");
    hoodRemoving_ = std::async(std::launch::async, [leftover = deleted.leftover] { ts2::content::removeDeletedNeighborhood(leftover); });
    removeNeighborhoodTile(chosen_);
}

void Game::askToDeletePlace(const app::CollegeDialogs::Answer& answer) {
    placeToDelete_ = answer.college;
    deleteHoodAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kQuestionTitle),
                        ts2::content::formatted(data_.text(kNeighborhoodText, kPlaceQuestion), {answer.collegeName}),
                        {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
}

// Yes closes the chooser first, also when the place then stays.
void Game::answerDeletePlace(const std::filesystem::path& place) {
    const bool last = colleges_.placeCount() == 1;
    closeCollegeChooser();
    std::error_code error;
    if (place == openPackage_ || std::filesystem::equivalent(place, openPackage_, error)) {
        showHoodMessage(data_.text(kNeighborhoodText, kLoadedText));
        return;
    }
    if (last) {
        showHoodMessage(data_.text(kNeighborhoodText, kLastText));
        return;
    }
    cursors_.setBusy(true);
    const std::string problem = deletePlace(place);
    cursors_.setBusy(false);
    if (!problem.empty()) {
        ts2::diag::error("neighborhood " + ts2::diag::utf8(place.stem()) + " is not deleted: " + problem);
        showHoodMessage("The neighborhood could not be deleted: " + problem + ".");
        return;
    }
    hoodUi_.showSubNeighborhoodChoosers(openFolder_);
    // A read from before the deletion still has the place's households.
    hoodRefreshing_ = {};
    refreshNeighborhood();
}

std::string Game::deletePlace(const std::filesystem::path& place) {
    if (options_.lock == nullptr) {
        return "the save folder is not held by this game";
    }
    if (!inNeighborhood_ || loadingScene() || collegeMaking_.valid() || lotSaveRunning()) {
        return "the neighborhood is still being saved or loaded, so try again in a moment";
    }
    // A package still being read can't be replaced or deleted.
    if (hoodRefreshing_.valid()) {
        hoodRefreshing_.wait();
    }
    if (householdsReading_.valid()) {
        householdsReading_.wait();
    }
    saveDecorations();
    waitForHoodCamera();
    const auto tunings = app::familyTunings(install_);
    return ts2::sim::deletePlace(*options_.lock, place, tunings ? &*tunings : nullptr);
}

void Game::removeNeighborhoodTile(std::size_t index) {
    hoods_.erase(hoods_.begin() + static_cast<std::ptrdiff_t>(index));
    if (index < videos_.size()) {
        videos_.erase(videos_.begin() + static_cast<std::ptrdiff_t>(index));
    }
    if (openHood_ > index) {
        --openHood_;
    }
    chosen_ = 0;
    clickedTile_.reset();
    countPages();
    page_ = std::min(page_, pages_ - 1);
    showPage();
}

} // namespace app
