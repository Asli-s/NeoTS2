#include "game.hpp"

#include "game_shared.hpp"

#include "content/save_writer.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/lot_place.hpp"
#include "sim/move_in_rules.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004, kOkText = 0x008E0001;  // string ids, leakcheck: ok
constexpr std::uint32_t kForSaleIcon = 0xA9601494;

std::string withValue(std::string text, const std::string& value) {
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, value);
    }
    return text;
}

std::filesystem::path lotFileOf(const std::filesystem::path& folder, std::int32_t id) {
    return folder / "Lots" / (folder.filename().u8string() + u8"_Lot" + std::filesystem::path(std::to_string(id)).u8string() + u8".package");
}

ts2::dbpf::PackageImage readPackage(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        throw std::runtime_error("a package could not be read");
    }
    return ts2::dbpf::readImage(bytes);
}

} // namespace

void Game::moveInClicked(std::uint32_t lot) {
    const app::NeighborhoodUi::BinItem* family = hoodUi_.movingFamily();
    const auto* card = hoodUi_.card(lot);
    if (family == nullptr || card == nullptr) {
        return;
    }
    endCameraDrag();
    if (const auto refusal = hoodUi_.moveInRefusal(*card, *family); refusal != ts2::sim::MoveInRefusal::None) {
        showMoveInRefusal(refusal, family->familyName, card->name);
        return;
    }
    if (!card->apartmentLot) {
        card->family != 0 ? askToCombine(lot, *family, card->family, card->name) : askToMoveIn(lot, *family, *card);
        return;
    }
    switch (hoodUi_.apartmentChoice(*card, *family)) {
    case ts2::sim::ApartmentChoice::Either:
        apartmentBuilding_ = apartmentChoice_.open(screen_, uiWidth_, uiHeight_) ? lot : 0;
        break;
    case ts2::sim::ApartmentChoice::JoinTenant: showLotCard(lot, true); break;
    case ts2::sim::ApartmentChoice::TakeEmpty: askToMoveIn(lot, *family, *card); break;
    default: break;
    }
}

void Game::showMoveInRefusal(ts2::sim::MoveInRefusal refusal, const std::string& moving, const std::string& livingThere) {
    using Refusal = ts2::sim::MoveInRefusal;
    // String ids, leakcheck: ok
    constexpr std::uint32_t kCommunity = 0x00820004, kCommunityInCollege = 0x00C90009, kCannotAfford = 0x00820003, kCannotAffordInCollege = 0x00C90008;  // leakcheck: ok
    constexpr std::uint32_t kGreekHouse = 0x00C90015, kTooMany = 0x00C90014, kTooManyWithBabies = 0x00C9001D, kNoHumans = 0x00C90023;  // leakcheck: ok
    constexpr std::uint32_t kAway = 0x00D20017, kHotel = 0x00DD0022, kNoApartment = 0x00DF000D;  // leakcheck: ok
    constexpr std::uint32_t kCommunityIcon = 0xA9601493, kFamilyIcon = 0xA9601497, kGreekHouseIcon = 0xCCC30320, kOkButton = 2;
    const bool college = hoodUi_.collegeOpen();
    std::uint32_t id = 0, icon = 0;
    switch (refusal) {
    case Refusal::Community: id = college ? kCommunityInCollege : kCommunity, icon = kCommunityIcon; break;
    case Refusal::GreekHouse: id = kGreekHouse, icon = kGreekHouseIcon; break;
    case Refusal::TooMany: id = kTooMany, icon = kFamilyIcon; break;
    case Refusal::TooManyWithBabies: id = kTooManyWithBabies, icon = kFamilyIcon; break;
    case Refusal::CannotAfford: id = college ? kCannotAffordInCollege : kCannotAfford, icon = kForSaleIcon; break;
    case Refusal::Away: id = kAway, icon = kFamilyIcon; break;
    case Refusal::NoHumans: id = kNoHumans; break;
    case Refusal::Hotel: id = kHotel; break;
    case Refusal::NoApartment: id = kNoApartment, icon = kFamilyIcon; break;
    case Refusal::None:
    case Refusal::Unknown: return;
    }
    std::string text = data_.text(kNeighborhoodText, id);
    if (refusal == Refusal::Away) {
        text = withValue(std::move(text), livingThere);
    }
    text = withValue(std::move(text), moving);
    const auto picture = icon != 0 ? data_.image(kImages, icon) : std::nullopt;
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kOkButton, data_.text(kUiText, kOkText)}}, picture ? &*picture : nullptr);
}

void Game::askToMoveIn(std::uint32_t lot, const app::NeighborhoodUi::BinItem& family, const app::NeighborhoodUi::LotCard& card) {
    // String ids, leakcheck: ok
    constexpr std::uint32_t kAsk = 0x00820006, kAskInCollege = 0x00C9000A, kAskApartment = 0x00DF0005, kCost = 0x00820007;  // leakcheck: ok
    // A dorm and an apartment cost nothing to move into.
    const bool free = card.apartmentLot || card.lotType == ts2::sim::lot_type::kDorm;
    combineWith_ = 0;
    moveInLot_ = lot;
    moveIn_ = app::MoveIn{family.household, free ? 0 : static_cast<std::int32_t>(card.value.value_or(0))};
    std::string text = withValue(data_.text(kNeighborhoodText, card.apartmentLot ? kAskApartment : hoodUi_.collegeOpen() ? kAskInCollege : kAsk), family.familyName);
    if (!free) {
        text += "\n" + data_.text(kNeighborhoodText, kCost) + ts2::content::moneyText(card.value.value_or(0));
    }
    openMoveInAsk(text);
}

