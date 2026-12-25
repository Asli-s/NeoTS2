#include "game.hpp"
#include "game_shared.hpp"

#include "content/delete_neighborhood.hpp"
#include "content/neighborhood.hpp"

#include <algorithm>
#include <cstdint>
#include <future>
#include <string>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x8E << 16 | 1, kYesText = 0x8E << 16 | 3, kNoText = 0x8E << 16 | 4;  // a string id, leakcheck: ok
constexpr std::uint32_t kQuestion = 0xC9 << 16 | 0x1B, kQuestionTitle = 0x87 << 16 | 6;
constexpr std::uint32_t kLoadedText = 0x83 << 16 | 0x19, kPlaceLoadedText = 0xC9 << 16 | 0x1C, kLastText = 0x83 << 16 | 0x21;
constexpr std::uint32_t kOk = 2;

} // namespace

void Game::askToDeleteNeighborhood() {
    if (chosen_ >= hoods_.size()) {
        return;
    }
    std::string text = data_.text(kNeighborhoodText, kQuestion);
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, hoods_[chosen_].name);
    }
    deleteHoodAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kQuestionTitle), text,
                        {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
}

void Game::answerDeleteNeighborhood(bool yes) {
    deleteHoodAsk_.close(screen_);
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
        refuse("The neighborhood could not be deleted: " + deleted.problem + ".");
        return;
    }
    ts2::diag::info("neighborhood " + name + " deleted");
    hoodRemoving_ = std::async(std::launch::async, [leftover = deleted.leftover] { ts2::content::removeDeletedNeighborhood(leftover); });
    removeNeighborhoodTile(chosen_);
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
