#include "game.hpp"

#include "game_shared.hpp"

#include "content/neighborhood.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "scene/pick.hpp"
#include "sim/neighbor_lot_click.hpp"

#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

using Box = ts2::sim::NeighborLotBox;

constexpr std::uint32_t kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kTaxiGroup = 0x7F805A61;  // "Phone Call - Transport - Taxi"

std::uint32_t boxText(Box::Text text) {
    switch (text) {
    case Box::Text::VisitCommunity:    return 0x00D20001;  // a string id, leakcheck: ok
    case Box::Text::Community:         return 0x00D20002;  // a string id, leakcheck: ok
    case Box::Text::Empty:             return 0x00D20004;  // a string id, leakcheck: ok
    case Box::Text::PlayHousehold:     return 0x00D20006;  // a string id, leakcheck: ok
    case Box::Text::Household:         return 0x00D20007;  // a string id, leakcheck: ok
    case Box::Text::ApartmentBuilding: return 0x00D2000B;  // a string id, leakcheck: ok
    case Box::Text::TravelToCommunity: return 0x00F00001;  // a string id, leakcheck: ok
    case Box::Text::NeedsOlderSim:     return 0x00F00005;  // a string id, leakcheck: ok
    case Box::Text::TryLodging:        return 0x00F00006;  // a string id, leakcheck: ok
    case Box::Text::NeedsLodging:      return 0x00F00007;  // a string id, leakcheck: ok
    case Box::Text::AlreadyLodging:    return 0x00F00008;  // a string id, leakcheck: ok
    }
    return 0;
}

ts2::sim::SimObject* taxiRunner(ts2::sim::World& world) {
    constexpr std::size_t kGlobalSimObject = 0x2A;  // object definition field
    return world.nextAfter(0, [](const ts2::sim::SimObject& o) { return o.definition.field(kGlobalSimObject) == 1; });
}

} // namespace

// The lot's own walls and roofs and the neighborhood's hills stop a click on a lot behind them. The
// neighborhood's trees don't.
bool Game::hidesNeighborLot(float x, float y, std::uint32_t lot, float distance) const {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto within = [](std::size_t i, const auto& range) { return i >= range.first && i - range.first < range.count; };
    const auto own = lotPicker_.pickAmong(lot_, lotVisible_, eye, ray, [&](const ts2::scene::Instance& instance) {
        const auto i = static_cast<std::size_t>(&instance - lot_.instances.data());
        return instance.part != ts2::scene::Part::Skirt && std::ranges::none_of(surroundings_, [&](const auto& s) { return within(i, s.second); }) &&
               std::ranges::none_of(neighborHouses_, [&](const auto& house) { return within(i, house); });
    });
    if (own && own->distance < distance) {
        return true;
    }
    std::vector<std::array<float, 4>> lots;
    for (const auto& f : hood_.stats.lotFootprints) {
        if (f.id == lot || f.id == enteredLot_) {
            lots.push_back({f.x0, f.y0, f.x1, f.y1});
        }
    }
    return lot_.terrain && ts2::scene::groundInFront(*lot_.terrain, eye, ray, distance, lots);
}

std::optional<Game::NeighborLotHit> Game::neighborLotAt(float x, float y) {
    const auto around = surroundings_.find(margin_);
    if (!lotLife_ || around == surroundings_.end() || openFolder_.filename() == "Tutorial" || pickGround(x, y)) {
        return std::nullopt;
    }
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = ts2::scene::imposterHit(around->second.imposters, eye, ray);
    const auto lot = static_cast<std::int32_t>(hit ? hit->lot : 0);
    if (!hit || !lotLife_->simulation().world().placedLotType(lot) || hidesNeighborLot(x, y, hit->lot, hit->distance)) {
        return std::nullopt;
    }
    return NeighborLotHit{lot, {eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance}};
}

