#include "buy_hand.hpp"

#include "scene/lot_parts.hpp"
#include "platform/platform.hpp"
#include "sim/delete_rules.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace app {

std::optional<float> groundHit(const ts2::scene::Scene& scene, const ts2::content::Lot& lot, const std::array<float, 3>& eye,
                               const std::array<float, 3>& ray, bool poolTops) {
    const auto terrain = std::find_if(scene.instances.begin(), scene.instances.end(), [](const ts2::scene::Instance& i) {
        return i.object == 0 && !i.neighborHouse && !i.imposterLot && i.name == "terrain";
    });
    const ts2::scene::Heights heights(lot);
    const auto* grid = heights.grid();
    if (terrain == scene.instances.end() || grid == nullptr || grid->width < 2 || grid->height < 2) {
        return std::nullopt;
    }
    const int level = ts2::content::groundGridLevel(lot);
    const auto surface = lot.grids.find(ts2::content::kSurfaceGridInstance);
    // Into the ground's own space, where its corners stand at whole x and y.
    const auto toGround = terrain->transform.rigidInverse();
    std::array<float, 3> o = eye, d = ray;
    toGround.apply(o.data(), true);
    toGround.apply(d.data(), false);
    const float width = static_cast<float>(grid->width - 1), depth = static_cast<float>(grid->height - 1);
    const auto above = [&](float t) { return o[2] + d[2] * t - heights.blended(level, o[0] + d[0] * t, o[1] + d[1] * t); };
    const auto open = [&](float t) {
        return !poolTops && surface != lot.grids.end() && ts2::scene::surfaceOpen(surface->second, level, o[0] + d[0] * t, o[1] + d[1] * t);
    };
    float t0 = 0, t1 = std::numeric_limits<float>::max();
    for (const auto& [origin, dir, high] : {std::tuple{o[0], d[0], width}, std::tuple{o[1], d[1], depth}}) {
        if (std::abs(dir) < 1e-9f) {
            if (origin < 0 || origin > high) {
                return std::nullopt;
            }
            continue;
        }
        const float a = (0 - origin) / dir, b = (high - origin) / dir;
        t0 = std::max(t0, std::min(a, b));
        t1 = std::min(t1, std::max(a, b));
    }
    if (t0 > t1) {
        return std::nullopt;
    }
    constexpr float kStep = 0.25f;  // tiles
    const float across = std::sqrt(d[0] * d[0] + d[1] * d[1]);
    if (across <= 1e-6f) {
        // Straight down or up: the ground is right below the eye.
        if (std::abs(d[2]) < 1e-9f) {
            return std::nullopt;
        }
        const float t = (heights.blended(level, o[0], o[1]) - o[2]) / d[2];
        return t >= 0 && !open(t) ? std::optional<float>(t) : std::nullopt;
    }
    const float dt = kStep / across;
    float before = t0;
    if (above(before) <= 0 && !open(before)) {
        return before;
    }
    const auto steps = static_cast<int>(std::min(1e6f, std::ceil((t1 - t0) / dt))) + 1;
    for (int step = 1; step <= steps; ++step) {
        const float at = std::min(t0 + static_cast<float>(step) * dt, t1);
        if (above(at) <= 0) {
            float lo = before, hi = at;
            for (int k = 0; k < 16; ++k) {
                const float mid = (lo + hi) / 2;
                (above(mid) <= 0 ? hi : lo) = mid;
            }
            if (!open(hi)) {
                return hi;
            }
        }
        before = at;
    }
    return std::nullopt;
}

std::optional<BuyHand::FloorPoint> BuyHand::floorPoint(const ts2::scene::Scene& scene, std::span<const std::uint8_t> shown,
                                                       const ts2::scene::Picker& picker, const std::array<float, 3>& eye,
                                                       const std::array<float, 3>& ray, int groundLevel, const ts2::content::Lot* lot,
                                                       bool poolTops) {
    // The storeys' tile grids count as floor: over a flower bed beside a foundation the point is on
    // the foundation storey's grid, where the object can't stand.
    const auto floorOrGround = [lot](const ts2::scene::Instance& instance) {
        using ts2::scene::Part;
        return instance.object == 0 && ((lot == nullptr && instance.name == "terrain") || (instance.part == Part::Floor && instance.name != "pool water") ||
                                        instance.part == Part::UpperGrid || instance.part == Part::ActiveGrid);
    };
    const auto hit = picker.pickAmong(scene, shown, eye, ray, floorOrGround);
    const auto ground = lot != nullptr ? groundHit(scene, *lot, eye, ray, poolTops) : std::nullopt;
    if (!hit && !ground) {
        return std::nullopt;
    }
    const bool onGround = ground && (!hit || *ground < hit->distance);
    const float distance = onGround ? *ground : hit->distance;
    const std::array<float, 3> at{eye[0] + ray[0] * distance, eye[1] + ray[1] * distance, eye[2] + ray[2] * distance};
    return FloorPoint{at, onGround || scene.instances[hit->instance].name == "terrain" ? 1 : scene.instances[hit->instance].level - groundLevel + 1};
}

void BuyHand::setBad(LotLife& lot, std::optional<ts2::sim::LotSimulation::PlaceRefusal> refusal) {
    const bool bad = refusal.has_value();
    refusal_ = refusal;
    bad_ = bad;
    lot.setHandRefused(bad ? carried_ : 0);
    lot.setHandMarker(carried_, !bad);
}

LotLife::HandSpot BuyHand::spotAt(LotLife& lot, const FloorPoint& at, std::int16_t facing, LotLife::HandSnap snap) const {
    auto spot = lot.handSpotAt(at.point, at.storey, facing, snap);
    spot.facing = facing;
    if (lotPlan_.pull) {
        lotPlan_.pull(carried_, spot);
    }
    return spot;
}

