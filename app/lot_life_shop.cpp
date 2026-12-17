// What Open for Business's build tools ask of the lot: marking objects for sale and buying stock at
// wholesale.
#include "lot_life.hpp"

#include "formats/objd.hpp"
#include "sim/lot_businesses.hpp"

#include <algorithm>

namespace app {

namespace shop = ts2::sim::shop;

namespace {

// What was paid is kept in object data, which holds no more than this.
std::int32_t keepable(std::int32_t price) { return std::clamp(price, 0, 32767); }

} // namespace

const shop::Prices& LotLife::shopPrices() {
    if (!shopPrices_) {
        shopPrices_ = shop::loadPrices(sim_->code());
    }
    return *shopPrices_;
}

float LotLife::wholesaleMultiplier() {
    const auto* business = ts2::sim::seenBusiness(sim_->world(), sim_->globals());
    return business != nullptr ? business->wholesaleMultiplier : 1.0f;
}

std::int32_t LotLife::householdPrice(std::int32_t price) {
    auto& world = sim_->world();
    const auto family = world.lotHousehold();
    const auto* inventory = family ? world.inventory(ts2::sim::InventoryKind::Family, static_cast<std::int32_t>(*family)) : nullptr;
    return inventory != nullptr ? shop::householdPrice(*inventory, price) : price;
}

std::int32_t LotLife::catalogPrice(std::int32_t price) {
    // What costs nothing stays free at wholesale too.
    if (price <= 0) {
        return price;
    }
    return householdPrice(wholesaleLevel_ != 0 ? shop::wholesaleCost(price, wholesaleMultiplier()) : price);
}

// An object can be marked unless bit 0 of its OBJD field 0x3C is set or its own code says otherwise.
bool LotLife::sellable(std::uint32_t object) {
    const auto* o = lotObject(handLead(object));
    if (o == nullptr || o->isPerson() || (o->definition.field(shop::kNotForSaleField) & 1) != 0) {
        return false;
    }
    const auto answer = sim_->askObjectTree(o->id, "CT - Is Sellable?");
    return !answer || answer->front() == 1;
}

std::int32_t LotLife::unmarkingCost(std::uint32_t object) {
    const std::int32_t value = handPrice(object);
    return value - householdPrice(shop::baseCost(shopPrices(), value));
}

LotLife::SaleMark LotLife::saleMark(std::uint32_t object) {
    constexpr std::size_t kFunctionSort = 0x28, kSubsort = 0x5E;
    constexpr std::uint16_t kSurfaces = 2, kDisplays = 0x20;
    using What = SaleMark::What;
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    if (o == nullptr) {
        return {};
    }
    const std::int16_t flags = o->data[shop::kFlagsField];
    if ((flags & shop::kOutOfStock) != 0) {
        return {What::OutOfStock};
    }
    if ((flags & shop::kForSale) != 0) {
        return canPay(unmarkingCost(lead)) ? SaleMark{What::Price, shop::askedPrice(shopPrices(), *o)} : SaleMark{What::CantAfford};
    }
    const std::int16_t id = o->id;
    const bool display = o->definition.field(kFunctionSort) == kSurfaces && o->definition.field(kSubsort) == kDisplays;
    if (!sellable(lead)) {
        return {What::NotSellable};
    }
    return display && sim_->askObjectTree(id, "CT - Is Display Empty") ? SaleMark{What::EmptyDisplay} : SaleMark{};
}

void LotLife::toggleSellBit(std::uint32_t object, int level) {
    const std::int32_t price = keepable(householdPrice(shop::baseCost(shopPrices(), handPrice(object))));
    const std::int16_t args[] = {static_cast<std::int16_t>(level), static_cast<std::int16_t>(price), 0, 0};
    (void)sim_->askObjectTree(static_cast<std::int16_t>(object), "Debug - Toggle Sell Bit", args);
}

LotLife::SaleMark LotLife::toggleForSale(std::uint32_t object, int level) {
    using What = SaleMark::What;
    const std::uint32_t lead = handLead(object);
    if (!sellable(lead)) {
        return {};
    }
    const auto* o = lotObject(lead);
    if (o == nullptr || (o->data[shop::kFlagsField] & shop::kOutOfStock) != 0) {
        return {};
    }
    const bool before = (o->data[shop::kFlagsField] & shop::kForSale) != 0;
    if (before && !canPay(unmarkingCost(lead))) {
        return {What::CantAfford};
    }
    const std::int32_t value = handPrice(lead);
    toggleSellBit(lead, level);
    o = lotObject(lead);
    if (o == nullptr) {
        return {};
    }
    const bool after = (o->data[shop::kFlagsField] & shop::kForSale) != 0;
    if (before == after) {
        return after ? SaleMark{} : SaleMark{What::NotSellable};
    }
    // The household gets back what a stocked object costs less than one for the home, and pays it
    // when the object goes home again.
    const bool ownCost = sim_->askObjectTree(static_cast<std::int16_t>(lead), "CT - Custom Wholesale Price").has_value();
    auto* marked = lotObject(lead);
    if (marked == nullptr) {
        return {};
    }
    if (after) {
        const SaleMark mark{What::Price, shop::askedPrice(shopPrices(), *marked)};
        if (!ownCost) {
            const std::int32_t cost = keepable(householdPrice(shop::wholesaleCost(value, wholesaleMultiplier())));
            marked->data[shop::kPaidField] = static_cast<std::int16_t>(cost);
            handPay(cost - value);
        }
        return mark;
    }
    if (!ownCost) {
        handPay(value - marked->data[shop::kPaidField]);
    }
    return {What::Unmarked};
}

void LotLife::keepWholesaleCost(std::uint32_t object) {
    auto* lead = wholesaleLevel_ != 0 ? lotObject(handLead(object)) : nullptr;
    if (lead != nullptr) {
        lead->data[shop::kPaidField] = static_cast<std::int16_t>(keepable(handPurchasePrice(object)));
    }
}

void LotLife::stockWholesale(std::uint32_t object) {
    const std::uint32_t lead = handLead(object);
    const auto* o = wholesaleLevel_ != 0 ? lotObject(lead) : nullptr;
    if (o != nullptr && (o->definition.field(shop::kNotForSaleField) & 1) == 0) {
        toggleSellBit(lead, wholesaleLevel_);
    }
}

} // namespace app
