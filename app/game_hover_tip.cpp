#include "game.hpp"

#include "game_shared.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "formats/objd.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/shop_prices.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kRestockSign = 0xF06CFE3C;  // "Shops - Restock Sign"
constexpr std::size_t kCategory = 0x4B;             // object definition field
constexpr std::uint16_t kGardenPlant = 0xA5, kOrchardTree = 0xAC, kHotelDoor = 0xB7, kApartmentDoor = 0xCC;

} // namespace

// A Sim's name, the price of something for sale, what a restock sign stands for, or the name of an object
// with OBJD field 0x2B set, such as a grave. Empty for anything else.
Game::HoverTip Game::hoverTip(std::uint32_t object) {
    namespace shop = ts2::sim::shop;
    if (object == 0) {
        return {};
    }
    if (lotLife_->isSim(object)) {
        return {lotUi_.fullName(*lotLife_, static_cast<std::int16_t>(object))};
    }
    auto& world = lotLife_->simulation().world();
    const std::uint32_t lead = lotLife_->handLead(object);
    const auto* o = world.find(static_cast<std::int16_t>(lead));
    if (o == nullptr) {
        return {};
    }
    if (o->definition.guid() == kRestockSign) {
        constexpr std::uint32_t kBuildText = 0x7F606C7A, kSoldOut = 0x91 << 16 | 0x20;  // string ids, leakcheck: ok
        const auto* stock = o->attributes.empty() ? nullptr : world.find(o->attributes[0]);
        if (stock == nullptr) {
            return {};
        }
        const auto* whole = world.find(static_cast<std::int16_t>(lotLife_->handLead(static_cast<std::uint32_t>(stock->id))));
        return {screen_.data().text(kBuildText, kSoldOut) + "  " + lotLife_->objectName((whole != nullptr ? whole : stock)->definition.guid())};
    }
    const std::int16_t sale = o->data[shop::kFlagsField];
    if ((sale & shop::kForSale) == 0 && o->definition.field(ts2::objd::field::kShowsName) == 0) {
        return {};
    }
    HoverTip tip;
    if (sale != 0) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C, kPriceNames = 0x12D << 16;  // string ids, leakcheck: ok
        const shop::Asked asked = shop::askedPrice(lotLife_->shopPrices(), *o);
        tip.text = screen_.data().text(kUiText, kPriceNames | static_cast<std::uint32_t>(asked.level)) + ": " + ts2::content::moneyText(asked.price);
    } else {
        tip.text = lotUi_.objectText(*lotLife_, lead, 0);
    }
    switch (o->definition.field(kCategory)) {
    case kGardenPlant: addPlantMood(tip, *o, 1); break;
    case kOrchardTree: addPlantMood(tip, *o, 11); break;
    case kHotelDoor:
    case kApartmentDoor: tip.text = doorTip(*o, std::move(tip.text)); break;
    default: break;
    }
    return tip;
}

// A plant's health, 0 to 6 from worst to best, 14 for a dead one and 15 for one asleep in winter,
// gives the second line and the face. The face's arrow is semi attribute 12: 0 none, 1 up, 2 down.
void Game::addPlantMood(HoverTip& tip, const ts2::sim::SimObject& plant, std::size_t healthAttribute) {
    constexpr std::uint32_t kHealthTexts = 0xEF << 16, kFirstHealth = 0x29, kFaces = 0xDAFE0400;
    constexpr std::size_t kTrendAttribute = 12;
    const auto health = static_cast<std::uint32_t>(plant.semiAttributes[healthAttribute]);
    const auto trend = static_cast<std::uint32_t>(plant.semiAttributes[kTrendAttribute]);
    if (health > 0xF || trend > 0xF) {
        return;  // only broken or modded plants
    }
    if (const std::string text = screen_.data().text(kLiveText, kHealthTexts | (kFirstHealth + health)); !text.empty()) {
        tip.text += "\n" + text;
    }
    tip.picture = kFaces | health << 4 | trend;
}

// Who lives behind an apartment or hotel door, "Vacant" when nobody does, and nothing when the lot
// isn't an apartment or a hotel. `name` is kept when the door's script has no answer.
std::string Game::doorTip(const ts2::sim::SimObject& door, std::string name) {
    namespace lot_type = ts2::sim::lot_type;
    constexpr std::uint32_t kVacant = 0xF1 << 16 | 1;
    constexpr std::size_t kFamily = 0x3D;         // person data
    constexpr std::int16_t kMostFamily = 0x7D00;  // from here on a family isn't a household's
    auto& simulation = lotLife_->simulation();
    auto& world = simulation.world();
    if (world.lotType() != lot_type::kHotel && world.lotType() != lot_type::kApartment) {
        return {};
    }
    const auto resident = simulation.askObjectTree(door.id, "CT - Get Resident NID");
    if (!resident) {
        return name;
    }
    const std::int16_t neighbor = (*resident)[0];
    if (neighbor < 0) {
        return screen_.data().text(kLiveText, kVacant);
    }
    const auto sim = lotLife_->neighborName(neighbor);
    if (!sim) {
        return name;
    }
    const std::int16_t family = world.neighborPersonValue(neighbor, kFamily);
    const std::string household = family > 0 && family < kMostFamily ? world.familyName(static_cast<std::uint32_t>(family)) : std::string();
    return household.empty() ? sim->last : household;
}

bool Game::tipOverNeighborLot(float x, float y, std::uint64_t now) {
    const auto over = neighborLotAt(x, y);
    if (!over) {
        return false;
    }
    const auto& world = lotLife_->simulation().world();
    const auto family = world.familyAtHomeOn(over->lot);
    const std::string name = family ? world.familyName(*family) : world.lotName(over->lot);
    spotTipPoint_ = over->point;
    screen_.setSpotTip(name);
    spotTipShown_ = name.empty() ? std::nullopt : std::optional(now);
    return true;
}

} // namespace app