std::optional<std::int16_t> BuyHand::roadFacing() const {
    return lotPlan_.facing ? lotPlan_.facing(carried_) : std::nullopt;
}

void BuyHand::dropPlan() {
    if (std::exchange(planned_, false)) {
        lotPlan_.drop();
    }
}

void BuyHand::release(LotLife& lot) {
    dropPlan();
    chimney_.release(lot);
    markSharing(lot, false);
    setBad(lot, std::nullopt);
    lot.setHandMarker(0, true);
    carried_ = 0;
    buying_ = 0;
    from_.reset();
    lifted_ = 0;
    liftedShaft_.reset();
    liftedDecks_.reset();
    stashed_ = false;
    takingOut_ = false;
    careerOwner_ = 0;
    lastSpot_.reset();
    point_.reset();
    inWorld_ = false;
    lot.handForgetSlot();
}

void BuyHand::retest(LotLife& lot, std::int16_t facing, bool turnToWalls) {
    if (const auto road = roadFacing()) {
        facing = *road;
        turnToWalls = false;
    }
    // A new catalog object stands off the lot until the mouse first moves over it.
    auto spot = point_ ? std::optional{spotAt(lot, *point_, facing, snapping(lot))} : lot.handSpotOf(carried_);
    if (!spot) {
        return;
    }
    spot->facing = facing;
    chimney_.drop(lot);
    // A quarter turn at a time. When no facing fits, the item's other version (a door's diagonal one
    // over a diagonal wall, or its straight one again) tries the same facings and takes the hand's
    // place if one fits. A lifted object waits aside where it stood while its other version is held.
    if (turnToWalls && lot.handTurnsToWalls(carried_)) {
        constexpr std::int16_t kQuarter = 2, kFacings = 8;
        const auto firstFit = [&](std::uint32_t object) -> std::optional<LotLife::HandSpot> {
            auto tried = *spot;
            for (int i = 0; i < kFacings / kQuarter; ++i, tried.facing = static_cast<std::int16_t>((tried.facing + kQuarter) % kFacings)) {
                if (lot.handFits(object, tried)) {
                    return tried;
                }
            }
            return std::nullopt;
        };
        auto fit = firstFit(carried_);
        if (!fit && lifted_ != 0) {
            const std::uint32_t standIn = carried_;
            if (lot.handKeep(standIn, 0) && lot.handRestore(lifted_, 0)) {
                if ((fit = firstFit(lifted_))) {
                    (void)lot.handRestore(standIn, 0);
                    lot.handDrop(standIn);
                    carried_ = std::exchange(lifted_, 0);
                } else {
                    (void)lot.handKeep(lifted_, 0);
                    (void)lot.handRestore(standIn, 0);
                }
            }
        } else if (!fit && buying_ != 0) {
            const auto other = lot.otherVersion(buying_);
            if (const auto made = other ? lot.handCreate(*other) : std::nullopt) {
                lot.keepWholesaleCost(*made);
                lot.handRecolour(*made, colours_);
                lot.handShareWall(*made, sharesWall_);
                // The copy held, one tile back, mustn't stand in the other version's way.
                const bool aside = lot.handKeep(carried_, 0);
                fit = firstFit(*made);
                if (aside) {
                    (void)lot.handRestore(carried_, 0);
                }
                if (fit) {
                    lot.handDrop(carried_);
                    carried_ = *made;
                    buying_ = *other;
                } else {
                    lot.handDrop(*made);
                }
            }
        } else if (!fit && from_) {
            const auto sale = lot.handSale(carried_);
            const auto other = sale ? lot.otherVersion(sale->guid) : std::nullopt;
            if (const auto made = other ? lot.handCreate(*other) : std::nullopt) {
                // The copy wears the lifted object's colours.
                lot.handRecolour(*made, lot.eyedropColours(carried_));
                lot.handShareWall(*made, sharesWall_);
                lot.handMove(carried_, *from_);
                if (lot.handKeep(carried_, 0)) {
                    if ((fit = firstFit(*made))) {
                        lifted_ = std::exchange(carried_, *made);
                    } else {
                        (void)lot.handRestore(carried_, 0);
                        lot.handDrop(*made);
                    }
                } else {
                    lot.handDrop(*made);
                }
            }
        }
        if (fit) {
            spot = fit;
            facing = fit->facing;
        }
    }
    place(lot, *spot, point_ ? spotAt(lot, *point_, facing, LotLife::HandSnap::None) : *spot);
}

