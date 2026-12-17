// Open for Business's build tools page while a lot is played: its For Sale tool and buying at wholesale.
#include "game.hpp"

#include "content/ui_text.hpp"
#include "placement_errors.hpp"
#include "game_shared.hpp"

#include <utility>

namespace app {

namespace pf = ts2::platform;

// The page works in Buy and Build mode. It opens Buy mode from the others, and closing it goes back.
void Game::updateBuildShop() {
    using Tool = LotUi::Tool;
    if (freeCam_) {
        return;  // the panel is only hidden and comes back with the mode
    }
    auto& panel = lotUi_.businessPanel();
    const bool open = panel.page() == BusinessPanel::Page::BuildTools;
    if (open && !shopFrom_) {
        openBuildTools();
    } else if (!open && shopFrom_) {
        closeBuildTools();
    }
    if (panel.takeForSaleClicked() && open && lotUi_.buyOrBuild()) {
        pickBuyTool(Tool::ForSale);
    }
    if (panel.takeWholesaleClicked() && open && lotUi_.buyOrBuild()) {
        // The mode starts over with its other look, the For Sale tool still in use.
        const bool selling = buyTool_ == Tool::ForSale;
        if (buyHand_.buying()) {
            buyHand_.cancel(*lotLife_);
        }
        lotUi_.reopenMode();
        buyTool_ = selling ? Tool::ForSale : Tool::Hand;
        cursors_.show(buyToolCursor());
    }
    lotLife_->buyWholesale(open && panel.wholesale() ? panel.priceLevel() : 0);
    if (saleHovered_ != 0 && (buyTool_ != Tool::ForSale || !lotUi_.buyOrBuild())) {
        hoverForSale(0, {});
    }
}

void Game::openBuildTools() {
    shopFrom_ = lotUi_.mode();
    lotUi_.businessPanel().endWholesale();
    if (!lotUi_.buyOrBuild()) {
        lotAction(lotUi_.modeKey(LotUi::Mode::Buy));
        settleHand(true);
        lotLife_->inventoryCommit();
        handMode_ = lotUi_.mode();
    }
    if (lotUi_.buyOrBuild()) {
        pickBuyTool(LotUi::Tool::ForSale);
    }
}

void Game::closeBuildTools() {
    const LotUi::Mode from = *std::exchange(shopFrom_, std::nullopt);
    lotUi_.businessPanel().endWholesale();
    lotLife_->buyWholesale(0);
    if (!lotUi_.buyOrBuild()) {
        lotUi_.endWholesale();
        return;
    }
    lotAction(LotUi::Action::HandTool);
    lotUi_.reopenMode();
    if (from != lotUi_.mode()) {
        lotAction(lotUi_.modeKey(from));
    }
}

void Game::answerBusinessPerks(bool accepted) {
    lotUi_.answerBusinessPerks(*lotLife_, accepted);
    if (accepted) {
        buyHand_.noteChange();
    }
}

bool Game::forSaleToolMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    if (!lotLife_ || buyTool_ != LotUi::Tool::ForSale || !lotUi_.buyOrBuild()) {
        forSalePressed_ = false;
        return false;
    }
    const bool left = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
    if (screen_.over(ix, iy)) {
        hoverForSale(0, {});
        // A press on the lot let go of over a panel does nothing.
        return left && std::exchange(forSalePressed_, false);
    }
    const bool motion = e.type == pf::Event::Type::MouseMotion;
    if ((!motion && !left) || (motion && down_)) {
        return false;
    }
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
    const std::uint32_t object = hit ? hit->object : 0;
    const std::array<float, 3> point = hit ? std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                  eye[2] + ray[2] * hit->distance}
                                           : std::array<float, 3>{};
    if (motion) {
        cursors_.show(Cursors::kForSale);
        hoverForSale(object, point);
        return false;
    }
    if (e.type == pf::Event::Type::MouseDown) {
        forSalePressed_ = true;
        hoverForSale(object, point);
    } else if (std::exchange(forSalePressed_, false) && object != 0) {
        const LotLife::SaleMark mark = lotLife_->toggleForSale(object, lotUi_.businessPanel().priceLevel());
        if (mark.what == LotLife::SaleMark::What::Price || mark.what == LotLife::SaleMark::What::Unmarked) {
            buyHand_.noteChange();
        }
        showSaleMark(mark, point);
    }
    return true;
}

// The object under the tool lights when it can be marked. What the tool tells of it shows as the mouse
// comes onto it.
void Game::hoverForSale(std::uint32_t object, const std::array<float, 3>& point) {
    const std::uint32_t lead = object != 0 ? lotLife_->handLead(object) : 0;
    if (lead == saleHovered_) {
        return;
    }
    saleHovered_ = lead;
    hideWorldTip();
    lotLife_->setDesignHovered(lead != 0 && lotLife_->sellable(lead) ? lead : 0);
    if (lead != 0) {
        showSaleMark(lotLife_->saleMark(lead), point);
    }
}

void Game::showSaleMark(const LotLife::SaleMark& mark, const std::array<float, 3>& point) {
    using What = LotLife::SaleMark::What;
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kBuildText = 0x7F606C7A;  // string ids, leakcheck: ok
    constexpr std::uint32_t kToolMessages = 0x91, kPriceNames = 0x12D;
    constexpr int kCantAfford = 0x16;
    const auto uiText = [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); };
    const auto message = [&](std::uint32_t line) { return screen_.data().text(kBuildText, kToolMessages << 16 | line); };
    std::string text;
    switch (mark.what) {
    case What::None: return;
    case What::Unmarked: hideWorldTip(); return;
    case What::NotSellable: text = message(0x1F); break;
    case What::OutOfStock: text = message(0x20); break;
    case What::EmptyDisplay: text = message(0x21); break;
    case What::CantAfford: text = placementErrorText(uiText, kCantAfford, 0, 0); break;
    case What::Price:
        text = uiText(kPriceNames, static_cast<std::uint32_t>(mark.asked.level)) + ": " + ts2::content::moneyText(mark.asked.price);
        break;
    }
    if (!text.empty()) {
        showWorldTip(text, point);
    }
}

} // namespace app
