#include "game.hpp"

#include "platform/platform.hpp"

#include <array>


namespace app {

void Game::cancelHand() {
    if (!lotUi_.handMode() || (!buyHand_.carrying() && !buyHand_.stashed())) {
        return;
    }
    buyHand_.raise(*lotLife_, 0);
    buyHand_.cancel(*lotLife_);
    buyDragFrom_.reset();
    buyDragCursor_.reset();
    buyDragLifted_ = false;
    cursors_.show(Cursors::kArrow);
}

void Game::leaveTool() {
    if (buyTool_ == LotUi::Tool::ForSale) {
        hoverForSale(0, {});
    }
    buyTool_ = LotUi::Tool::Hand;
    designPressed_ = 0;
    forSalePressed_ = false;
    roofAnglePressed_ = false;
    lotLife_->setDesignHovered(0);
    cursors_.show(Cursors::kArrow);
}

void Game::cancelStairs() {
    hideStairsPreview();
    stairsHeld_ = false;
    stairsPress_.reset();
    stairsPressedNumber_.reset();
    stairsMouseMoved_ = false;
    stairsPreviewDue_ = false;
}

void Game::cancelTool() {
    using Tool = LotUi::Tool;
    if (!lotLife_) {
        return;
    }
    switch (buyTool_) {
    // The game's terrain tools, Auto Roof and roof patterns don't take the command.
    case Tool::Level:
    case Tool::Sculpt:
    case Tool::GroundPaint:
    case Tool::AutoRoof:
    case Tool::RoofPattern: return;
    case Tool::Hand: cancelHand(); break;
    case Tool::Design:
    case Tool::Eyedropper:
    case Tool::Sledgehammer:
    case Tool::ForSale:
    case Tool::RoofAngle: leaveTool(); break;
    case Tool::Wall: stopWallTool(); break;
    case Tool::Floor: stopFloorTool(); break;
    case Tool::WallPaint: stopPaintTool(); break;
    case Tool::Stairs: cancelStairs(); break;
    case Tool::Railing: stopRailingTool(); break;
    case Tool::Platform: stopPlatformTool(); break;
    case Tool::GardenPlot: stopPlotTool(); break;
    case Tool::Awning: stopAwningTool(); break;
    case Tool::Roof:
        stopRoofTool();
        cursors_.show(Cursors::kArrow);
        break;
    }
    toolCancelled_ = (mouseHeld_ & (1u << static_cast<unsigned>(ts2::platform::MouseButton::Left))) != 0;
}

} // namespace app