// The game runs this for every test: Pickup as the object leaves its spot, User Placement before the
// test and after the put for an object that asks for it (see handUserPlacementWhileCarried), and the
// put's own Placement and User Placement. A refused spot runs Placement and Pickup once more.
void BuyHand::place(LotLife& lot, const LotLife::HandSpot& spot, const LotLife::HandSpot& shown) {
    chimney_.drop(lot);
    if (inWorld_) {
        lot.handLeave(carried_, false);
        inWorld_ = false;
    }
    if (lot.limitsRefuse(carried_, spot)) {
        dropPlan();
        lot.handLeave(carried_, true);
        lot.handMove(carried_, shown);
        setBad(lot, ts2::sim::LotSimulation::PlaceRefusal{});
        return;
    }
    if (lotPlan_.show) {
        planned_ = lotPlan_.show(carried_, spot);
    }
    // A fence post comes before a slot or the floor.
    if (const auto post = lot.handFencePostSpot(carried_, shown)) {
        lot.handPut(carried_, *post);
        inWorld_ = true;
        setBad(lot, std::nullopt);
        return;
    }
    // A container slot on the tile comes before the floor.
    if (const auto slot = lot.handSlotAt(carried_, spot)) {
        lot.handPut(carried_, *slot);
        inWorld_ = true;
        setBad(lot, std::nullopt);
        return;
    }
    const bool whileCarried = lot.handUserPlacementWhileCarried(carried_);
    if (whileCarried) {
        // A refused object is only drawn at its last spot. A garage door's script would judge that spot
        // for its driveway instead of letting the new one be tried.
        lot.handLeaveLot(carried_);
        lot.handUserPlacement(carried_);
    }
    auto refusal = lot.handPlaceRefusal(carried_, spot);
    if (!refusal) {
        lot.handPut(carried_, spot);
        inWorld_ = true;
        if (whileCarried) {
            lot.handUserPlacement(carried_);
            refusal = lot.handPlaceRefusal(carried_, spot);
        }
    }
    // Which message the original shows for a chimney that doesn't fit is not known yet, so there is none.
    if (!refusal && !chimney_.show(lot, spot)) {
        refusal = ts2::sim::LotSimulation::PlaceRefusal{};
    }
    if (refusal) {
        if (planned_) {
            lotPlan_.refused();
        }
        lot.handLeave(carried_, true);
        inWorld_ = false;
        lot.handMove(carried_, shown);
    }
    setBad(lot, refusal);
}

// A new object of the catalog item for the hand, at `at`, or off the lot until the mouse moves over
// it when none.
void BuyHand::takeNew(LotLife& lot, std::optional<LotLife::HandSpot> at) {
    const std::uint32_t guid = buying_;
    const auto made = lot.handCreate(guid);
    release(lot);
    if (!made) {
        return;
    }
    carried_ = *made;
    buying_ = guid;
    lot.keepWholesaleCost(carried_);
    lot.handUserPickup(carried_);
    lot.handRecolour(carried_, colours_);
    lot.handShareWall(carried_, sharesWall_);
    // It stands at no spot until its first test.
    lot.handSettle(carried_);
    chimney_.hold(lot, carried_);
    if (at) {
        // The last one may fill the slot at that spot, so this one looks for its own.
        at->container = 0;
        at->slot = -1;
        lastSpot_ = std::array<float, 3>{at->x, at->y, static_cast<float>(at->storey)};
        place(lot, *at, *at);
    } else {
        setBad(lot, std::nullopt);
    }
}

// The game checks the price against the funds as the item is put down, and refuses it when they
// don't cover it.
BuyHand::Paid BuyHand::click(LotLife& lot, std::uint32_t object) {
    if (carried_ != 0) {
        const auto to = lot.handSpotOf(carried_);
        // A refusal without a code has no message and no sound.
        if (bad_ && refusal_ && refusal_->code != 0) {
            return {Paid::What::Refused, 0, refusal_->code, carried_, refusal_};
        }
        if (bad_ || !to) {
            return {};
        }
        if (!chimney_.settle(lot, *to)) {
            return {};
        }
        const std::int32_t chimneyCost = chimney_.cost(lot);
        const std::size_t before = undo_.size();
        const std::uint32_t sound = lot.handPutDownSound(carried_);
        if (buying_ != 0) {
            const std::int32_t price = lot.handPurchasePrice(carried_), cost = price + chimneyCost;
            if (!lot.canPay(cost)) {
                chimney_.unsettle(lot);
                return {Paid::What::CantAfford, cost};
            }
            Change purchase{Change::Kind::Purchase, carried_, *to, *to, price};
            if (careerOwner_ != 0) {
                purchase.owner = careerOwner_;
                purchase.career = buying_;
                if (careerUsed_) {
                    careerUsed_(buying_, careerOwner_, true);
                }
            }
            recordHeld(purchase, true);
            recordChimney(chimney_.keep(), chimneyCost);
            groupSince(before);
            lot.handPay(cost);
            lot.handComeAndSee(carried_, *to, false);
            lot.stockWholesale(carried_);
            // Build mode, Shift held in Buy mode, or the item itself (chairs, for one) gives the hand
            // another to place.
            if (lot.handRepeats(carried_, buying_, inBuild_ || ts2::platform::keyHeld(ts2::platform::Key::Shift))) {
                takeNew(lot, to);
            } else {
                release(lot);
            }
            return {Paid::What::Bought, cost, 0, 0, std::nullopt, sound};
        }
        if (takingOut_) {
            const std::uint32_t placed = carried_;
            Change change{dropOnCancel_ ? Change::Kind::Reward : Change::Kind::TakeOut, placed, *to, *to, 0};
            change.owner = owner_;
            recordHeld(change, true);
            if (takenOut_) {
                takenOut_(placed, owner_, dropOnCancel_, true);
            }
            release(lot);
            return {Paid::What::Placed, 0, 0, 0, std::nullopt, sound, placed};
        }
        if (from_ && lifted_ != 0) {
            Change swap{Change::Kind::Swap, carried_, *from_, *to, 0};
            swap.replaced = lifted_;
            recordHeld(swap, true);
        } else if (from_) {
            if (!lot.canPay(chimneyCost)) {
                chimney_.unsettle(lot);
                return {Paid::What::CantAfford, chimneyCost};
            }
            recordHeld({Change::Kind::Move, carried_, *from_, *to, 0}, true);
            recordChimney(chimney_.keep(), chimneyCost);
            groupSince(before);
            lot.handPay(chimneyCost);
        }
        release(lot);
        return {Paid::What::PutDown, 0, 0, 0, std::nullopt, sound};
    }
    if (object == 0) {
        return {};
    }
    object = lot.firesideOf(object);
    if (const auto refusal = lot.handRefusal(object)) {
        return refusal->code != 0 ? Paid{Paid::What::Refused, 0, refusal->code, refusal->at} : Paid{};
    }
    if (constexpr int kCantMove = 0x26; chimney_.wouldStrand(lot, object)) {
        return {Paid::What::Refused, 0, kCantMove, lot.handLead(object)};
    }
    carried_ = lot.handLead(object);
    lot.handShareWall(carried_, sharesWall_);
    lot.handUserPickup(carried_);
    inWorld_ = true;
    from_ = lot.handSpotOf(carried_);
    lastSpot_.reset();
    liftedShaft_ = shaft_ ? shaft_(carried_, false) : std::nullopt;
    liftedDecks_ = decks_ ? decks_(carried_, false) : std::nullopt;
    chimney_.lift(lot, carried_);
    setBad(lot, std::nullopt);
    return {Paid::What::Lifted};
}

