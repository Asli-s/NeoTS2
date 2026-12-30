#include "game.hpp"

#include "game_shared.hpp"

#include "content/ui_text.hpp"
#include "sim/vacation_days.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr int kOkButton = 2;

} // namespace

std::string Game::gameName() {
    constexpr std::uint32_t kGameName = 0x00010012;  // a string id, leakcheck: ok
    return data_.text(kUiText, kGameName);
}

// A lot someone owns is only played with its owner's household on it or by one that arrives on a trip,
// and a household that is out visiting is played on the lot it visits.
void Game::enterFromCard() {
    constexpr std::uint32_t kOwned = 0x00D20007, kOwnedVacationHome = 0x00D2001D, kVisiting = 0x00D20008;  // leakcheck: ok
    constexpr std::uint8_t kHouse = 0, kCommunity = 1;
    const std::uint32_t lot = hoodUi_.lotToEnter();
    const auto visit = hoodUi_.visitOfChosen();
    const auto* card = hoodUi_.card(lot);
    endCameraDrag();
    const bool vacationPlace = ts2::sim::isVacationType(hoodUi_.hoodType());
    const bool ownersOnly = card != nullptr && (card->lotType == kCommunity || (card->lotType == kHouse && vacationPlace));
    if (ownersOnly && card->owned && !card->visited && arrival() == nullptr) {
        const std::string text = ts2::content::formatted(data_.text(kNeighborhoodText, vacationPlace ? kOwnedVacationHome : kOwned), {card->owner});
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, gameName(), text, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
        return;
    }
    if (visit) {
        visitedLot_ = visit->lot;
        visitedLotAsk_.open(screen_, uiWidth_, uiHeight_, gameName(), ts2::content::formatted(data_.text(kNeighborhoodText, kVisiting), {visit->household, visit->lotName}),
                            {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}}, nullptr);
        return;
    }
    hoodUi_.hideCard();
    enterLot(lot);
}

void Game::answerVisitedLot(bool yes) {
    visitedLotAsk_.close(screen_);
    const std::uint32_t lot = std::exchange(visitedLot_, 0);
    if (yes && lot != 0) {
        hoodUi_.hideCard();
        enterLot(lot);
    }
}

} // namespace app
