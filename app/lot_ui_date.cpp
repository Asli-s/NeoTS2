#include "content/date_meter.hpp"
#include "lot_life.hpp"
#include "lot_ui.hpp"
#include "names.hpp"
#include "platform/platform.hpp"
#include "sim/lifetime_benefits.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace app {

namespace {

// The Sim on the lot that is a neighbor, 0 when that neighbor isn't here.
std::int16_t simOfNeighbor(ts2::sim::World& world, std::int16_t neighbor) {
    std::int16_t found = 0;
    if (neighbor != 0) {
        world.nextAfter(0, [&](ts2::sim::SimObject& o) {
            if (o.isPerson() && world.neighborIdOf(o) == neighbor) {
                found = o.id;
                return true;
            }
            return false;
        });
    }
    return found;
}

} // namespace

int LotUi::businessPanelBottom() const {
    const int panel = businessPanel_.window();
    return panel >= 0 && businessPanel_.shown() ? screen_.y(panel) + screen_.height(panel) : 0;
}

void LotUi::showDateMeter(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kAspiration = 0x2E, kMinutesLeft = 0xBD, kScore = 0xBE, kPartner = 0xC2;
    const auto data = life.personData(sim);
    const auto person = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : std::int16_t{0}; };
    DateMeter::Shown shown;
    if (!liveMode() || hidden_ || person(kMinutesLeft) < 1) {
        dateMeter_.show(screen_, shown, width_, 0, 0);
        return;
    }
    // "Controller - Date" and "Controller - Group" hold the score levels and the tuning, whose value
    // 12 is the time left from which the clock blinks.
    constexpr std::uint32_t kDateGroup = 0x7F362A09, kOutingGroup = 0x7F98E48F;
    constexpr std::uint16_t kScoreLevels = 0x100D, kTuning = 0x1001;
    constexpr std::size_t kBlinkMinutes = 12;
    auto& world = life.simulation().world();
    shown.partner = person(kPartner);
    shown.kind = shown.partner != 0 ? DateMeter::Kind::Date : DateMeter::Kind::Outing;
    shown.sim = sim;
    shown.minutes = person(kMinutesLeft);
    const std::uint32_t group = shown.partner != 0 ? kDateGroup : kOutingGroup;
    auto& code = life.simulation().code();
    if (const auto* levels = code.constants(group, kScoreLevels)) {
        shown.value = ts2::content::dateScoreCurve(*levels).at(static_cast<float>(person(kScore)));
    }
    if (const auto* tuning = code.constants(group, kTuning); tuning != nullptr && tuning->size() > kBlinkMinutes) {
        shown.blinkMinutes = (*tuning)[kBlinkMinutes];
    }
    if (shown.partner != 0 && life.knowsNeighbor(shown.partner)) {
        if (const auto name = life.neighborName(shown.partner)) {
            shown.partnerName = app::fullName(name->first, name->last);
        }
        const int secondary = ts2::sim::lifetime_benefits::secondaryFlag(world, shown.partner);
        shown.aspiration = world.neighborPersonValue(shown.partner, kAspiration) ^ secondary;
        shown.portrait = targetPicture(wantPopupPortraits_, life, shown.partner);
        shown.wantSlots = world.wantSlots(shown.partner).wants;
    } else {
        shown.partner = 0;
    }
    dateMeter_.show(screen_, shown, width_, businessPanelBottom(), ts2::platform::ticksNs() / 1000000);
    if (dateMeter_.wantsOpen()) {
        showDateWants(life, shown.partner);
    }
}

void LotUi::showDateWants(LotLife& life, std::int16_t partner) {
    auto& world = life.simulation().world();
    const auto& wants = world.neighborWants(partner);
    const auto& fears = world.neighborFears(partner);
    DateWants& seen = dateWants_;
    if (seen.pending || seen.partner != partner || seen.names != life.namesVersion() || !sameWants(seen.wants, wants) || !sameWants(seen.fears, fears)) {
        seen.partner = partner;
        seen.names = life.namesVersion();
        seen.wants = wants;
        seen.fears = fears;
        seen.wantsShown = panelWants(life, seen.wants);
        seen.fearsShown = panelWants(life, seen.fears);
        seen.pending = wantPicturesLoading(seen.wantsShown) || wantPicturesLoading(seen.fearsShown);
    }
    const auto slots = world.wantSlots(partner);
    WantsPanel::Refill refill{partner, false, nullptr};
    if (const std::int16_t sim = simOfNeighbor(world, partner); sim != 0) {
        refill.pending = life.wantsRefilling(sim);
        refill.satisfied = &life.satisfiedWantPlaces(sim);
    }
    dateMeter_.wants().show(seen.wantsShown, seen.fearsShown, slots.wants, slots.fears, refill);
}

} // namespace app