void BuyHand::buy(LotLife& lot, std::uint32_t guid, std::vector<ts2::content::RecolourChoice> colours) {
    cancel(lot);
    buying_ = guid;
    colours_ = std::move(colours);
    takeNew(lot, std::nullopt);
}

void BuyHand::buyCareer(LotLife& lot, std::uint32_t guid, std::int16_t owner) {
    buy(lot, guid);
    careerOwner_ = owner;
}

void BuyHand::takeOut(LotLife& lot, std::uint32_t object, bool reward, std::int16_t owner) {
    cancel(lot);
    carried_ = object;
    takingOut_ = true;
    dropOnCancel_ = reward;
    owner_ = owner;
    setBad(lot, std::nullopt);
}

std::uint32_t BuyHand::putAway(LotLife& lot) {
    if (carried_ == 0 || buying_ != 0) {
        return 0;
    }
    unswap(lot);
    if (inWorld_) {
        lot.handLeave(carried_, true);
    }
    if (const auto at = lot.handSpotOf(carried_)) {
        lot.handMove(carried_, LotLife::HandSpot{-1, -1, at->storey, at->facing});
    }
    chimney_.leaveStanding(lot);
    const std::uint32_t object = carried_;
    release(lot);
    return object;
}

void BuyHand::recolour(LotLife& lot, std::vector<ts2::content::RecolourChoice> colours) {
    if (buying_ == 0 || carried_ == 0) {
        return;
    }
    colours_ = std::move(colours);
    const auto at = lot.handSpotOf(carried_);
    const std::int16_t careerOwner = careerOwner_;
    lot.handUserDelete(carried_);
    lot.handDrop(carried_);
    takeNew(lot, at);
    careerOwner_ = carried_ != 0 ? careerOwner : std::int16_t{0};
}

void BuyHand::cancel(LotLife& lot) {
    if (carried_ == 0) {
        release(lot);
        return;
    }
    dropPlan();
    chimney_.drop(lot);
    unswap(lot);
    if (buying_ != 0 || (takingOut_ && dropOnCancel_)) {
        // The hand lets the item go, then the delete takes it from its spot, each running Placement
        // and Pickup.
        lot.handLeave(carried_, true);
        lot.handLeave(carried_, true);
        lot.handUserDelete(carried_);
        lot.handDrop(carried_);
    } else if (takingOut_) {
        if (inWorld_) {
            lot.handLeave(carried_, true);
        }
        if (const auto at = lot.handSpotOf(carried_)) {
            lot.handMove(carried_, LotLife::HandSpot{-1, -1, at->storey, at->facing});
        }
    } else if (from_) {
        if (inWorld_) {
            lot.handLeave(carried_, false);
        }
        lot.handPut(carried_, *from_);
        chimney_.putBack(lot);
        if (liftedShaft_ && walls_) {
            walls_(*liftedShaft_, false);
        }
        if (liftedDecks_ && toggleDecks_) {
            toggleDecks_(*liftedDecks_, false);
        }
    }
    release(lot);
}

void BuyHand::stash(LotLife& lot, bool down) {
    if (down && !stashed_ && carried_ != 0 && buying_ != 0 && lot.isDoorOrWindow(buying_)) {
        const std::uint32_t guid = buying_;
        const auto at = lot.handSpotOf(carried_);
        lot.handUserDelete(carried_);
        lot.handDrop(carried_);
        release(lot);
        buying_ = guid;
        stashed_ = true;
        stashedAt_ = at;
    } else if (!down && stashed_) {
        stashed_ = false;
        takeNew(lot, stashedAt_);
    }
}

void BuyHand::unswap(LotLife& lot) {
    if (lifted_ != 0 && lot.handRestore(lifted_, 0)) {
        lot.handDrop(carried_);
        carried_ = std::exchange(lifted_, 0);
    }
}

BuyHand::Sold BuyHand::sell(LotLife& lot) {
    if (carried_ == 0) {
        return {};
    }
    // A catalog item not bought yet is only dropped.
    if (buying_ != 0) {
        cancel(lot);
        return {};
    }
    if (const int code = lot.handDeleteRefusal(carried_); code != 0) {
        return {false, 0, code, carried_};
    }
    dropPlan();
    chimney_.drop(lot);
    unswap(lot);
    const auto to = lot.handSpotOf(carried_);
    if (from_) {
        lot.handComeAndSee(carried_, *from_, true);
    }
    lot.handUserDelete(carried_);
    const auto sold = lot.handSell(carried_);
    if (!sold) {
        return {};
    }
    changedLot_ = true;
    std::int32_t money = *sold;
    if (takingOut_ && !dropOnCancel_) {
        // An inventory item sold before it was put down leaves the inventory too, and undo puts it
        // back in the inventory, as in the game.
        if (takenOut_) {
            takenOut_(carried_, owner_, false, true);
        }
        Change change{Change::Kind::TakeOutSale, carried_};
        change.money = *sold;
        change.owner = owner_;
        record(change);
    } else if (from_ && to) {
        const std::size_t before = undo_.size();
        const std::int32_t cost = chimney_.cost(lot);
        recordChimney(chimney_.sell(lot), cost);
        recordHeld({Change::Kind::Sale, carried_, *from_, *to, *sold}, false);
        groupSince(before);
        lot.handPay(cost);
        money -= cost;
    }
    release(lot);
    return {true, money};
}