bool Game::clickNeighborLot(float x, float y) {
    const auto hit = neighborLotAt(x, y);
    if (!hit) {
        return false;
    }
    const std::int32_t lot = hit->lot;
    auto& simulation = lotLife_->simulation();
    auto& world = simulation.world();

    auto* runner = taxiRunner(world);
    if (const auto test = simulation.code().behaviorByName(kTaxiGroup, "CT - Goto Community Lot TEST"); test && runner != nullptr) {
        const std::array<std::int16_t, 4> args{static_cast<std::int16_t>(world.openNeighborhood().value_or(0)), static_cast<std::int16_t>(lot), 0, 0};
        if (simulation.vm().runOnce(*runner, kTaxiGroup, *test, args).outcome != ts2::sim::Outcome::True) {
            return true;
        }
        runner = taxiRunner(world);
    }
    const auto click = ts2::sim::neighborLotClick(world, lot, world.find(lotLife_->selected()), runner != nullptr);
    const Box box = ts2::sim::neighborLotBox(click);

    constexpr std::uint32_t kOkText = 0x008E0001, kCancelText = 0x008E0002, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kDriveText = 0x00F00002, kWalkText = 0x00F00003, kFlyText = 0x00F00009;  // string ids, leakcheck: ok
    using What = NeighborLotAsked::What;
    neighborLotAsked_ = {lot, What::Told};
    std::vector<app::DialogBox::Button> buttons;
    switch (box.buttons) {
    case Box::Buttons::Ok: buttons = {{kDialogCancel, data_.text(kUiText, kOkText)}}; break;
    case Box::Buttons::YesNo:
        neighborLotAsked_.what = box.visits ? What::Visit : What::Play;
        buttons = {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}};
        break;
    case Box::Buttons::DriveWalkCancel:
    case Box::Buttons::DriveFlyCancel:
        neighborLotAsked_.what = What::Travel;
        buttons = {{kYesButton, data_.text(kLiveText, kDriveText)},
                   {kNoButton, data_.text(kLiveText, box.buttons == Box::Buttons::DriveFlyCancel ? kFlyText : kWalkText)},
                   {kDialogCancel, data_.text(kUiText, kCancelText)}};
        break;
    }
    const std::string name = box.namesHousehold() ? world.familyName(click.household.value_or(0)) : world.lotName(lot);
    constexpr std::uint32_t kPictureSide = 100;
    auto picture = box.household && click.household ? ts2::content::householdPicture(openFolder_, *click.household) : std::nullopt;
    if (picture) {
        picture = ts2::content::scaled(*picture, kPictureSide, kPictureSide);
    }
    neighborLotAsk_.open(screen_, uiWidth_, uiHeight_, gameName(), ts2::content::formatted(data_.text(kLiveText, boxText(box.text)), {name}), buttons,
                         picture ? &*picture : nullptr);
    endCameraDrag();
    pausedBeforeNeighborLot_ = lotLife_->paused();
    lotLife_->setPaused(true);
    return true;
}

void Game::closeNeighborLotAsk() {
    if (lotLife_ && pausedBeforeNeighborLot_) {
        lotLife_->setPaused(*pausedBeforeNeighborLot_);
    }
    pausedBeforeNeighborLot_.reset();
    neighborLotAsk_.close(screen_);
}

void Game::answerNeighborLot(std::uint32_t button) {
    using What = NeighborLotAsked::What;
    const NeighborLotAsked asked = neighborLotAsked_;
    const bool yes = button == kYesButton, no = button == kNoButton;
    if (yes && asked.what == What::Play) {
        constexpr std::uint32_t kSaveText = 0x00D20009;  // a string id, leakcheck: ok
        constexpr std::uint32_t kCancelText = 0x008E0002, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
        neighborLotAsked_.what = What::Save;
        neighborLotAsk_.open(screen_, uiWidth_, uiHeight_, gameName(), data_.text(kLiveText, kSaveText),
                             {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)},
                              {kDialogCancel, data_.text(kUiText, kCancelText)}});
        return;
    }
    closeNeighborLotAsk();
    if (asked.what == What::Save && (yes || no)) {
        playNeighborLot(static_cast<std::uint32_t>(asked.lot), yes);
    } else if ((asked.what == What::Visit && yes) || (asked.what == What::Travel && (yes || no))) {
        visitNeighborLot(asked.lot, no);
    }
}

void Game::visitNeighborLot(std::int32_t lot, bool walks) {
    if (!lotLife_) {
        return;
    }
    auto& simulation = lotLife_->simulation();
    auto* runner = taxiRunner(simulation.world());
    const auto tree = simulation.code().behaviorByName(kTaxiGroup, "CT - Goto Community Lot");
    if (runner == nullptr || !tree) {
        return;
    }
    const std::array<std::int16_t, 4> args{static_cast<std::int16_t>(simulation.world().openNeighborhood().value_or(0)), static_cast<std::int16_t>(lot), 0,
                                           static_cast<std::int16_t>(walks ? 1 : 0)};
    ts2::diag::step(std::format("visiting lot {}", lot));
    (void)simulation.vm().runOnce(*runner, kTaxiGroup, *tree, args);
}

void Game::playNeighborLot(std::uint32_t lot, bool saves) {
    const auto go = [this, lot](const std::string& problem) {
        if (!problem.empty()) {
            ts2::diag::error("the lot could not be saved: " + problem);
            return;
        }
        travelTo_ = lot;
        leaveFor(std::nullopt);
    };
    ts2::diag::step(std::format("playing lot {}", lot));
    if (saves) {
        saveLotShown(go, true, true);
    } else {
        go({});
    }
}

} // namespace app