void Game::askToCombine(std::uint32_t lot, const app::NeighborhoodUi::BinItem& family, std::uint32_t with, const std::string& livingThere) {
    constexpr std::uint32_t kAsk = 0x00C90013;  // a string id, leakcheck: ok
    moveInLot_ = lot;
    combineWith_ = with;
    moveIn_ = app::MoveIn{family.household, 0};
    openMoveInAsk(withValue(withValue(data_.text(kNeighborhoodText, kAsk), family.familyName), livingThere));
}

void Game::openMoveInAsk(const std::string& text) {
    const auto picture = data_.image(kImages, kForSaleIcon);
    moveInAsk_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}},
                    picture ? &*picture : nullptr);
}

void Game::apartmentAnswer(app::ApartmentChoiceDialog::Answer answer) {
    using Answer = app::ApartmentChoiceDialog::Answer;
    if (answer == Answer::None) {
        return;
    }
    const std::uint32_t building = std::exchange(apartmentBuilding_, 0);
    const app::NeighborhoodUi::BinItem* family = hoodUi_.movingFamily();
    const auto* card = hoodUi_.card(building);
    if (family == nullptr || card == nullptr) {
        return;
    }
    if (answer == Answer::JoinTenant) {
        showLotCard(building, true);
    } else if (answer == Answer::TakeEmpty) {
        askToMoveIn(building, *family, *card);
    }
}

void Game::joinTenantClicked() {
    const auto tenant = hoodUi_.tenantToJoin();
    hoodUi_.hideCard();
    if (const auto* family = hoodUi_.movingFamily(); family != nullptr && tenant) {
        askToCombine(tenant->lot, *family, tenant->family, tenant->name);
    }
}

void Game::answerMoveIn(bool yes) {
    moveInAsk_.close(screen_);
    std::uint32_t lot = std::exchange(moveInLot_, 0);
    const std::uint32_t with = std::exchange(combineWith_, 0);
    if (!yes || lot == 0) {
        return;
    }
    const auto* card = hoodUi_.card(lot);
    const bool building = card != nullptr && card->apartmentLot;
    hoodUi_.hideCard();
    hoodUi_.dropMovingFamily();
    if (with != 0) {
        combineMoving_ = moveIn_.family;
        combineLot_ = with;
        combiningPopup_.open(screen_, uiWidth_, uiHeight_);
        combineFrames_ = 2;
        return;
    }
    if (building) {
        lot = makeApartment(lot, moveIn_.family);
    }
    if (lot != 0) {
        enterLot(lot, moveIn_);
    }
}

std::uint32_t Game::makeApartment(std::uint32_t building, std::uint32_t family) {
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        saveDecorations();
        ts2::dbpf::PackageImage package = readPackage(openPackage_);
        std::string why;
        std::optional<ts2::sim::MoveHood> hood = ts2::sim::readMoveHood(package, why);
        if (!hood) {
            throw std::runtime_error(why);
        }
        const auto id = ts2::sim::newLotId(nextLotId_, [&](std::int32_t lot) {
            std::error_code ec;
            return std::filesystem::exists(lotFileOf(openFolder_, lot), ec) || hood->lots.contains(lot);
        });
        if (!id) {
            throw std::runtime_error("no free lot id");
        }
        std::optional<std::int32_t> replaced;
        if (why = ts2::sim::addApartment(*hood, static_cast<std::int32_t>(building), *id, family, replaced); !why.empty()) {
            throw std::runtime_error(why);
        }
        if (replaced) {
            if (why = ts2::sim::removePlacedLot(package, static_cast<std::int16_t>(*replaced)); !why.empty()) {
                throw std::runtime_error(why);
            }
        }
        ts2::sim::writeMoveHood(*hood, package);
        if (why = ts2::sim::writeNewLots(*hood, package); !why.empty()) {
            throw std::runtime_error(why);
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(lotFileOf(openFolder_, *id), ts2::dbpf::writeImage(readPackage(lotFileOf(openFolder_, static_cast<std::int32_t>(building)))),
                   ts2::content::SaveTarget::Create);
        writer.add(openPackage_, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        if (replaced && std::filesystem::exists(lotFileOf(openFolder_, *replaced))) {
            writer.remove(lotFileOf(openFolder_, *replaced));
        }
        writer.commit();
        // The neighborhood already shown lets the new apartment be entered where its building stands.
        auto& footprints = hood_.stats.lotFootprints;
        if (const auto at = std::ranges::find(footprints, building, &ts2::scene::LotFootprint::id); at != footprints.end()) {
            ts2::scene::LotFootprint apartment = *at;
            apartment.id = static_cast<std::uint32_t>(*id);
            apartment.building = building;
            apartment.apartments.reset();
            apartment.highlight = apartment.placeholder = -1;
            footprints.push_back(std::move(apartment));
        }
        ts2::diag::info(std::format("made lot {} the apartment of household {} in building {}", *id, family, building));
        return static_cast<std::uint32_t>(*id);
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the apartment could not be made: ") + ex.what());
        return 0;
    }
}

} // namespace app