// The object leaves its spot and its tiles and then its User Delete runs, as before the game
// deletes an object.
void BuyHand::deleteOffTiles(LotLife& lot, std::uint32_t object) {
    lot.handLeave(object, true);
    if (const auto at = lot.handSpotOf(object)) {
        lot.handMove(object, LotLife::HandSpot{-1, -1, at->storey, at->facing});
    }
    lot.handUserDelete(object);
}

void BuyHand::Smashing::refuse(int code, std::uint32_t object) {
    if (code != 0 && (refusal == 0 || code < refusal)) {
        refusal = code;
        refusedAt = object;
    }
}

// A multi-tile object loses its contents first, and only its last part's list can stop the smash.
// A single-tile one loses them only when it can't be deleted with them, and is then tested again.
BuyHand::Cleared BuyHand::clearForSmash(LotLife& lot, std::uint32_t lead, Smashing& smashing, int depth) {
    constexpr int kDepthLimit = 8;  // slots inside slots, against a broken save
    if (depth > kDepthLimit || !smashing.seen.insert(lead).second) {
        return Cleared::Refused;
    }
    const auto deletable = [&] {
        const int code = lot.deleteRefusal(lead);
        smashing.refuse(code, lead);
        return code == 0;
    };
    const auto parts = lot.partContents(lead);
    const bool multiTile = parts.size() > 1;
    if (!multiTile && deletable()) {
        return Cleared::Goes;
    }
    bool cleared = true;
    for (const auto& contents : parts) {
        cleared = smashContents(lot, contents, smashing, depth + 1);
    }
    if (!multiTile && lot.staysWhenSmashed(lead)) {
        return Cleared::Stays;
    }
    return cleared && (deletable() || lot.smashedAnyway(lead)) ? Cleared::Goes : Cleared::Refused;
}

bool BuyHand::smashContents(LotLife& lot, const std::vector<std::uint32_t>& contents, Smashing& smashing, int depth) {
    return std::ranges::all_of(contents, [&](std::uint32_t inside) {
        // A script of an object sold before may have deleted it.
        if (!lot.handHas(inside)) {
            return true;
        }
        const std::uint32_t lead = lot.handLead(inside);
        const std::size_t before = smashing.changes.size();
        const Cleared cleared = clearForSmash(lot, lead, smashing, depth);
        if (cleared == Cleared::Goes) {
            takeSmashed(lot, lead, smashing);
        } else if (cleared == Cleared::Refused) {
            // An object that can't go keeps what was in its slots, even when the smash goes on.
            putBackSmashed(lot, smashing, before);
        }
        return cleared != Cleared::Refused;
    });
}

// As in the game, User Pickup runs, the object leaves its tiles, then User Delete runs, so a connecting
// column's neighbours find it gone.
void BuyHand::takeSmashed(LotLife& lot, std::uint32_t lead, Smashing& smashing) {
    const auto at = lot.handSpotOf(lead);
    if (!at) {
        return;
    }
    if (const auto shaft = shaft_ ? shaft_(lead, false) : std::nullopt) {
        Change walls;
        walls.kind = Change::Kind::Walls;
        walls.object = *shaft;
        smashing.changes.push_back(std::move(walls));
    }
    lot.handUserPickup(lead);
    deleteOffTiles(lot, lead);
    if (const auto sold = lot.handSell(lead)) {
        smashing.changes.push_back({Change::Kind::Sale, lead, *at, *at, *sold});
        smashing.money += *sold;
    }
}

void BuyHand::putBackSmashed(LotLife& lot, Smashing& smashing, std::size_t count) {
    while (smashing.changes.size() > count) {
        const Change change = std::move(smashing.changes.back());
        smashing.changes.pop_back();
        smashing.money -= change.money;
        (void)undoChange(lot, change);
    }
}

void BuyHand::recordSmash(const Smashing& smashing) {
    const std::size_t before = undo_.size();
    for (const Change& change : smashing.changes) {
        record(change);
    }
    groupSince(before);
}

BuyHand::Sold BuyHand::smash(LotLife& lot, std::span<const std::uint32_t> objects) {
    if (carried_ != 0) {
        return {};
    }
    Smashing smashing;
    std::vector<std::uint32_t> going;
    const bool cleared = std::ranges::all_of(objects, [&](std::uint32_t object) {
        const std::uint32_t lead = lot.handLead(object);
        if (!lot.moveObjects() && lot.simInSlots(lead)) {
            smashing.refuse(ts2::sim::kCantDelete, lead);
            return false;
        }
        const Cleared result = clearForSmash(lot, lead, smashing, 0);
        if (result == Cleared::Goes) {
            going.push_back(lead);
        }
        return result != Cleared::Refused;
    });
    if (!cleared) {
        putBackSmashed(lot, smashing, 0);
        return {false, 0, smashing.refusal, smashing.refusedAt};
    }
    for (const std::uint32_t lead : going) {
        if (const auto at = lot.handSpotOf(lead)) {
            lot.handComeAndSee(lead, *at, true);
        }
        takeSmashed(lot, lead, smashing);
    }
    recordSmash(smashing);
    return {!smashing.changes.empty(), smashing.money};
}

