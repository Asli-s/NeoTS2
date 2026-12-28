#include "game.hpp"
#include "game_shared.hpp"

#include "content/downloads.hpp"

#include <optional>
#include <utility>

namespace app {

void Game::askCustomDelete() {
    const auto click = lotUi_.takeCustomClick();
    if (!click || !lotLife_) {
        return;
    }
    // The hand lets go of its object first, so a copy picked from the catalog doesn't count as used.
    if (buyHand_.carrying()) {
        buyHand_.cancel(*lotLife_);
    }
    // What a tool only shows under the pointer isn't on the lot.
    stopFloorTool();
    stopPaintTool();
    stopWallTool();
    lotUi_.askDeleteCustom(*lotLife_, *click);
}

bool Game::customDeleteMouse(int x, int y) {
    if (!lotUi_.customQuestionOpen()) {
        return false;
    }
    cursors_.show(app::Cursors::kArrow);
    if (const auto clicked = clickAt(x, y); clicked && lotLife_) {
        customDeleteAnswered(lotUi_.customQuestionClicked(*clicked, *lotLife_));
    }
    return true;
}

bool Game::customDeleteKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    using Key = ts2::platform::Key;
    if (!lotUi_.customQuestionOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    const bool yes = e.key == Key::Return;
    if (e.type == Type::KeyDown && !e.repeat && lotLife_ && (yes || e.key == Key::Escape)) {
        customDeleteAnswered(lotUi_.answerCustomQuestion(yes, *lotLife_));
    }
    return true;
}

void Game::customDeleteAnswered(bool coloursChanged) {
    if (coloursChanged && lotLife_) {
        lotUi_.checkDesignColours(*lotLife_);
        previewDesign();
    }
}

void Game::askDecorationDelete() {
    const auto file = hoodUi_.takeDecorationDelete();
    if (file.empty()) {
        return;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kTitle = 0x0016000F, kAskDelete = 0x00160011;  // string ids, leakcheck: ok
    constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004;                         // string ids, leakcheck: ok
    endCameraDrag();
    decorationToDelete_ = file;
    decorationDeleteAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(kUiText, kTitle), data_.text(kUiText, kAskDelete),
                              {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
}

void Game::answerDecorationDelete(bool yes) {
    decorationDeleteAsk_.close(screen_);
    if (yes && ts2::content::deleteDownload(decorationToDelete_)) {
        hoodUi_.removeCustomDecorations(decorationToDelete_);
    }
    decorationToDelete_.clear();
}

void Game::applyCustomContent() {
    if (std::exchange(customContentListed_, ts2::content::customContentAllowed()) == ts2::content::customContentAllowed()) {
        return;
    }
    lotUi_.relistCatalogs();
    hoodUi_.relistDecorations();
    if (!createSim_) {
        return;
    }
    CreateSim& create = *createSim_;
    create.headsFor.reset();
    create.simBinFor.reset();
    create.skinBinFor.reset();
    create.breedsFor.reset();
    create.hairShownFor.reset();
    if (!create.editing) {
        create.clothesListsFor.reset();
        create.faceListsFor.reset();
        return;
    }
    create.window.clothes().relist(screen_);
    create.window.cosmetics().relist();
    create.window.hair().relist();
    showCreateSimSim();
}

} // namespace app
