#include "dialog_fills.hpp"
#include "lot_life.hpp"
#include "lot_ui.hpp"
#include "names.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

void LotUi::fillBusinessPanel(BusinessPanel& panel, SeenBusiness& seen, LotLife& life, const ts2::business::Business& business, std::int32_t lot) {
    using Page = BusinessPanel::Page;
    auto& sim = life.simulation();
    const auto& world = sim.world();
    const Page page = panel.page();
    if (page == Page::CashFlow) {
        panel.showCashFlow(business);
    }
    if (page == Page::Info && (seen.business != business || seen.lot != lot)) {
        // The script could change the business, so what it was asked about is kept.
        seen.business = business;
        seen.lot = lot;
        panel.showInfo(businessInfo(life, *seen.business, ts2::business::value(*seen.business, sim.code().familyTunings()), lot));
        return;
    }
    if (page != Page::Customers && page != Page::Employees) {
        return;
    }
    const auto onLot = [&](std::int16_t neighbor) {
        const auto* person = world.find(world.neighborData(neighbor, 0).value_or(0));
        return person != nullptr && !person->removed && person->x != ts2::sim::kOffLot && person->y != ts2::sim::kOffLot;
    };
    const bool customers = page == Page::Customers;
    std::vector<std::int16_t> neighbors;
    if (customers) {
        for (const auto& [neighbor, customer] : business.customers) {
            neighbors.push_back(neighbor);
        }
    } else {
        for (const auto& [neighbor, employee] : business.employees) {
            neighbors.push_back(neighbor);
        }
    }
    std::vector<BusinessPanel::Card> cards;
    trackedCardLeft_ = false;
    for (const std::int16_t neighbor : ts2::business::panelOrder(std::move(neighbors), onLot)) {
        const std::int32_t stars = customers ? business.customers.at(neighbor).loyaltyStars : 0;
        const bool here = onLot(neighbor), tracked = tracked_ != 0 && world.neighborData(neighbor, 0) == tracked_;
        if (here && tracked) {
            trackedCard_ = neighbor;
        }
        trackedCardLeft_ = trackedCardLeft_ || (!here && neighbor == trackedCard_);
        cards.push_back({neighbor, here, here && tracked, stars});
    }
    BusinessPanel::Looks looks;
    looks.name = [&](std::int16_t neighbor) {
        const auto name = life.neighborName(neighbor);
        return name ? app::fullName(name->first, name->last) : std::string();
    };
    looks.picture = [&](std::int16_t neighbor) { return targetPicture(customers ? customerPictures_ : employeePictures_, life, neighbor); };
    if (customers) {
        panel.showCustomers(std::move(cards), looks);
        return;
    }
    panel.showEmployees(std::move(cards), looks);
    if (const auto employee = panel.employee()) {
        panel.showEmployee(businessEmployee(life, business, *employee), [&](const ts2::sim::TalentBadge& badge) { return badgePicture(life, badge); });
    }
}

bool LotUi::openBusinessWindow() {
    constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xABBA8100, kPanel = 0x30899910;
    closeBusinessWindow();
    const int root = screen_.load(kScripts, kScript, 0, 0);
    if (root < 0) {
        return false;
    }
    businessWindow_ = root;
    modalBeforeBusiness_ = screen_.modal();
    paintFills(screen_, root, kScripts, kScript);
    businessPages_ = BusinessPanel{};
    businessPages_.attachIn(screen_, screen_.find(root, kPanel));
    businessPagesSeen_ = {};
    const auto [width, height] = screen_.size();
    screen_.move(root, (width - screen_.width(root)) / 2, (height - screen_.height(root)) / 2);
    screen_.raise(root);
    screen_.setModal(root);
    return true;
}

void LotUi::updateBusinessWindow(LotLife& life, std::int32_t lot) {
    const auto* business = life.simulation().world().business(lot);
    businessPages_.show(business != nullptr);
    businessPages_.tick();
    if (business != nullptr) {
        fillBusinessPanel(businessPages_, businessPagesSeen_, life, *business, lot);
    }
}

bool LotUi::businessWindowClicked(int window) {
    constexpr std::uint32_t kAccept = 0xA6002, kCancel = 0xA6003;
    if (businessPages_.clicked(window)) {
        if (const auto neighbor = businessPages_.takeClicked()) {
            clickedNeighbor_ = *neighbor;
        }
        return false;
    }
    const std::uint32_t id = screen_.id(window);
    return screen_.parent(window) == businessWindow_ && (id == kAccept || id == kCancel);
}

void LotUi::closeBusinessWindow() {
    if (businessWindow_ < 0) {
        return;
    }
    businessPages_.detach();
    screen_.remove(businessWindow_);
    screen_.setModal(modalBeforeBusiness_);
    businessWindow_ = modalBeforeBusiness_ = -1;
    businessPages_ = BusinessPanel{};
    businessPagesSeen_ = {};
}

} // namespace app