std::optional<std::int32_t> BuyHand::smashAll(LotLife& lot, std::span<const std::uint32_t> objects) {
    if (carried_ != 0) {
        return std::nullopt;
    }
    Smashing smashing;
    for (const std::uint32_t object : objects) {
        const std::uint32_t lead = lot.handLead(object);
        if (const auto at = lot.handSpotOf(lead)) {
            lot.handComeAndSee(lead, *at, true);
            takeSmashed(lot, lead, smashing);
        }
    }
    recordSmash(smashing);
    return smashing.changes.empty() ? std::nullopt : std::optional(smashing.money);
}

void BuyHand::plant(LotLife& lot, std::uint32_t guid, std::span<const LotLife::HandSpot> spots) {
    const std::size_t before = undo_.size();
    for (const auto& spot : spots) {
        const auto made = lot.handCreate(guid);
        if (!made) {
            break;
        }
        lot.keepWholesaleCost(*made);
        lot.handUserPickup(*made);
        lot.handSettle(*made);
        const std::int32_t cost = lot.handPurchasePrice(*made);
        if (lot.handPlaceRefusal(*made, spot) || !lot.canPay(cost)) {
            lot.handDrop(*made);
            continue;
        }
        lot.handPut(*made, spot);
        record({Change::Kind::Purchase, *made, spot, spot, cost});
        lot.handPay(cost);
        lot.handComeAndSee(*made, spot, false);
    }
    groupSince(before);
}

void BuyHand::recordRecolour(std::uint32_t object, std::vector<ts2::content::RecolourChoice> before,
                             std::vector<ts2::content::RecolourChoice> after, std::int32_t cost) {
    Change change;
    change.kind = Change::Kind::Recolour;
    change.object = object;
    change.money = cost;
    change.before = std::move(before);
    change.after = std::move(after);
    record(change);
}

void BuyHand::recordWalls(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Walls, id, cost); }
void BuyHand::recordFloors(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Floors, id, cost); }
void BuyHand::recordPlatform(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Platform, id, cost); }
void BuyHand::recordRoofs(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Roofs, id, cost); }
void BuyHand::recordAwnings(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Awnings, id, cost); }
void BuyHand::recordPaint(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Paint, id, cost); }
void BuyHand::recordStairs(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Stairs, id, cost); }
void BuyHand::recordTerrain(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Terrain, id, cost); }
void BuyHand::recordRailings(std::uint32_t id, std::int32_t cost) { recordById(Change::Kind::Railings, id, cost); }

void BuyHand::recordById(Change::Kind kind, std::uint32_t id, std::int32_t cost) {
    Change change;
    change.kind = kind;
    change.object = id;
    change.money = cost;
    record(change);
}

const std::function<void(std::uint32_t, bool)>& BuyHand::toggleOf(Change::Kind kind) const {
    static const std::function<void(std::uint32_t, bool)> kNone;
    switch (kind) {
    case Change::Kind::Walls: return walls_;
    case Change::Kind::Floors: return floors_;
    case Change::Kind::Platform: return platforms_;
    case Change::Kind::Roofs: return roofs_;
    case Change::Kind::Awnings: return awnings_;
    case Change::Kind::Paint: return paint_;
    case Change::Kind::Stairs: return stairs_;
    case Change::Kind::Terrain: return terrain_;
    case Change::Kind::Railings: return railings_;
    case Change::Kind::Decks: return toggleDecks_;
    default: return kNone;
    }
}

void BuyHand::record(const Change& change) {
    undo_.push_back(change);
    redo_.clear();
    changedLot_ = true;
}

void BuyHand::recordHeld(const Change& change, bool stands) {
    const std::size_t before = undo_.size();
    if (liftedShaft_) {
        recordWalls(*liftedShaft_, 0);
        liftedShaft_.reset();
    }
    if (liftedDecks_) {
        recordById(Change::Kind::Decks, *liftedDecks_, 0);
        liftedDecks_.reset();
    }
    if (std::exchange(planned_, false)) {
        recordWalls(lotPlan_.keep(), 0);
    }
    record(change);
    if (const auto built = stands && shaft_ ? shaft_(change.object, true) : std::nullopt) {
        recordWalls(*built, 0);
    }
    if (const auto laid = stands && decks_ ? decks_(change.object, true) : std::nullopt) {
        recordById(Change::Kind::Decks, *laid, 0);
    }
    groupSince(before);
}

void BuyHand::recordChimney(std::optional<ChimneyHand::Change> chimney, std::int32_t cost) {
    if (!chimney) {
        return;
    }
    Change change;
    change.kind = Change::Kind::Chimney;
    change.money = cost;
    change.chimney = std::move(*chimney);
    record(change);
}

void BuyHand::groupSince(std::size_t count) {
    if (undo_.size() < count + 2) {
        return;
    }
    const auto from = undo_.begin() + static_cast<std::ptrdiff_t>(count);
    Change group;
    group.kind = Change::Kind::Group;
    group.changes.assign(std::make_move_iterator(from), std::make_move_iterator(undo_.end()));
    undo_.erase(from, undo_.end());
    undo_.push_back(std::move(group));
}

bool BuyHand::undo(LotLife& lot) {
    if (carried_ != 0 || undo_.empty()) {
        return false;
    }
    const Change change = undo_.back();
    undo_.pop_back();
    // A change that can't be taken back ends the history, as in the game.
    if (!undoChange(lot, change)) {
        undo_.clear();
        return false;
    }
    redo_.push_back(change);
    return true;
}

