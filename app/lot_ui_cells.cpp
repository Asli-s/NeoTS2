#include "lot_ui.hpp"

#include "content/ui_text.hpp"
#include "sim/buy_sorts.hpp"
#include "sim/shop_prices.hpp"

#include <algorithm>

namespace app {

std::optional<std::int32_t> LotUi::catalogItemPrice(LotLife& life, bool building, std::uint32_t item) const {
    using Listing = BuildPanel::Listing;
    const auto entry = [&](const auto& list, const auto& price) -> std::optional<std::int32_t> {
        return item >= 1 && item <= list.size() ? std::optional<std::int32_t>(price(list[item - 1])) : std::nullopt;
    };
    const auto fence = [&](const std::vector<ts2::content::CatalogFence>& list) -> std::optional<std::int32_t> {
        const auto it = std::ranges::find(list, item, &ts2::content::CatalogFence::guid);
        return it != list.end() ? std::optional<std::int32_t>(it->price) : std::nullopt;
    };
    const auto kindPrice = [](const auto& kind) { return kind.second.price; };
    const Listing listing = building ? buildPanel_.listing() : Listing::Objects;
    switch (listing) {
    case Listing::Objects:
        if (const auto* covering = building ? nullptr : collectionCovering(item)) {
            return covering->cost;
        }
        break;
    case Listing::Greenhouse:
        if (isGreenhousePart(item)) {
            const auto wall = fence(greenhouseWalls_);
            return wall ? wall : entry(roofKinds_, kindPrice);
        }
        break;
    case Listing::Pools:
        if (isPoolKind(item)) {
            return entry(platformKinds_, kindPrice);
        }
        break;
    case Listing::Walls:
    case Listing::Floors: {
        const auto* covering = coveringOf(item);
        return covering != nullptr ? std::optional<std::int32_t>(covering->cost) : std::nullopt;
    }
    case Listing::HalfWalls: return fence(halfWalls_);
    case Listing::Fences: return fence(fences_);
    case Listing::RoofPatterns: return fence(roofPatterns_);
    case Listing::Tools: return entry(wallTools_, [](const auto& tool) { return tool.choice.price; });
    case Listing::Platforms: return entry(platformKinds_, kindPrice);
    case Listing::Awnings: return entry(awningKinds_, kindPrice);
    case Listing::Roofs: return entry(roofKinds_, kindPrice);
    case Listing::Elevation:
    case Listing::Water: return entry(elevationTools_, [](const auto& tool) { return tool.text.price; });
    case Listing::GroundPaints: return entry(groundPaints_, [](const auto& paint) { return paint.price; });
    case Listing::AutoRoof:
    case Listing::RoofAngle: return std::nullopt;
    }
    if (const auto staircase = staircases_.find(item); building && staircase != staircases_.end()) {
        return staircasePrice(staircase->second);
    }
    if (isFireplaceItem(building, item)) {
        return scriptedItems_.at(item).price;
    }
    const auto* goods = catalogObject(life, building, item);
    return goods != nullptr ? std::optional<std::int32_t>(goods->field(ts2::objd::field::kPrice)) : std::nullopt;
}

bool LotUi::isFireplaceItem(bool building, std::uint32_t item) const {
    return building && buildPanel_.listing() == BuildPanel::Listing::Objects && scriptedItems_.contains(item) && !staircases_.contains(item);
}

const ts2::objd::ObjectDefinition* LotUi::catalogObject(LotLife& life, bool building, std::uint32_t item) const {
    if (isFireplaceItem(building, item) || (building && staircases_.contains(item))) {
        return nullptr;
    }
    const auto listing = buildPanel_.listing();
    const bool objects = building ? listing == BuildPanel::Listing::Objects || (listing == BuildPanel::Listing::Greenhouse && !isGreenhousePart(item)) ||
                                        (listing == BuildPanel::Listing::Pools && !isPoolKind(item))
                                  : collectionCovering(item) == nullptr;
    const auto* type = objects ? life.simulation().code().objectType(item) : nullptr;
    return type != nullptr ? &type->definition : nullptr;
}

CatalogGrid::CellLook LotUi::catalogCellLook(LotLife& life, bool building, std::uint32_t item) {
    // "Cannot be set for sale".
    constexpr std::uint32_t kBuildText = 0x7F606C7A, kNotResellableTip = 0x0091001F;  // string ids, leakcheck: ok
    constexpr std::size_t kRooms = 0x27, kBuildType = 0x45, kCommunities = 0x64;
    CatalogGrid::CellLook look;
    look.wholesale = life.buysWholesale();
    if (const auto* goods = catalogObject(life, building, item)) {
        look.resellable = (goods->field(ts2::sim::shop::kNotForSaleField) & 1) == 0;
        look.fitsLot = ts2::sim::soldForLot(goods->field(kBuildType), goods->field(kRooms), goods->field(kCommunities), life.simulation().world().lotType());
    }
    if (const auto price = catalogItemPrice(life, building, item)) {
        const std::int32_t cost = life.catalogPrice(*price);
        look.affordable = life.canPay(cost);
        look.tip = ts2::content::moneyText(cost);
    }
    if (look.wholesale && !look.resellable) {
        look.tip = screen_.data().text(kBuildText, kNotResellableTip);
    }
    return look;
}

bool LotUi::catalogAllows(LotLife& life, bool building, std::uint32_t item) {
    // Every lot takes fireplaces. One that is too dear is refused when it is put down.
    if (isFireplaceItem(building, item)) {
        return true;
    }
    const auto look = catalogCellLook(life, building, item);
    // A business on a community lot stocks up on goods for homes too.
    const bool stock = look.wholesale && ts2::sim::sortsByCommunity(life.simulation().world().lotType());
    return look.affordable && (look.fitsLot || stock);
}

} // namespace app