bool BuyHand::undoChange(LotLife& lot, const Change& change) {
    bool done = true;
    switch (change.kind) {
    case Change::Kind::Group:
        return std::all_of(change.changes.rbegin(), change.changes.rend(), [&](const Change& c) { return undoChange(lot, c); });
    case Change::Kind::Move:
        // An object no longer on the lot, as one put in a Sim's inventory since, can't be moved back.
        done = lot.handSpotOf(change.object).has_value();
        if (done) {
            lot.handPut(change.object, change.from);
        }
        break;
    case Change::Kind::TakeOut:
        // The item goes out of the world again and back into the inventory, as the game moves an
        // object back to where it came from.
        if (const auto at = lot.handSpotOf(change.object)) {
            lot.handLeave(change.object, true);
            lot.handMove(change.object, LotLife::HandSpot{-1, -1, at->storey, at->facing});
        }
        if (takenOut_) {
            takenOut_(change.object, change.owner, false, false);
        }
        break;
    case Change::Kind::Reward:
        // As an undone purchase, with the points given back instead of money. They are counted from
        // the reward's value while it is still on the lot.
        done = lot.handHas(change.object);
        if (done) {
            if (takenOut_) {
                takenOut_(change.object, change.owner, true, false);
            }
            deleteOffTiles(lot, change.object);
            done = lot.handKeep(change.object, 0);
        }
        break;
    case Change::Kind::Sale:
        // The game settles the object as it comes back, then puts it at its spot, so connecting
        // columns join their neighbours again.
        done = lot.handRestore(change.object, -change.money);
        if (done) {
            lot.handSettle(change.object);
            lot.handPut(change.object, change.from);
        }
        break;
    case Change::Kind::TakeOutSale:
        // The money goes back and the item is in the inventory again, its object out of the world.
        done = lot.handRestore(change.object, -change.money);
        if (done) {
            lot.handLeave(change.object, true);
            if (const auto at = lot.handSpotOf(change.object)) {
                lot.handMove(change.object, LotLife::HandSpot{-1, -1, at->storey, at->facing});
            }
            if (takenOut_) {
                takenOut_(change.object, change.owner, false, false);
            }
        }
        break;
    case Change::Kind::Purchase:
        deleteOffTiles(lot, change.object);
        done = lot.handKeep(change.object, change.money);
        if (done && change.career != 0 && careerUsed_) {
            careerUsed_(change.career, change.owner, false);
        }
        break;
    case Change::Kind::Swap: done = lot.handKeep(change.object, 0) && lot.handRestore(change.replaced, 0); break;
    case Change::Kind::Chimney:
        done = ChimneyHand::undo(lot, change.chimney);
        if (done) {
            lot.handPay(-change.money);
        }
        break;
    case Change::Kind::Recolour:
        lot.handRecolour(change.object, change.before);
        lot.handPay(-change.money);
        break;
    case Change::Kind::Walls:
    case Change::Kind::Floors:
    case Change::Kind::Platform:
    case Change::Kind::Roofs:
    case Change::Kind::Awnings:
    case Change::Kind::Paint:
    case Change::Kind::Stairs:
    case Change::Kind::Terrain:
    case Change::Kind::Railings:
    case Change::Kind::Decks:
        if (const auto& toggle = toggleOf(change.kind)) {
            toggle(change.object, false);
        }
        lot.handPay(-change.money);
        break;
    }
    return done;
}

bool BuyHand::redo(LotLife& lot) {
    if (carried_ != 0 || redo_.empty()) {
        return false;
    }
    const Change change = redo_.back();
    redo_.pop_back();
    if (!redoChange(lot, change)) {
        redo_.clear();
        return false;
    }
    undo_.push_back(change);
    return true;
}

bool BuyHand::redoChange(LotLife& lot, const Change& change) {
    bool done = true;
    switch (change.kind) {
    case Change::Kind::Group: return std::ranges::all_of(change.changes, [&](const Change& c) { return redoChange(lot, c); });
    case Change::Kind::Move:
        done = lot.handSpotOf(change.object).has_value();
        if (done) {
            lot.handPut(change.object, change.to);
        }
        break;
    case Change::Kind::TakeOut:
        done = lot.handHas(change.object);
        if (done) {
            lot.handPut(change.object, change.to);
            if (takenOut_) {
                takenOut_(change.object, change.owner, false, true);
            }
        }
        break;
    case Change::Kind::Reward:
        done = lot.handRestore(change.object, 0);
        if (done) {
            lot.handSettle(change.object);
            lot.handPut(change.object, change.to);
            if (takenOut_) {
                takenOut_(change.object, change.owner, true, true);
            }
        }
        break;
    case Change::Kind::Sale:
        // The game takes the object off its tiles and runs its User Delete before taking it away again.
        lot.handMove(change.object, change.to);
        deleteOffTiles(lot, change.object);
        done = lot.handSell(change.object).has_value();
        break;
    case Change::Kind::TakeOutSale:
        done = lot.handSell(change.object).has_value();
        if (done && takenOut_) {
            takenOut_(change.object, change.owner, false, true);
        }
        break;
    case Change::Kind::Purchase:
        done = lot.handRestore(change.object, -change.money);
        if (done) {
            lot.handSettle(change.object);
            lot.handPut(change.object, change.to);
            if (change.career != 0 && careerUsed_) {
                careerUsed_(change.career, change.owner, true);
            }
        }
        break;
    case Change::Kind::Swap: done = lot.handKeep(change.replaced, 0) && lot.handRestore(change.object, 0); break;
    case Change::Kind::Chimney:
        done = ChimneyHand::redo(lot, change.chimney);
        if (done) {
            lot.handPay(change.money);
        }
        break;
    case Change::Kind::Recolour:
        lot.handRecolour(change.object, change.after);
        lot.handPay(change.money);
        break;
    case Change::Kind::Walls:
    case Change::Kind::Floors:
    case Change::Kind::Platform:
    case Change::Kind::Roofs:
    case Change::Kind::Awnings:
    case Change::Kind::Paint:
    case Change::Kind::Stairs:
    case Change::Kind::Terrain:
    case Change::Kind::Railings:
    case Change::Kind::Decks:
        if (const auto& toggle = toggleOf(change.kind)) {
            toggle(change.object, true);
        }
        lot.handPay(change.money);
        break;
    }
    return done;
}

void BuyHand::clearHistory(LotLife& lot) {
    undo_.clear();
    redo_.clear();
    lot.handFinishSales(chimney_.aside());
}

void BuyHand::moved(LotLife& lot, const FloorPoint& at) {
    if (carried_ == 0) {
        return;
    }
    point_ = at;
    const auto road = roadFacing();
    const std::int16_t facing = road.value_or(lot.handFacing(carried_));
    const LotLife::HandSpot spot = spotAt(lot, at, facing, snapping(lot));
    const LotLife::HandSpot raw = spotAt(lot, at, facing, LotLife::HandSnap::None);
    // The object is tested again only when its snapped spot changes. An object that stands on fence
    // posts snaps to the nearest tile corner.
    std::array<float, 3> key{spot.x, spot.y, static_cast<float>(spot.storey)};
    if (lot.handStandsOnPosts(carried_)) {
        key = {std::floor(raw.x + 0.5f), std::floor(raw.y + 0.5f), static_cast<float>(raw.storey)};
    }
    if (lastSpot_ == key) {
        if (bad_) {
            lot.handMove(carried_, raw);
        }
        return;
    }
    lastSpot_ = key;
    if (!road && lot.handTurnsToWalls(carried_)) {
        retest(lot, facing, true);
        // The spot's own floor plan is laid now, so another facing may fit.
        if (bad_ && planned_) {
            retest(lot, facing, true);
        }
    } else {
        // Connecting columns join their neighbours as they are carried, in the put's User Placement.
        place(lot, spot, raw);
    }
    if (!bad_ && doorSoundSpot_ != key && lot.handHoldsDoorOrWindow(carried_)) {
        constexpr std::uint32_t kDoorFits = 0xFF3F944B;  // a sound id, leakcheck: ok
        doorSoundSpot_ = key;
        sound_ = kDoorFits;
    }
}

void BuyHand::nextSlot(LotLife& lot) {
    if (carried_ == 0 || !point_) {
        return;
    }
    lot.handNextSlot();
    lastSpot_.reset();
    moved(lot, *point_);
}

void BuyHand::setSnap(LotLife& lot, Snap snap) {
    if (snap == snap_) {
        return;
    }
    snap_ = snap;
    if (carried_ != 0 && point_) {
        moved(lot, *point_);
    }
}

void BuyHand::shareWall(LotLife& lot, bool share) {
    if (carried_ == 0) {
        share = false;
    }
    if (share == sharesWall_) {
        return;
    }
    sharesWall_ = share;
    markSharing(lot, share);
    if (carried_ != 0 && point_) {
        lastSpot_.reset();
        moved(lot, *point_);
    }
}

void BuyHand::markSharing(LotLife& lot, bool share) {
    for (const std::uint32_t object : {carried_, lifted_}) {
        if (object != 0) {
            lot.handShareWall(object, share);
        }
    }
}

LotLife::HandSnap BuyHand::snapping(LotLife& lot) {
    if (!snap_.grid) {
        return LotLife::HandSnap::None;
    }
    return snap_.quarters && lot.handQuarterTiles(carried_) ? LotLife::HandSnap::Quarter : LotLife::HandSnap::Tile;
}

void BuyHand::face(LotLife& lot, std::int16_t facing) {
    if (carried_ != 0 && lot.handFacing(carried_) != facing) {
        retest(lot, facing, true);
    }
}

std::optional<BuyHand::DragTurn> BuyHand::dragTurn(int dx, int dy, const std::function<std::array<float, 2>(std::int16_t)>& front) {
    constexpr int kSlack = 16;
    constexpr float kPi = 3.14159265f;
    if (std::abs(dx) + std::abs(dy) <= kSlack) {
        return std::nullopt;
    }
    // Screen y goes down.
    const float v = -std::atan2(static_cast<float>(dy), static_cast<float>(dx)) * 2.0f / kPi;
    const int quarter = ((static_cast<int>(std::floor(v)) % 4) + 4) % 4;
    // The facing whose front on screen is nearest the middle of that quarter.
    const float middle = -(static_cast<float>(quarter) + 0.5f) * kPi / 2.0f;
    DragTurn best{0, quarter};
    float nearest = 10.0f;
    for (std::int16_t facing = 0; facing < 8; facing += 2) {
        const auto [fx, fy] = front(facing);
        float off = std::atan2(fy, fx) - middle;
        off = std::abs(std::remainder(off, 2.0f * kPi));
        if (off < nearest) {
            nearest = off;
            best.facing = facing;
        }
    }
    return best;
}

void BuyHand::raise(LotLife& lot, int way) {
    if (carried_ != 0) {
        lot.handRaise(carried_, way);
    }
}

void BuyHand::turn(LotLife& lot, int eighths) {
    constexpr int kFacings = 8;
    if (carried_ != 0) {
        retest(lot, static_cast<std::int16_t>(((lot.handFacing(carried_) + eighths) % kFacings + kFacings) % kFacings), true);
    }
}

} // namespace app
