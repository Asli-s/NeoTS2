#include "sim/vm_execution.hpp"
#include "sim/business_perks.hpp"
#include "sim/character_file.hpp"
#include "sim/game_sort.hpp"
#include "sim/idle_spot.hpp"
#include "sim/made_household.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/selection.hpp"
#include "sim/sim_kinds.hpp"
#include "sim/want_history.hpp"
#include "sim/want_refill.hpp"

#include "formats/propset.hpp"
#include "formats/simi.hpp"

#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace ts2::sim::vm_detail {

namespace {

// The keys of the part lists in a Sim's age data that hold a part ("listcntStd" with "lks"/"lss",
// or without it the older "listcnt" with "lk"/"ls"). Each list is keyed (category << 16) | part.
std::set<std::uint32_t> filledOutfitLists(const std::map<std::string, std::string>& age) {
    const bool newer = age.contains("listcntStd");
    const std::string count = newer ? "listcntStd" : "listcnt", key = newer ? "lks" : "lk", size = newer ? "lss" : "ls";
    // A broken file could claim billions of lists: there can't be more than it has properties.
    const std::uint32_t lists = std::min<std::uint32_t>(propset::number(age, count), static_cast<std::uint32_t>(age.size()));
    std::set<std::uint32_t> filled;
    for (std::uint32_t i = 0; i < lists; ++i) {
        if (propset::number(age, size + std::to_string(i)) != 0) {
            filled.insert(propset::number(age, key + std::to_string(i)));
        }
    }
    return filled;
}

// Whether a Sim has clothes for an outfit category: a top and a bottom, or a full body.
bool hasClothesFor(const std::set<std::uint32_t>& filled, std::uint32_t category) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    const auto has = [&](std::uint32_t part) { return filled.contains(category << 16 | part); };
    return (has(kTop) && has(kBottom)) || has(kBody);
}

// A title text with the first name put in place of its "%s", as the game formats titled names.
// The game's titles hold one "%s" at most, and some languages' hold none and stand alone. "%%" is
// a percent sign.
std::string withTitle(const std::string& title, const std::string& first) {
    std::string out;
    bool placed = false;
    for (std::size_t i = 0; i < title.size(); ++i) {
        if (title[i] == '%' && i + 1 < title.size() && (title[i + 1] == 's' || title[i + 1] == '%')) {
            if (title[i + 1] == '%') {
                out += '%';
            } else if (!placed) {
                out += first;
                placed = true;
            }
            ++i;
        } else {
            out += title[i];
        }
    }
    return out;
}

} // namespace

bool Execution::genericSimsCall(const bhav::Instruction& in) {
    const std::uint8_t call = in.operands[0];
    if (std::find(std::begin(kNoOpGenericCalls), std::end(kNoOpGenericCalls), call) !=
        std::end(kNoOpGenericCalls)) {
        return true;
    }
    if (call == kInitObjectGenericCall) {
        initObjectDefaults(me());
        return true;
    }
    if (call == kSetClockGenericCall) {
        const auto& t = thread_.temps;
        setClock(globals_, t[0], t[1], t[2], t[3], t[4], t[5]);
        return true;
    }
    if (call == kUpdateFootprintGenericCall) {
        if (world().findIncludingRemoved(stackObject()) == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        world().markFootprintChanged(stackObject());
        return true;
    }
    if (call == kShowMoneyGenericCall || call == kShowMoneyTimesGenericCall) {
        const auto& t = thread_.temps;
        const bool times = call == kShowMoneyTimesGenericCall;
        const std::int16_t over = times ? t[1] : t[2];
        if (world().findIncludingRemoved(over) != nullptr) {
            world().showMoney(over, times ? t[0] * (t[2] == 0 ? 1 : t[2]) : t[0] * 10000 + t[1]);
        }
        return true;
    }
    if (call == kHideInterfaceGenericCall) {
        world().setInterfaceHidden(thread_.temps[0] != 0);
        return true;
    }
    if (call == kNewBodyGenericCall) {
        const SimObject* sim = world().findIncludingRemoved(stackObject());
        if (sim == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        if (!sim->isPerson()) {
            throw Stop{Outcome::Error, "the stack object is not a person", std::to_string(stackObject())};
        }
        world().askNewBody(sim->id);
        return true;
    }
    if (call == kShowLotGenericCall) {
        world().askToShowLot();
        return true;
    }
    if (call == kDisableBuildBuyGenericCall) {
        world().blockBuildBuy(me().id);
        return true;
    }
    if (call == kEnableBuildBuyGenericCall) {
        world().unblockBuildBuy(me().id);
        return true;
    }
    if (call == kAbortInteractionsGenericCall) {
        // Objects queued for delete are still found.
        if (world().findIncludingRemoved(stackObject()) == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        tellSimsObjectGoes(stackObject());
        return true;
    }
    if (call == kOkToIdleHereGenericCall) {
        return okToIdleHere(world(), me(), thread_.temps[0] == 1);
    }
    if (call == kWallInFrontGenericCall) {
        const auto room = wallInFront(world(), me());
        if (!room) {
            return false;
        }
        thread_.temps[1] = static_cast<std::int16_t>(*room);
        return true;
    }
    if (call == kSetHairOverrideGenericCall) {
        return setHairOverride();
    }
    if (call == kClearHairOverrideGenericCall) {
        return clearHairOverride();
    }
    if (call == kSetFaceOverrideGenericCall) {
        return setFaceOverride();
    }
    if (call == kRecalcWantsGenericCall) {
        recalcWants();
        return true;
    }
    if (call == kAddChildGenericCall) {
        const auto* ids = world().neighbors();
        for (const std::int16_t id : {thread_.temps[0], thread_.temps[1]}) {
            if (ids == nullptr || !ids->contains(id)) {
                throw Stop{Outcome::Error, "neighbor not found", std::to_string(id)};
            }
        }
        world().setFamilyTie(thread_.temps[0], thread_.temps[1], famt::TieType::Child);
        return true;
    }
    if (call == kRemoveFamilyTieGenericCall) {
        const auto* ids = world().neighbors();
        for (const std::int16_t id : {thread_.temps[0], thread_.temps[1]}) {
            if (ids == nullptr || !ids->contains(id)) {
                throw Stop{Outcome::Error, "neighbor not found", std::to_string(id)};
            }
        }
        world().removeFamilyTie(thread_.temps[0], thread_.temps[1]);
        return true;
    }
    if (call == kRemappedNeighborIdGenericCall) {
        // The id is sign-extended, so a negative one is never found.
        const auto id = static_cast<std::uint32_t>(static_cast<std::int32_t>(thread_.temps[0]));
        std::int16_t result = -1;
        if (const auto& remap = world().neighborRemap()) {
            if (const auto it = remap->find(id); it != remap->end()) {
                result = static_cast<std::int16_t>(it->second);
            }
        }
        thread_.temps[1] = result;
        return true;
    }
    if (call == kCountCommunityLotsGenericCall) {
        thread_.temps[0] = world().communityLotCount();
        return true;
    }
    if (call == kExitLotGenericCall) {
        world().requestExitLot(static_cast<std::uint16_t>(thread_.temps[0]));
        return true;
    }
    if (call == kGoToLotGenericCall || call == kGoToLotAlsoGenericCall) {
        return goToLot(thread_.temps[1], thread_.temps[0]);
    }
    if (call == kGoHomeGenericCall) {
        return goHome(thread_.temps[0]);
    }
    if (call == kEnableTransitionsGenericCall) {
        world().enableTransitions(thread_.temps[0] != 0);
        return true;
    }
    if (call == kCopyLastNameGenericCall) {
        return copyLastName();
    }
    if (call == kZoningTypeGenericCall) {
        const auto type = world().placedLotType(thread_.temps[0]);
        thread_.temps[1] = type ? static_cast<std::int16_t>(*type) : std::int16_t{-1};
        return true;
    }
    if (call == kFitsWithFootprintGenericCall) {
        return fitsWithFootprint();
    }
    if (call == kOutfitsInformationGenericCall) {
        return outfitsInformation();
    }
    if (call == kRemoveFromFamilyGenericCall) {
        return removeFromFamily();
    }
    if (call == kUnlinkCharacterGenericCall) {
        return unlinkCharacter();
    }
    if (call == kSetSelectedSimGenericCall) {
        return setSelectedSim();
    }
    if (call == kSetIconGenericCall) {
        return setIconToStackObject();
    }
    if (call == kLotDistanceGenericCall) {
        return lotDistance();
    }
    if (call == kFamilyFundsGenericCall) {
        return familyFunds();
    }
    if (call == kNeighborFamilyShareGenericCall) {
        return neighborFamilyShare();
    }
    if (call == kLookToggleGenericCall) {
        return toggleSpecialOutfit();
    }
    if (call == kToggleVampireGenericCall) {
        return toggleVampire();
    }
    if (call >= kAddWantSlotGenericCall && call <= kReadWantSlotsGenericCall) {
        return wantSlotsCall(call);
    }
    if (call == kSetSkinGenericCall) {
        return setSkin();
    }
    if (call == kWallAdjacencyGenericCall) {
        updateWallAdjacency(world(), code_, thread_.temps[0], functionRunner(), true);
        return true;
    }
    if (call == kOverrideTreeTableGenericCall) {
        constexpr std::size_t kUseCountField = 0x3E;
        SimObject* object = world().findIncludingRemoved(thread_.temps[0]);
        if (object == nullptr) {
            throw Stop{Outcome::Error, "object not found for Generic Sims Call 0x47", std::to_string(thread_.temps[0])};
        }
        if (object->data[kUseCountField] > 0) {
            return false;
        }
        const bool changed = overrideTreeTable(code_, *object, static_cast<std::uint8_t>(thread_.temps[1]), static_cast<std::uint8_t>(thread_.temps[2]));
        if (changed) {
            treeTableChanged(*object);
        }
        return changed;
    }
    if (call == kPauseAlongRouteGenericCall) {
        return pauseAlongRoute();
    }
    if (call == kGiveBeachJewelryGenericCall) {
        giveBeachJewelry();
        return false;
    }
    if (call == kFailedSurgeryGenericCall) {
        return failedSurgery();
    }
    if (const auto result = familyAndClothesCall(call)) {
        return *result;
    }
    if (std::ranges::find(kMissingGenericCalls, call) != std::end(kMissingGenericCalls)) {
        throw Stop{Outcome::Unsupported, "Generic Sims Call not implemented", hex(call, 2)};
    }
    throw Stop{Outcome::Error, "invalid global sim call", hex(call, 2)};
}

// Generic Sims Call 0x26: the neighbor in temp 0 is unlinked from its character when its Sim has a character
// file of its own and isn't unlinked yet (person data 0xA5). Every Sim of its type on the lot is deleted, then
// World::unlinkNeighbor does the rest. Always true, for an unknown neighbor too.
bool Execution::unlinkCharacter() {
    constexpr std::size_t kUnlinkedPersonData = 0xA5;
    const std::int16_t id = thread_.temps[0];
    const SavedNeighbor* neighbor = id >= 1 ? world().neighbor(id) : nullptr;
    const auto& hasCharacterFile = world().hasCharacterFile();
    if (neighbor == nullptr || !hasCharacterFile || !hasCharacterFile(id) || world().neighborPersonValue(id, kUnlinkedPersonData) != 0) {
        return true;
    }
    // BUGFIX: the game unlinks a dead Sim when its grave is deleted, so it loses its relationships and
    // its character file while its family still remembers it. Here the grave goes and the Sim stays.
    const SimObject& self = me();
    if (self.deleting && self.definition.field(objd::field::kNamedAfterSim) == 1) {
        return true;
    }
    const std::uint32_t guid = neighbor->guid;
    const auto ofType = [guid](const SimObject& o) { return o.definition.guid() == guid; };
    while (SimObject* sim = world().nextAfter(std::numeric_limits<std::int16_t>::min(), ofType)) {
        takeOutOfWorld(*sim);
        world().remove(*sim);
    }
    world().unlinkNeighbor(id);
    return true;
}

// The outfit category number in temp 0 becomes the category's flag (0 and any number not listed
// is everyday). Temp 3 = 0 asks how many outfits the wardrobe of the current family (global 9)
// makes for the age in temp 1 (1 baby, 2 toddler, 3 to 15 child, 16 to 18 teen, 19 to 50 adult, 51
// and up elder, -1 young adult, others any) and the gender in temp 2 (1 female, 0 male, others
// any). Temp 3 = -1 asks about every character, which is not done yet. A missing object, or one
// without looks, has none.
bool Execution::outfitsInformation() {
    constexpr std::array<std::uint32_t, 14> kCategoryFlags{1, 0x80, 8, 0x200, 0x20, 0x10, 0x400, 1, 0x100, 2, 4, 0x40, 1, 0x1000};
    const std::int16_t who = thread_.temps[3];
    if (who == -1) {
        throw Stop{Outcome::Unsupported, "Get Outfits Information for every character not implemented", std::to_string(who)};
    }
    const auto number = static_cast<std::size_t>(static_cast<std::uint16_t>(thread_.temps[0]));
    const std::uint32_t category = number < kCategoryFlags.size() ? kCategoryFlags[number] : 1;
    if (who == 0) {
        constexpr std::size_t kCurrentFamily = 0x09;
        const auto family = static_cast<std::uint32_t>(static_cast<std::uint16_t>(globals_[kCurrentFamily]));
        if (!world().hasFamily(family)) {
            throw Stop{Outcome::Error, "Get Outfits Information: the current family doesn't exist", std::to_string(family)};
        }
        const auto& count = world().wardrobeOutfits();
        if (!count) {
            throw Stop{Outcome::Unsupported, "Get Outfits Information needs the wardrobes' pieces", ""};
        }
        const std::int16_t years = thread_.temps[1];
        const std::uint32_t age = years == -1 ? 0x40 : years == 1 ? 0x20 : years == 2 ? 0x01 : years >= 3 && years <= 15 ? 0x02
                                : years >= 16 && years <= 18 ? 0x04 : years >= 19 && years <= 50 ? 0x08 : years >= 51 ? 0x10 : 0xFFFFFFFFu;
        const std::uint32_t gender = thread_.temps[2] == 1 ? 1u : thread_.temps[2] == 0 ? 2u : 0xFFFFFFFFu;
        thread_.temps[1] = static_cast<std::int16_t>(count(family, age, gender, category));
        return true;
    }
    std::int16_t result = 0;
    if (const SimObject* object = world().findIncludingRemoved(who)) {
        const auto& hasOutfit = world().hasOutfit();
        if (!hasOutfit) {
            throw Stop{Outcome::Unsupported, "Get Outfits Information needs the Sims' looks", ""};
        }
        result = hasOutfit(*object, category).value_or(false) ? 1 : 0;
    }
    thread_.temps[1] = result;
    return true;
}

// The game swaps the footprint index in, runs the test where the object stands and swaps it back. Off
// the lot's bounds (as an object out of the world is) the test fails.
bool Execution::fitsWithFootprint() {
    SimObject* object = world().findIncludingRemoved(stackObject());
    if (object == nullptr) {
        throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
    }
    const std::int16_t footprint = thread_.temps[0];
    const std::int16_t saved = object->data[kFootprintIndexField];
    if (saved == footprint) {
        return true;
    }
    object->data[kFootprintIndexField] = footprint;
    bool result = false;
    try {
        result = fitsWhereItStands(*object);
    } catch (...) {
        object->data[kFootprintIndexField] = saved;
        throw;
    }
    object->data[kFootprintIndexField] = saved;
    return result;
}

// The placement test for an object where it stands, facing as it does.
bool Execution::fitsWhereItStands(SimObject& object) {
    // The bounds are inclusive at both ends, up to the far edge of the last tile. Positions run along
    // the bounds' other axis.
    if (const auto& b = world().tileBounds()) {
        const float x = static_cast<float>(object.y) / 65536.0f, y = static_cast<float>(object.x) / 65536.0f;
        if (!(x >= static_cast<float>(b->minX) && x <= static_cast<float>(b->maxX) + 1 && y >= static_cast<float>(b->minY) &&
              y <= static_cast<float>(b->maxY) + 1)) {
            return false;
        }
    }
    const auto& fits = world().objectFits();
    if (!fits) {
        return true;
    }
    if (object.x == kOffLot || object.y == kOffLot) {
        throw Stop{Outcome::Unsupported, "placement test for an object off the lot without the lot's bounds", std::to_string(object.id)};
    }
    return fits(object, static_cast<float>(object.x) / 65536.0f, static_cast<float>(object.y) / 65536.0f, object.level,
                object.data[kDirectionField]);
}

// "Add to family": the neighbor whose id is my stack object joins family temp 0, or with 0 the
// household living on the lot. A number the neighborhood doesn't have makes a new family under the first
// free one, or under that very number from 31999 up (32767 holds the NPCs). Its person data "family"
// (0x3D) and 0x43 are set, also on its Sim when on the lot, its GUID joins the end of the family's
// members, and temp 0 becomes 0. On a lot with no household it waits for one, giving none until then.
// A neighbor of a family leaves it first, even when it joins the same one. The last one leaving also
// moves that family out of its home, and temp 0 is then the family's funds. An empty family is deleted.
std::optional<bool> Execution::addToFamily() {
    constexpr std::size_t kFamilyField = 0x3D, kClearedOnJoin = 0x43;
    constexpr std::int16_t kFirstKeptNumber = 31999;
    const std::int16_t neighborId = stackObject();
    const SavedNeighbor* neighbor = world().neighbor(neighborId);
    std::vector<std::int16_t>* data = neighbor ? world().neighborPersonData(neighborId) : nullptr;
    if (data == nullptr) {
        throw Stop{Outcome::Error, "missing neighbor for data access", std::to_string(neighborId)};
    }
    std::int16_t family = thread_.temps[0];
    const std::int16_t kind = thread_.temps[1];
    if (family == 0) {
        const std::optional<std::uint32_t> household = world().lotHousehold();
        if (!household) {
            return std::nullopt;
        }
        family = static_cast<std::int16_t>(*household);
    }
    const std::int16_t current = (*data)[kFamilyField];
    const bool rejoins = current == family;
    const std::uint32_t guid = neighbor->guid;
    if (current != 0) {
        // The game never moves a family out of the lot being played, so its last Sim waits for good.
        const auto lots = world().familyLotIds(static_cast<std::uint16_t>(current));
        if (lots && lots->home != 0 && world().lotNumber() == lots->home &&
            world().familyMemberGuids(static_cast<std::uint16_t>(current)).size() < 2) {
            return std::nullopt;
        }
        if (!leaveFamilyToJoin(static_cast<std::uint16_t>(current), guid, rejoins)) {
            return false;
        }
    } else {
        thread_.temps[0] = 0;
    }
    if (family < kFirstKeptNumber && (family < 0 || !world().hasFamily(static_cast<std::uint16_t>(family)))) {
        const std::optional<std::uint32_t> made = makeFamilyFor(neighborId, kind);
        if (!made) {
            return false;
        }
        family = static_cast<std::int16_t>(*made);
    } else {
        world().addFamily(static_cast<std::uint16_t>(family));
    }
    (*data)[kFamilyField] = family;
    (*data)[kClearedOnJoin] = 0;
    world().addFamilyMember(static_cast<std::uint16_t>(family), guid);
    if (const auto& clothesOf = world().neighborOutfits()) {
        for (const scenegraph::Link& piece : clothesOf(neighborId)) {
            world().addToFamilyWardrobe(static_cast<std::uint16_t>(family), piece);
        }
    }
    if (SimObject* sim = guid != 0 ? world().nextAfter(0, [&](const SimObject& s) { return s.isPerson() && s.definition.guid() == guid; })
                                   : nullptr) {
        sim->personData[kFamilyField] = family;
        sim->personData[kClearedOnJoin] = 0;
    }
    return true;
}

// A new family with the Sim's last name, or the household's when the Sim has none. `kind` 2 puts it in
// the college's family bin and 1 in the main neighborhood's. 0 goes by the neighborhood being played.
std::optional<std::uint32_t> Execution::makeFamilyFor(std::int16_t neighbor, std::int16_t kind) {
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    constexpr std::int16_t kCollege = 2;
    if (kind == 0 && globals_.size() > kNeighborhoodTypeGlobal) {
        kind = globals_[kNeighborhoodTypeGlobal];
    }
    std::string name = neighborSurname(neighbor);
    if (const auto household = world().lotHousehold(); name.empty() && household) {
        name = world().familyName(*household);
    }
    return world().makeFamily(std::move(name), kind == kCollege, newFamilyMoney(code_));
}

// An apartment's deposit, nothing for a dorm or a Greek house, else the lot's worth.
std::int32_t Execution::paidForHome(std::int32_t lot, std::uint8_t type) {
    constexpr std::uint32_t kDeposit = 0x14602CE5;
    constexpr std::int16_t kLeastState = 2;  // property 1 of a deposit that is paid back
    constexpr std::int32_t kTenThousand = 10000;
    if (type == lot_type::kDorm || type == lot_type::kGreekHouse) {
        return 0;
    }
    if (type != lot_type::kApartment) {
        return lotWorth(lot, false).value_or(0);
    }
    const Inventory* inventory = world().inventory(InventoryKind::Lot, lot);
    if (inventory == nullptr) {
        return 0;
    }
    const auto token = std::ranges::find_if(inventory->singular, [](const auto& t) { return t && t->guid == kDeposit; });
    if (token == inventory->singular.end() || propertyOf(**token, 1) < kLeastState) {
        return 0;
    }
    return propertyOf(**token, 3) * kTenThousand + propertyOf(**token, 4);
}

// Sets temp 0 as the call leaves it. False when the family doesn't list the Sim.
bool Execution::leaveFamilyToJoin(std::uint32_t family, std::uint32_t guid, bool rejoins) {
    constexpr std::uint32_t kFirstTownies = 32000;
    const std::optional<World::FamilyLotIds> lots = world().familyLotIds(family);
    if (!lots) {
        throw Stop{Outcome::Error, "family not found", std::to_string(family)};
    }
    const std::optional<std::uint8_t> type = world().placedLotType(lots->home);
    const bool movesOut = lots->home != 0 && world().familyMemberGuids(family).size() < 2;
    if (movesOut && type) {
        const auto paid = static_cast<std::uint32_t>(paidForHome(lots->home, *type));
        const auto total = static_cast<std::int32_t>(static_cast<std::uint32_t>(fundsOf(family)) + paid);
        world().setFamilyFunds(family, total);
        world().setFamilyLastSavedFunds(family, total);
        world().moveFamilyOut(family);
    }
    thread_.temps[0] = movesOut ? static_cast<std::int16_t>(fundsOf(family)) : std::int16_t{0};
    const auto members = world().familyMemberGuids(family);
    const bool listed = std::ranges::find(members, guid) != members.end();
    world().removeFamilyMember(family, guid);
    if (!rejoins && family < kFirstTownies && world().familyMemberGuids(family).empty()) {
        world().removeFamily(family);
    }
    return listed;
}

// "Remove from family": the neighbor whose id is my stack object leaves its family (person data
// "family" 0x3D), which becomes 0 on the neighbor and on its Sim when on the lot. When that Sim was
// selected (global 3), control passes to the first selectable Sim of the family in the order the
// Sims came onto the lot, or to none. False when it has no family or isn't among its members. The
// game also sends message 0x94 with the family's id, whose readers are not known yet.
bool Execution::removeFromFamily() {
    constexpr std::size_t kFamilyField = 0x3D, kNeighborIdField = 0x1F;
    const std::int16_t neighborId = stackObject();
    const SavedNeighbor* neighbor = world().neighbor(neighborId);
    std::vector<std::int16_t>* data = neighbor ? world().neighborPersonData(neighborId) : nullptr;
    if (data == nullptr) {
        throw Stop{Outcome::Error, "missing neighbor for data access", std::to_string(neighborId)};
    }
    const std::int16_t family = (*data)[kFamilyField];
    const auto familyId = static_cast<std::uint16_t>(family);
    const std::uint32_t guid = neighbor->guid;
    const auto members = world().familyMemberGuids(familyId);
    if (family == 0 || !world().hasFamily(familyId) || std::ranges::find(members, guid) == members.end()) {
        return false;
    }
    if (SimObject* sim = world().nextAfter(0, [&](const SimObject& s) { return s.isPerson() && s.definition.guid() == guid; })) {
        sim->personData[kFamilyField] = 0;
    }
    (*data)[kFamilyField] = 0;
    world().removeFamilyMember(familyId, guid);

    std::int16_t& selected = globals_[global::kSelectedPerson];
    const SimObject* current = world().find(selected);
    if (current == nullptr || !current->isPerson() || current->personData[kNeighborIdField] != neighborId) {
        return true;
    }
    const SimObject* next = nullptr;
    const auto inFamily = [&](const SimObject& s) { return s.isPerson() && s.personData[kFamilyField] == family && isSelectable(s); };
    for (const SimObject* s = world().nextAfter(0, inFamily); s != nullptr; s = world().nextAfter(s->id, inFamily)) {
        if (next == nullptr || s->addOrder < next->addOrder) {
            next = s;
        }
    }
    selected = next != nullptr ? next->id : 0;
    return true;
}

// "Set Selected Sim": control passes to the Sim whose object id is in temp 0, or to none when temp 0
// is 0. The game leaves the selection as it was when that Sim can't be selected or control passes
// over it. A missing object is error 10 and an object that isn't a person error 0x1C.
bool Execution::setSelectedSim() {
    std::int16_t& selected = globals_[global::kSelectedPerson];
    const std::int16_t id = thread_.temps[0];
    if (id == 0) {
        selected = 0;
        return true;
    }
    const SimObject* sim = world().find(id);
    if (sim == nullptr) {
        throw Stop{Outcome::Error, "reference to tree parameter when no parameter exists", std::to_string(id)};
    }
    if (!sim->isPerson()) {
        throw Stop{Outcome::Error, "object referred to must be a person", std::to_string(id)};
    }
    if (isSelectable(*sim) && !passedOver(*sim)) {
        selected = id;
    }
    return true;
}

// Generic Sims Call 0x02: the stack object becomes the queue icon of my running interaction, shown
// by its own picture as any object icon is. Nothing changes while I run none. A missing stack
// object is error 10, and me not being a person error 0x1C. Always true otherwise.
bool Execution::setIconToStackObject() {
    const std::int16_t id = stackObject();
    if (world().findIncludingRemoved(id) == nullptr) {
        throw Stop{Outcome::Error, "reference to tree parameter when no parameter exists", std::to_string(id)};
    }
    SimObject& self = me();
    if (!self.isPerson()) {
        throw Stop{Outcome::Error, "object referred to must be a person", std::to_string(self.id)};
    }
    if (self.running) {
        self.actionIconObject = id;
        self.actionIconGuid = 0;
        self.actionIconIndex = 0;
    }
    return true;
}

// The distance between the centres of the lots in temps 0 and 1, in whole neighborhood tiles (cut
// down), into temp 2. A centre is the middle of the lot's tiles, halved in whole tiles. 0x7FFF when
// the neighborhood doesn't place both lots (see World::neighborhoodLotRect).
bool Execution::lotDistance() {
    const auto a = world().neighborhoodLotRect(thread_.temps[0]);
    const auto b = world().neighborhoodLotRect(thread_.temps[1]);
    std::int16_t result = 0x7FFF;
    if (a && b) {
        const auto centre = [](const std::array<std::int32_t, 4>& r) {
            return std::pair{(r[0] + r[2]) / 2, (r[1] + r[3]) / 2};
        };
        const auto [ax, ay] = centre(*a);
        const auto [bx, by] = centre(*b);
        // Worked out in 32 bits as the game does. A broken file's far-off lots can wrap the sum below
        // 0, which gives the game 0.
        const auto dx = static_cast<std::uint32_t>(ax) - static_cast<std::uint32_t>(bx);
        const auto dy = static_cast<std::uint32_t>(ay) - static_cast<std::uint32_t>(by);
        const auto squared = static_cast<std::int32_t>(dx * dx + dy * dy);
        result = squared < 0 ? 0 : static_cast<std::int16_t>(static_cast<std::int32_t>(std::sqrt(static_cast<double>(squared))));
    }
    thread_.temps[2] = result;
    return true;
}

namespace {

// value x percent / 100, rounded to the nearest whole number as the game does it: in single
// precision, through 1.5 x 2^23.
std::int32_t scaledFunds(std::int32_t value, std::int16_t percent) {
    const auto scaled = static_cast<float>(static_cast<double>(value) * static_cast<double>(static_cast<float>(percent)) * static_cast<double>(0.01f));
    const auto shifted = static_cast<float>(static_cast<double>(scaled) + 12582912.0);
    return std::bit_cast<std::int32_t>(shifted) - 0x4B400000;
}

} // namespace

// Puts a special outfit collection's look on me (Seasons' frost, sunburn or rosy cheeks) or takes it
// off: the collection's instance in temps 1 (high) and 0 (low), on when temp 2 isn't 0. The game
// returns whether the collection gave the look a part, but every shipped caller ignores it, so ours
// is true. Not a Sim is error 0x1C.
bool Execution::toggleSpecialOutfit() {
    SimObject& self = me();
    if (!self.isPerson()) {
        throw Stop{Outcome::Error, "special outfit look on an object that isn't a Sim", std::to_string(self.id)};
    }
    const auto collection = static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[1])) << 16 |
                            static_cast<std::uint16_t>(thread_.temps[0]);
    queueLookToggle(self, {collection, thread_.temps[2] != 0});
    return true;
}

void Execution::queueLookToggle(SimObject& sim, SimObject::LookToggle toggle) {
    constexpr std::size_t kMostPending = 16;  // a script toggling in a loop between two frames
    if (sim.lookToggles.size() >= kMostPending) {
        sim.lookToggles.erase(sim.lookToggles.begin());
    }
    sim.lookToggles.push_back(toggle);
}

// The game's own scripts set the vampire bit (person data 0x54 bit 0x4) and the look themselves, while some mods
// leave both to this call. A Sim without a character file is left as it is, which is true.
bool Execution::toggleVampire() {
    constexpr std::size_t kCreature = 0x54;
    constexpr std::int16_t kVampire = 4;
    constexpr std::string_view kPaleFace = "c9864628-d24d-40b0-bf44-f15c7b881b37", kTeeth = "5f20c195-0b99-4721-bed7-828e64c4b4fa";
    SimObject& self = me();
    if (!self.isPerson()) {
        throw Stop{Outcome::Error, "a vampire's look on an object that isn't a Sim", std::to_string(self.id)};
    }
    const bool on = thread_.temps[0] != 0;
    std::int16_t& creature = self.personData[kCreature];
    const std::int16_t neighbor = world().neighborIdOf(self);
    const auto& hasCharacterFile = world().hasCharacterFile();
    if (on == ((creature & kVampire) != 0) || neighbor == 0 || !hasCharacterFile || !hasCharacterFile(neighbor)) {
        return true;
    }
    creature = static_cast<std::int16_t>(on ? creature | kVampire : creature & ~kVampire);
    queueLookToggle(self, {0, on, true});
    queueFaceOverride(self, std::string(kPaleFace), on);
    queueFaceOverride(self, std::string(kTeeth), on);
    return true;
}

// The text Generic Sims Calls 0x2E and 0x3C name a GUID with, looked up from the stack object (see
// tableText).
std::string Execution::stackObjectTableText() { return tableText(world().find(stackObject())); }

// Entry temp 1 of string table temp 0, looked up in `source`'s own group, then its semi-global group,
// then (when temp 3 isn't 0 or there is no source) the global group. Empty when none has it.
std::string Execution::tableText(const SimObject* source) {
    const ObjectType* type = source != nullptr ? code_.objectType(source->definition.guid()) : nullptr;
    const auto instance = static_cast<std::uint16_t>(thread_.temps[0]);
    const auto entry = static_cast<std::uint16_t>(thread_.temps[1] + 1);  // the game's text keys count from 1
    const auto text = [&](std::uint32_t group) -> std::string {
        if (group == 0 || entry == 0) {
            return {};
        }
        return code_.string(group, instance, entry - 1u).value_or(std::string());
    };
    std::string found;
    if (type != nullptr) {
        found = text(type->group);
        if (found.empty()) {
            found = text(code_.semiGlobalGroup(type->group));
        }
    }
    if (found.empty() && (thread_.temps[3] != 0 || source == nullptr)) {
        found = text(kGlobalGroup);
    }
    return found;
}

// Generic Sims Call 0x2E: the Sim takes the hair whose family GUID is the stack object's table text,
// in every outfit category the hair covers. No text is false. An object is an error.
bool Execution::setHairOverride() {
    std::string guid = stackObjectTableText();
    if (guid.empty()) {
        return false;
    }
    queueHairOverride(std::move(guid));
    return true;
}

// Generic Sims Call 0x35: the face overlay whose family GUID is the text, looked up from the object
// in temp 4, goes on the stack object's face for temp 2 = 1, else comes off. No text or no stack
// object is false, and a stack object that isn't a Sim is error 0x1C. The scene does the rest, and
// only for a human.
bool Execution::setFaceOverride() {
    std::string family = tableText(world().find(thread_.temps[4]));
    SimObject* target = world().findIncludingRemoved(stackObject());
    if (family.empty() || target == nullptr) {
        return false;
    }
    if (!target->isPerson()) {
        throw Stop{Outcome::Error, "face override on an object that isn't a Sim", std::to_string(target->id)};
    }
    queueFaceOverride(*target, std::move(family), thread_.temps[2] == 1);
    return true;
}

void Execution::queueFaceOverride(SimObject& sim, std::string family, bool on) {
    constexpr std::size_t kMostPending = 16;  // a script toggling in a loop between two frames
    if (sim.faceOverrides.size() >= kMostPending) {
        sim.faceOverrides.erase(sim.faceOverrides.begin());
    }
    sim.faceOverrides.push_back({std::move(family), on});
}

// Generic Sims Call 0x3C: the Sim's skin becomes the GUID the stack object's table text names, or
// for temp 0 = 0 its own: DNA gene 6's dominant value, else gene 2's. A Sim without saved DNA gets
// one from its age data first. No text or the all-zero GUID is false. A Sim without a character file
// is true and keeps its skin. An object and a servo are false.
bool Execution::setSkin() {
    SimObject& self = me();
    if (!self.isPerson()) {
        return false;
    }
    const std::int16_t neighbor = world().neighborIdOf(self);
    const auto& hasCharacterFile = world().hasCharacterFile();
    if (neighbor == 0 || !hasCharacterFile || !hasCharacterFile(neighbor)) {
        return true;
    }
    std::string text;
    if (thread_.temps[0] != 0) {
        text = stackObjectTableText();
    } else if (const auto genes = genesOf(neighbor)) {
        for (const std::uint32_t gene : {kSkinGene, kSkinAllelesGene}) {
            if (const auto it = genes->find(gene); it != genes->end() && !it->second.dominant.empty()) {
                text = it->second.dominant;
                break;
            }
        }
    }
    // The game reads a GUID text as its hex digits, dashes and braces left out.
    std::string digits;
    for (const char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c)) && digits.size() < 32) {
            digits += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    if (digits.find_first_not_of('0') == std::string::npos) {
        return false;
    }
    if (const ObjectType* type = code_.objectType(self.definition.guid()); type != nullptr && isServo(*type, globals_)) {
        return false;
    }
    digits.resize(32, '0');
    constexpr std::size_t kMostPending = 16;  // a script changing skins in a loop between two frames
    if (self.skinChanges.size() >= kMostPending) {
        self.skinChanges.erase(self.skinChanges.begin());
    }
    self.skinChanges.push_back(digits.substr(0, 8) + '-' + digits.substr(8, 4) + '-' + digits.substr(12, 4) + '-' +
                               digits.substr(16, 4) + '-' + digits.substr(20));
    return true;
}

// Generic Sims Call 0x43. A neighbor id that isn't a neighbor is error 0x37, and a neighbor whose
// Sim isn't on the lot error 0x1C. A walking Sim keeps me and temps 1-3 for its pause, in place of
// any pause it was asked for before.
bool Execution::pauseAlongRoute() {
    const std::int16_t neighbor = thread_.temps[0];
    const SavedNeighbor* saved = world().neighbor(neighbor);
    if (saved == nullptr) {
        throw Stop{Outcome::Error, "neighbor not found", std::to_string(neighbor)};
    }
    const std::uint32_t guid = saved->guid;
    SimObject* sim = world().nextAfter(std::numeric_limits<std::int16_t>::min(),
                                       [guid](const SimObject& o) { return o.definition.guid() == guid; });
    if (sim == nullptr) {
        throw Stop{Outcome::Error, "the neighbor's Sim isn't on the lot", std::to_string(neighbor)};
    }
    if (!routing(*sim)) {
        return false;
    }
    sim->walking->pause = Walking::Pause{me().id, {thread_.temps[1], thread_.temps[2], thread_.temps[3]}};
    return true;
}

// Queues a hair override (none takes it off) for the scene to put on the Sim.
void Execution::queueHairOverride(std::optional<std::string> guid) {
    constexpr std::size_t kMostPending = 16;  // a script toggling in a loop between two frames
    SimObject& self = me();
    if (!self.isPerson()) {
        throw Stop{Outcome::Error, "hair override on an object that isn't a Sim", std::to_string(self.id)};
    }
    if (self.hairOverrides.size() >= kMostPending) {
        self.hairOverrides.erase(self.hairOverrides.begin());
    }
    self.hairOverrides.push_back(std::move(guid));
}

// Generic Sims Call 0x2F: the Sim's hair override comes off and its own hair shows again. True.
bool Execution::clearHairOverride() {
    queueHairOverride(std::nullopt);
    return true;
}

// Generic calls 0x36-0x3A on the want slots of the neighbor in temp 0. A slot count is the length of
// the neighbor's list. A list that grows queues the neighbor for new wants. No such neighbor is
// error 0x37. Always true.
bool Execution::wantSlotsCall(std::uint8_t call) {
    constexpr std::uint8_t kAddFear = 0x37, kAddHold = 0x38, kDefaults = 0x39;
    constexpr int kSlotsRefillLevel = 3;
    const std::int16_t neighbor = thread_.temps[0];
    const auto* ids = world().neighbors();
    if (ids == nullptr || !ids->contains(neighbor)) {
        throw Stop{Outcome::Error, "neighbor not found", std::to_string(neighbor)};
    }
    auto& wants = world().neighborWants(neighbor);
    auto& fears = world().neighborFears(neighbor);
    swaf::Slots slots{static_cast<std::uint32_t>(wants.size()), static_cast<std::uint32_t>(fears.size()), world().wantSlots(neighbor).holds};
    if (call == kReadWantSlotsGenericCall) {
        thread_.temps[1] = static_cast<std::int16_t>(slots.wants);
        thread_.temps[2] = static_cast<std::int16_t>(slots.fears);
        thread_.temps[3] = static_cast<std::int16_t>(slots.holds);
        return true;
    }
    const swaf::Slots before = slots;
    if (call == kAddWantSlotGenericCall) {
        ++slots.wants;
    } else if (call == kAddFear) {
        ++slots.fears;
    } else if (call == kAddHold) {
        ++slots.holds;
    } else if (call == kDefaults) {
        slots = swaf::Slots{};
    }
    world().setWantSlots(neighbor, slots);
    if (call != kAddHold && (slots.wants > before.wants || slots.fears > before.fears)) {
        if (!world().wantsState().queue.contains(neighbor)) {
            world().wantsState().savedLists[neighbor] = {world().neighborWants(neighbor), world().neighborFears(neighbor)};
        }
        queueWantRefill(world(), neighbor, kSlotsRefillLevel);
    }
    return true;
}

// The funds of the family in temp 0 (-2 for the one with the lowest id from 1 to 0x7CFF), scaled by
// the percent in temp 4. Temp 1 = 0 reads them into temps 2 and 3 (ten thousands, then the rest).
// Otherwise temps 2 and 3 give the funds to set. The household playing the lot keeps its funds in the
// Budget globals, which are set without a limit. A missing family is error 0x9A.
bool Execution::familyFunds() {
    std::optional<std::uint32_t> family;
    const std::int16_t id = thread_.temps[0];
    if (id == -2) {
        constexpr std::uint32_t kHighestFamily = 0x7CFF;
        for (std::uint32_t f = 1; f <= kHighestFamily && !family; ++f) {
            if (world().hasFamily(f)) {
                family = f;
            }
        }
    } else if (id >= 0 && world().hasFamily(static_cast<std::uint32_t>(id))) {
        family = static_cast<std::uint32_t>(id);
    }
    if (!family) {
        throw Stop{Outcome::Error, "Object Error running script!", std::to_string(id)};
    }
    const bool household = world().lotHousehold() == family && globals_.size() > global::kBudgetHigh;
    const std::int16_t percent = thread_.temps[4];
    if (thread_.temps[1] == 0) {
        const std::int32_t funds = household ? sim::funds(globals_) : world().familyFunds(*family).value_or(0);
        const std::int32_t scaled = scaledFunds(funds, percent);
        thread_.temps[2] = static_cast<std::int16_t>(scaled / 10000);
        thread_.temps[3] = static_cast<std::int16_t>(scaled % 10000);
        return true;
    }
    const std::int32_t given = static_cast<std::int32_t>(thread_.temps[2]) * 10000 + thread_.temps[3];
    const std::int32_t scaled = scaledFunds(given, percent);
    if (household) {
        globals_[global::kBudgetHigh] = static_cast<std::int16_t>(scaled / 10000);
        globals_[global::kBudgetLow] = static_cast<std::int16_t>(scaled % 10000);
    }
    world().setFamilyFunds(*family, scaled);
    return true;
}

std::int32_t Execution::fundsOf(std::uint32_t family) {
    const bool household = world().lotHousehold() == family && globals_.size() > global::kBudgetHigh;
    return household ? sim::funds(globals_) : world().familyFunds(family).value_or(0);
}

std::optional<std::int32_t> Execution::homeValue(std::uint32_t family) {
    constexpr std::uint8_t kApartment = 9;
    const std::int32_t lot = world().familyLotIds(family).value_or(World::FamilyLotIds{}).home;
    const std::optional<std::uint8_t> type = world().placedLotType(lot);
    const bool household = world().lotHousehold() == family;
    if (lot == 0 || !type || (!household && type == kApartment)) {
        return 0;
    }
    return lotWorth(lot, household);
}

std::optional<std::int32_t> Execution::lotWorth(std::int32_t lot, bool played) {
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    const std::int16_t type = globals_.size() > kNeighborhoodTypeGlobal ? globals_[kNeighborhoodTypeGlobal] : std::int16_t{0};
    return sim::lotWorth(world(), code_, type, lot, played);
}

// The neighbor in temp 1's household is the first family listing its Sim (a missing neighbor is
// error 0x37). Temp 5 = 0 takes the funds its lot's simulator state saved, else the family's worth:
// its funds and its home's value. The share is temp 2 percent of that, rounded to the nearest whole
// number, and goes in temps 3 and 4 (ten thousands, then the rest). Temp 0 not 0 also adds it to the
// funds of the household playing the lot.
bool Execution::neighborFamilyShare() {
    const std::int16_t id = thread_.temps[1];
    const SavedNeighbor* neighbor = world().neighbor(id);
    if (neighbor == nullptr) {
        throw Stop{Outcome::Error, "neighbor not found", std::to_string(id)};
    }
    const std::int16_t percent = thread_.temps[2];
    if (percent == 0) {
        return true;
    }
    const std::optional<std::uint32_t> family = world().familyWithMember(neighbor->guid);
    const std::int32_t lot = family ? world().familyLotIds(*family).value_or(World::FamilyLotIds{}).home : 0;
    if (lot == 0 || !world().placedLotType(lot)) {
        return true;
    }
    const std::optional<World::SavedLotMoney> saved = world().savedLotMoney(lot);
    if (!saved || !saved->funds) {
        return true;
    }
    float base = static_cast<float>(*saved->funds);
    if (thread_.temps[5] != 0) {
        const std::optional<std::int32_t> home = homeValue(*family);
        if (!home) {
            throw Stop{Outcome::Unsupported, "worth of a family whose lot can't be read", std::to_string(lot)};
        }
        base = static_cast<float>(static_cast<std::int32_t>(static_cast<std::uint32_t>(fundsOf(*family)) + static_cast<std::uint32_t>(*home)));
    }
    // Rounded through 1.5 x 2^23 in single precision, after the sum in double precision.
    const double scaled = static_cast<double>(percent) * (static_cast<double>(base) / 100.0);
    const std::int32_t share = std::bit_cast<std::int32_t>(static_cast<float>(scaled + 12582912.0)) - 0x4B400000;
    if (thread_.temps[0] != 0 && globals_.size() > global::kBudgetHigh) {
        // Set without a limit, as the game sets them.
        const auto funds = static_cast<std::int32_t>(static_cast<std::uint32_t>(sim::funds(globals_)) + static_cast<std::uint32_t>(share));
        globals_[global::kBudgetHigh] = static_cast<std::int16_t>(funds / 10000);
        globals_[global::kBudgetLow] = static_cast<std::int16_t>(funds % 10000);
    }
    thread_.temps[3] = static_cast<std::int16_t>(share / 10000);
    thread_.temps[4] = static_cast<std::int16_t>(share % 10000);
    return true;
}

// Nothing when the template type is missing or the neighborhood has no free id.
std::optional<std::int16_t> Execution::addNewCharacter(const NewCharacterKind& who) {
    // Human, large dog, small dog and cat templates.
    constexpr std::array<std::uint32_t, 4> kSpeciesTemplates{0x7FD96B54, 0x0F83C946, 0x111D8FFF, 0x911D900A};
    if (!who.templateGuid && (who.species < 0 || static_cast<std::size_t>(who.species) >= kSpeciesTemplates.size())) {
        return std::nullopt;
    }
    const ObjectType* type =
        code_.objectType(who.templateGuid ? *who.templateGuid : kSpeciesTemplates[static_cast<std::size_t>(who.species)]);
    // Without a neighborhood there is no neighbor to add, so nothing is made. Otherwise each retry
    // would keep a new definition.
    if (type == nullptr || world().neighbors() == nullptr) {
        return std::nullopt;
    }
    SavedNeighbor made;
    const auto top = static_cast<std::uint32_t>((static_cast<std::uint64_t>(static_cast<std::uint32_t>(rng_())) * 8) >> 32);
    made.guid = madeCharacterType(*type, top);
    made.personData.assign(kNeighborPersonDataCount, 0);
    made.personData[kSpeciesPersonData] = static_cast<std::int16_t>(who.species);
    made.personData[kNewAgePersonData] = newCharacterAge(who.age);
    if (who.age == kYoungAdultAgeFlag) {
        made.personData[kYoungAdultPersonData] = 1;
    }
    made.personData[kGenderPersonData] = who.gender == 1 ? 1 : 0;
    made.personData[kFamilyPersonData] = world().madeCharacterFamily();
    // Its other genes come from its look when Create a Sim saves it.
    made.genes[kFaceGene] = Gene{fillMadeSimPersonData(made.personData, made.guid, world().geneticsRandom()), ""};
    // Its fitness (0x52) and body flags (0x51) follow its look's body shape, which Make New Character
    // leaves normal: 500 and 0. A fit body would give 0 and 16, a fat one 1000 and 1.
    constexpr std::size_t kFitness = 0x52;
    constexpr std::int16_t kNormalFitness = 500;
    made.personData[kFitness] = kNormalFitness;
    made.madeAs = SavedNeighbor::MadeAs{who.age, who.gender, who.skin, who.outfit};
    const std::optional<std::int16_t> id = world().addNeighbor(std::move(made));
    if (!id) {
        return std::nullopt;
    }
    nameNewCharacter(*id, *type, who.species, who.gender);
    return id;
}

// Make New Character: a new neighbor of the age, gender and species in my locals (bytes 1, 2 and 14).
// Age and gender 0 or less are picked at random. Its Sim gets a definition of its own (see
// madeCharacterType). Its id goes into the stack object's object array 0, which is emptied first.
// False when the neighborhood has no free id or the template type is missing. Flag 0x01 makes
// babies of two parents instead (see makeChildren).
std::optional<bool> Execution::makeNewCharacter(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t flags = o[9];
    SimObject* holder = world().findIncludingRemoved(stackObject());
    if (holder == nullptr) {
        throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
    }
    if (holder->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "0"};
    }
    if (flags & kNewCharacterTemplateFromToken) {
        throw Stop{Outcome::Unsupported, "Make New Character from an inventory token", ""};
    }
    // The template the new Sim's definition is made from: the type in temps 0 and 1, else the species' own.
    std::optional<std::uint32_t> templateGuid;
    if (flags & kNewCharacterTemplateInTemps) {
        const std::uint32_t guid = static_cast<std::uint16_t>(thread_.temps[0]) |
                                   static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[1])) << 16;
        const ObjectType* type = code_.objectType(guid);
        if (type == nullptr) {
            throw Stop{Outcome::Error, "you sent me a crappy GUID, please fix it", hex(guid, 8)};
        }
        if (type->definition.field(objd::field::kType) == kNotCreatableObjectType) {
            throw Stop{Outcome::Error, "a new character can't be made from this object type", hex(guid, 8)};
        }
        templateGuid = guid;
    }
    if (flags & kNewCharacterChild) {
        return makeChildren(in, f, *holder, templateGuid);
    }
    auto random = [&](std::uint32_t n) {
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(static_cast<std::uint32_t>(rng_())) * n) >> 32);
    };
    int age = slotAt(f.locals, o[1], "local");
    if (age <= 0) {
        age = 1 << random(6);
    }
    int gender = slotAt(f.locals, o[2], "local");
    gender = gender <= 0 ? (random(100) < 50 ? 2 : 1) : gender == 1 ? 1 : 2;
    const int species = slotAt(f.locals, o[14], "local");
    if (species < 0 || species > 3) {
        throw Stop{Outcome::Error, "species of a new character out of range", std::to_string(species)};
    }
    // The skin (byte 0) and the outfit object only shape the new character's look, which the lot's
    // drawing builds.
    const int skin = slotAt(f.locals, o[0], "local");
    std::uint32_t outfit = 0;
    if (flags & kNewCharacterOutfit) {
        outfit = (flags & kNewCharacterOutfitInTemps)
                     ? static_cast<std::uint16_t>(thread_.temps[2]) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[3])) << 16
                     : static_cast<std::uint32_t>(o[10] | o[11] << 8 | o[12] << 16 | o[13] << 24);
    }

    const std::optional<std::int16_t> id = addNewCharacter({species, age, gender, skin, outfit, templateGuid});
    if (!id) {
        return false;
    }
    // A new Sim or pet starts out neutral, not at the bottom of the aspiration meter.
    setAspirationScore(nullptr, *id, 0, true);
    holder->arrays[0].assign(1, *id);
    return true;
}

// A Sim Make New Character makes from a template gets a first name and a surname drawn from the
// game's name tables by species and gender, first name first, each drawn among the table's US
// English entries by the character factory's generator. A table missing draws nothing. A template
// whose definition field 0x30 is set keeps its own first name and gets no surname, its character
// file taking the template's name text.
//
// The names are kept in every language as the character file holds them (inEveryLanguage). Two
// templates put a title before the first name: Prof. (Live text 0xCA, row 1 for a man, 2 for a
// woman) and Count (0xCB, rows 0x13 and 0x14). Each language formats its own first name with its
// own title text, the US English one where it has none. A Sim's names are known in US English alone
// when a name table is missing.
void Execution::nameNewCharacter(std::int16_t id, const ObjectType& type, int species, int gender) {
    constexpr std::size_t kKeepsName = 0x30;
    constexpr std::uint32_t kProfessorTemplate = 0x8EA1056C, kCountTemplate = 0xCF99CB2E;
    constexpr std::uint16_t kProfessorTitles = 0xCA, kCountTitles = 0xCB;
    if (type.definition.field(kKeepsName) != 0) {
        world().setNeighborSurname(id, "");
        return;
    }
    const bool female = gender == 1;
    const bool human = species == 0;
    const std::uint16_t firstNames = human ? (female ? 0x97 : 0x96) : (female ? 0xEB : 0xEA);
    const std::uint16_t surnames = human ? (female ? 0xCC : 0x98) : (female ? 0xED : 0xEC);
    std::vector<std::pair<std::string, std::string>> local(kNameLanguages);
    bool everyLanguage = true;
    const auto draw = [&](std::uint16_t table, bool first) -> std::optional<std::string> {
        const auto* names = world().nameTable(table);
        if (names == nullptr || names->empty()) {
            everyLanguage = false;
            return std::nullopt;
        }
        const auto pick = static_cast<std::size_t>((static_cast<std::uint64_t>(world().characterRandom()()) * names->size()) >> 32);
        const auto* lists = world().languageNameTable(table);
        const auto rows = lists != nullptr ? inEveryLanguage(*lists, pick) : std::vector<std::string>{};
        if (rows.empty()) {
            everyLanguage = false;
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            (first ? local[i].first : local[i].second) = rows[i];
        }
        return (*names)[pick];
    };
    std::optional<std::string> first = draw(firstNames, true);
    std::optional<std::string> last = draw(surnames, false);
    const std::uint32_t templ = type.definition.guid();
    if (first && (templ == kProfessorTemplate || templ == kCountTemplate)) {
        const std::uint16_t table = templ == kProfessorTemplate ? kProfessorTitles : kCountTitles;
        // Rows are counted from 1, as in the game's string ids.
        const std::size_t row = (templ == kProfessorTemplate ? (female ? 2 : 1) : (female ? 0x14 : 0x13)) - 1;
        const auto* lists = world().languageNameTable(table);
        const std::vector<std::string> titles = lists != nullptr ? inEveryLanguage(*lists, row) : std::vector<std::string>{};
        // A missing title text formats every name as an empty text, as the game's formatting does.
        for (std::size_t i = 0; i < kNameLanguages; ++i) {
            local[i].first = withTitle(i < titles.size() ? titles[i] : std::string(), local[i].first);
        }
        first = withTitle(titles.empty() ? std::string() : titles[0], *first);
    }
    if (first) {
        world().setNeighborFirstName(id, std::move(*first));
    }
    if (last) {
        world().setNeighborSurname(id, std::move(*last));
    }
    if (everyLanguage) {
        world().setNeighborLanguageNames(id, std::move(local));
    }
}

// Make New Character for babies of two parents (flag 0x01). Parents are bytes 6, 7-8 and 3, 4-5
// (owner, data), a neighbor id with flag 0x02 or 0x04, else an object whose Sim names its neighbor.
// Temp 0 is how many, 1 to 10. The parents must be one species, though large and small dogs mix. The
// babies' neighbor ids go into the stack object's array 0, then it waits a tick and is true. The game shows
// a waiting window meanwhile, unless byte 15 bit 0 is set. Here they are ready at once, so there is none.
std::optional<bool> Execution::makeChildren(const bhav::Instruction& in, Frame& f, SimObject& holder,
                                            std::optional<std::uint32_t> templateGuid) {
    constexpr std::int16_t kMaxChildren = 10;
    constexpr std::int16_t kSpeciesFlagDogs = 0x06;
    if (f.childrenPending) {
        f.childrenPending = false;
        return true;
    }
    const auto& o = in.operands;
    holder.arrays[0].clear();
    // A parent's neighbor: by id, or the neighbor whose Sim the object is (0 for a missing object).
    auto parent = [&](std::uint8_t owner, std::uint16_t data, std::uint8_t neighborFlag) -> std::int16_t {
        const std::int16_t value = read(owner, data, f);
        if (o[9] & neighborFlag) {
            if (world().neighbor(value) == nullptr) {
                throw Stop{Outcome::Error, "neighbor not found", std::to_string(value)};
            }
            return value;
        }
        const SimObject* object = world().find(value);
        if (object == nullptr) {
            return 0;
        }
        const std::int16_t id = object->definition.guid() != 0 ? world().neighborIdWithGuid(object->definition.guid()) : 0;
        if (id == 0) {
            throw Stop{Outcome::Error, "neighbor not found", std::to_string(value)};
        }
        return id;
    };
    const std::int16_t parent1 = parent(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), kNewCharacterParent1Neighbor);
    const std::int16_t parent2 = parent(o[3], static_cast<std::uint16_t>(o[4] | o[5] << 8), kNewCharacterParent2Neighbor);
    const std::int16_t count = thread_.temps[0];
    if (count < 1 || count > kMaxChildren) {
        throw Stop{Outcome::Error, "number of new characters out of range", std::to_string(count)};
    }
    if (parent1 == 0 || parent2 == 0) {
        throw Stop{Outcome::Error, "neighbor not found", "0"};
    }
    const std::int16_t species1 = speciesFlag(parent1), species2 = speciesFlag(parent2);
    if (species1 != species2 && ((species1 & kSpeciesFlagDogs) == 0 || (species2 & kSpeciesFlagDogs) == 0)) {
        throw Stop{Outcome::Error, "parents of different species", std::to_string(species1) + " " + std::to_string(species2)};
    }
    for (std::int16_t i = 0; i < count; ++i) {
        if (const std::optional<std::int16_t> id = makeChild(parent1, parent2, templateGuid)) {
            holder.arrays[0].push_back(*id);
        }
    }
    f.childrenPending = true;
    return std::nullopt;
}

// Generic Sims Call 0x1D: true once the character of the neighbor in temp 0 is loaded, or when there
// is none. Until then it starts the load and waits up to temp 1 ticks (below 0: no end), so Sims
// appear one after another as the game's car arrivals do. The game skips the wait in a state not
// known yet.
std::optional<bool> Execution::loadCharacter(Frame& f) {
    if (!f.characterWaits) {
        f.characterWaits = thread_.temps[1];
    }
    const auto& load = world().characterLoad();
    const std::int16_t neighbor = thread_.temps[0];
    if (!load || world().neighbor(neighbor) == nullptr) {
        return true;
    }
    if (const std::optional<bool> loaded = load(neighbor); !loaded || *loaded) {
        return true;
    }
    std::int16_t& left = *f.characterWaits;
    if (left == 0) {
        return true;
    }
    if (left > 0) {
        --left;
    }
    return std::nullopt;
}

// A neighbor's species as the game's flag: 1 human, 2 large dog, 4 small dog, 8 cat (person data
// 0xBA 1-3, anything else counts as human).
std::int16_t Execution::speciesFlag(std::int16_t neighbor) {
    const std::int16_t species = world().neighborPersonValue(neighbor, kSpeciesPersonData);
    return species == 1 ? 2 : species == 2 ? 4 : species == 3 ? 8 : 1;
}

// The genes and personality a baby of species flag `species` gets from its parents, and the person
// data that goes with them. A pet also gets its person data 0xC7 from both.
void Execution::giveGenes(SavedNeighbor& made, std::int16_t species, std::int16_t parentA, std::int16_t parentB) {
    constexpr std::size_t kMixedData = 0xC7, kTraitCopy = 0x2F, kZodiac = 0x46, kGuidLow = 0x58, kAgeValue = 0x2E;
    constexpr std::int16_t kYoungAgeValue = 0x40;
    const auto* catalog = world().geneticsCatalog();
    if (catalog == nullptr) {
        return;
    }
    const std::optional<Genome> a = genesOf(parentA), b = genesOf(parentB);
    SimRandom& random = world().geneticsRandom();
    const bool pet = species != 1;
    // The baby keeps these when a parent has no genes.
    made.genes = genomeFromColours({}, {}, {}, made.personData[kGenderPersonData] == 1, random);
    if (a && b && pet) {
        made.genes = petChildGenome(*a, *b, static_cast<std::uint32_t>(species), *catalog, random, std::move(made.genes));
    } else if (a && b) {
        const auto faces = world().hasFaceShape(parentA) && world().hasFaceShape(parentB) ? FaceDraw::Birth : FaceDraw::None;
        made.genes = childGenome(*a, *b, *catalog, random, &made.facePicks, std::move(made.genes), faces);
    }
    made.faceBlendLimits = world().faceBlendLimits;
    made.parentA = parentA;
    made.parentB = parentB;
    // Its personality follows on the same generator, from each parent as the lot has it.
    const auto parentValue = [&](bool fromA, std::size_t index) {
        const std::int16_t parent = fromA ? parentA : parentB;
        std::optional<std::int16_t> onLot;
        world().nextAfter(0, [&](const SimObject& o) {
            if (o.isPerson() && world().neighborIdOf(o) == parent && index < o.personData.size()) {
                onLot = o.personData[index];
                return true;
            }
            return false;
        });
        return onLot ? *onLot : world().neighborPersonValue(parent, index);
    };
    if (pet) {
        made.personData[kMixedData] = mixedChildData(parentValue(true, kMixedData), parentValue(false, kMixedData), random);
    }
    const Personality personality = childPersonality(parentValue, random, true);
    for (const auto& [trait, value] : personality) {
        made.personData[trait] = value;
    }
    // The copy holds neat, nice, active, outgoing and playful, in that order.
    static constexpr std::array<std::size_t, 5> kCopied{7, 2, 3, 6, 5};
    for (std::size_t i = 0; i < kCopied.size(); ++i) {
        made.personData[kTraitCopy + i] = made.personData[kCopied[i]];
    }
    made.personData[kZodiac] = zodiacSign(personality);
    made.personData[kGuidLow] = static_cast<std::int16_t>(made.guid);
    // A baby has the Grow Up aspiration.
    made.personData[kAgeValue] = kYoungAgeValue;
    if (!pet) {
        // The eyebrows are drawn after the genes, from the catalog when the look is made. The game
        // draws them with the birth job's generator, not the genes', so they are drawn with the
        // factory's other draws here and the genes' stream stays as the game's.
        made.browDraw = static_cast<std::uint32_t>(rng_());
    }
}

// One baby of two neighbors, or nothing when it can't be made. Without a template it takes a random
// parent's species and template, with one it is human. Age 1, fitness 0x52 = 500 and body flags 0x51 = 0.
// When exactly one parent has person data 0xA5 set, the other parent stands for both in the genes
// (see childGenome, first parent first) and the gender is that parent's opposite, else 50/50. It is
// "Baby Boy" or "Baby Girl" with the first parent's surname (a birth gives the carrier first). Its
// look is not made yet.
std::optional<std::int16_t> Execution::makeChild(std::int16_t parent1, std::int16_t parent2,
                                                 std::optional<std::uint32_t> templateGuid) {
    constexpr std::size_t kMarkPersonData = 0xA5, kBodyFlagsPersonData = 0x51, kFitnessPersonData = 0x52;
    constexpr std::int16_t kBabyAge = 1, kBabyFitness = 500;
    constexpr std::array<std::uint32_t, 4> kSpeciesTemplates{0x7FD96B54, 0x0F83C946, 0x111D8FFF, 0x911D900A};
    auto random = [&](std::uint32_t n) {
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(static_cast<std::uint32_t>(rng_())) * n) >> 32);
    };
    if (world().neighbor(parent1) == nullptr || world().neighbor(parent2) == nullptr || world().neighbors() == nullptr) {
        return std::nullopt;
    }
    std::int16_t flag = 1;
    if (!templateGuid) {
        flag = speciesFlag(random(100) > 50 ? parent1 : parent2);
        templateGuid = kSpeciesTemplates[flag == 2 ? 1 : flag == 4 ? 2 : flag == 8 ? 3 : 0];
    }
    const ObjectType* type = code_.objectType(*templateGuid);
    if (type == nullptr) {
        return std::nullopt;
    }
    SavedNeighbor made;
    made.guid = madeCharacterType(*type, random(8));
    made.personData.assign(kNeighborPersonDataCount, 0);
    // A draw at or below one half is a girl, unless one parent decides.
    const bool drawnFemale = static_cast<double>(static_cast<std::uint32_t>(rng_())) / 4294967296.0 <= 0.5;
    std::optional<std::int16_t> decides = parent1 == parent2 ? std::optional<std::int16_t>{parent1} : std::nullopt;
    const bool marked1 = world().neighborPersonValue(parent1, kMarkPersonData) != 0;
    const bool marked2 = world().neighborPersonValue(parent2, kMarkPersonData) != 0;
    if (marked1 != marked2) {
        decides = marked1 ? parent2 : parent1;
    }
    const bool female = decides ? world().neighborPersonValue(*decides, kGenderPersonData) != 1 : drawnFemale;
    made.personData[kNewAgePersonData] = kBabyAge;
    const auto species = static_cast<std::int16_t>(flag == 2 ? 1 : flag == 4 ? 2 : flag == 8 ? 3 : 0);
    made.personData[kSpeciesPersonData] = species;
    made.personData[kGenderPersonData] = female ? 1 : 0;
    made.personData[kFitnessPersonData] = kBabyFitness;
    made.personData[kBodyFlagsPersonData] = 0;
    giveGenes(made, flag, marked1 != marked2 ? *decides : parent1, marked1 != marked2 ? *decides : parent2);
    const std::string surname = neighborSurname(parent1);
    const std::optional<std::int16_t> id = world().addNeighbor(std::move(made));
    if (!id) {
        return id;
    }
    if (const std::string& name = world().newbornName(species, female); !name.empty()) {
        world().setNeighborFirstName(*id, name);
    }
    world().setNeighborSurname(*id, surname);
    // A puppy or a kitten keeps score 0.
    if (species == 0) {
        setAspirationScore(nullptr, *id, 0, true);
    }
    return id;
}

// Asks to go to `lot` of `neighborhood` (0 for the current one) for Generic Sims Calls 0x1A, 0x50
// and 0x14: temp 2 is 1 when the ask went out, else -1.
bool Execution::goToLot(std::int32_t lot, std::int32_t neighborhood) {
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    thread_.temps[2] = -1;
    if (!world().transitionsEnabled()) {
        return true;
    }
    const std::int16_t current = globals_[kCurrentNeighborhoodGlobal];
    const std::int32_t funds = globals_[global::kBudgetHigh] * 10000 + globals_[global::kBudgetLow];
    if (world().requestTravel(lot, neighborhood != 0 ? neighborhood : current, current, funds)) {
        thread_.temps[2] = 1;
    }
    return true;
}

// Generic Sims Calls 0x14 (the family in temp 0) and 0x13 (the family of the neighbor in temp 0) send
// a family home. In a vacation place that is the lot it is lodging at, from any other lot.
bool Execution::goHome(std::int16_t family) {
    constexpr std::int16_t kLastFamily = 31999;
    if (!world().transitionsEnabled()) {
        thread_.temps[2] = -1;
        return true;
    }
    const auto lots = family >= 1 && family <= kLastFamily ? world().familyLotIds(static_cast<std::uint32_t>(family)) : std::nullopt;
    if (!lots) {
        throw Stop{Outcome::Error, "family not found", std::to_string(family)};
    }
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    const bool lodging = lots->vacation != 0 && lots->vacation != world().lotNumber().value_or(0) &&
                         world().isVacationPlace(globals_[kCurrentNeighborhoodGlobal]);
    return goToLot(lodging ? lots->vacation : lots->home, 0);
}

// Generic Sims Call 0x2D. A missing stack object or object in temp 0 is an error, and the call is
// otherwise true. Unlike Lua's setSurname it works on any Sim, a character file of its own or not. An
// object that isn't a Sim gives its type's third catalog text. The game also changes that text when
// such an object is to take the name, which is left out here.
bool Execution::copyLastName() {
    const SimObject* to = world().find(stackObject());
    if (to == nullptr) {
        throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
    }
    const SimObject* from = world().find(thread_.temps[0]);
    if (from == nullptr) {
        throw Stop{Outcome::Error, "object in temp 0 does not exist", std::to_string(thread_.temps[0])};
    }
    const std::int16_t toId = world().neighborIdOf(*to), fromId = world().neighborIdOf(*from);
    if (toId != 0) {
        world().renameSurname(toId, fromId != 0 ? neighborSurname(fromId) : typeSurname(code_.objectType(from->definition.guid())));
    }
    return true;
}

std::string Execution::neighborSurname(std::int16_t neighbor) {
    if (auto taken = world().neighborSurname(neighbor)) {
        return std::move(*taken);
    }
    const SavedNeighbor* saved = world().neighbor(neighbor);
    return typeSurname(saved ? code_.objectType(saved->guid) : nullptr);
}

// The third catalog text of a type, which holds a Sim's last name.
std::string Execution::typeSurname(const ObjectType* type) {
    constexpr std::size_t kSurnameEntry = 2;
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId));
    return code_.catalogString(type->group, set, kSurnameEntry).value_or("");
}

// Its saved DNA, else made from its age data and kept. A pet's then hold no coat.
std::optional<Genome> Execution::genesOf(std::int16_t neighbor) {
    const SavedNeighbor* saved = world().neighbor(neighbor);
    if (saved == nullptr) {
        return std::nullopt;
    }
    if (!saved->genes.empty()) {
        return saved->genes;
    }
    const ObjectType* type = saved->guid != 0 ? code_.objectType(saved->guid) : nullptr;
    const auto* age = type ? code_.ageData(type->group) : nullptr;
    if (age == nullptr) {
        return std::nullopt;
    }
    const auto colour = [&](const char* key) {
        const auto it = age->find(key);
        return it != age->end() ? it->second : std::string{};
    };
    const bool female = world().neighborPersonValue(neighbor, kGenderPersonData) == 1;
    Genome genes = genomeFromColours(colour("skincolor"), colour("haircolor"), colour("eyecolor"), female, world().geneticsRandom());
    world().keepMadeGenes(neighbor, genes);
    return genes;
}

// The definition the game gives a new character: its template's, now a person (type 2), under a
// new GUID that also fills fields 0x1D and 0x1E, with the template's GUID in fields 0x46 and 0x47.
// A new GUID is `top` (0-7) in its top three bits over a 29-bit count. Returns that GUID.
// The game also changes field 0x2C, so that the Sim takes its template's slots. Here every Sim does on load.
std::uint32_t Execution::madeCharacterType(const ObjectType& from, std::uint32_t top) {
    constexpr std::size_t kGuidCopy1 = 0x1D, kGuidCopy2 = 0x1E, kTemplateGuid1 = 0x46, kTemplateGuid2 = 0x47;
    std::uint32_t guid = 0;
    // A GUID some type already has would hide it, so such a count is skipped (an engine guard, the
    // game's time count doesn't meet saved GUIDs).
    do {
        guid = (top & 7u) << 29 | world().nextGuidCount();
    } while (code_.objectType(guid) != nullptr);
    ObjectType made = from;
    auto& fields = made.definition.fields;
    fields.resize(std::max<std::size_t>(fields.size(), kTemplateGuid2 + 1), 0);
    const std::uint32_t templateGuid = from.definition.guid();
    fields[objd::field::kType] = kPersonType;
    fields[objd::field::kGuid1] = fields[kGuidCopy1] = static_cast<std::uint16_t>(guid);
    fields[objd::field::kGuid2] = fields[kGuidCopy2] = static_cast<std::uint16_t>(guid >> 16);
    fields[kTemplateGuid1] = static_cast<std::uint16_t>(templateGuid);
    fields[kTemplateGuid2] = static_cast<std::uint16_t>(templateGuid >> 16);
    if (code_.addMadeObjectType(std::move(made)) == nullptr) {
        throw Stop{Outcome::Unsupported, "this code source can't hold a new character's definition", ""};
    }
    return guid;
}

// Relationship. Missing variables are created unless flag 0x01 is set. Operands:
//   byte 0     variable
//   byte 1     flags: 0x01 fail if the variable doesn't exist, 0x02 neighbor ids, 0x04 write,
//              0x08 only A is an object (B, such as a neighbor id, just picks A's list)
//   bytes 2-4  object A (owner, data)
//   bytes 5-7  object B
//   bytes 8-10 value
bool Execution::relationship(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t variable = o[0];
    const std::uint8_t flags = o[1];
    const std::int16_t from = read(o[2], static_cast<std::uint16_t>(o[3] | o[4] << 8), f);
    const std::int16_t to = read(o[5], static_cast<std::uint16_t>(o[6] | o[7] << 8), f);
    // Neighbors keep 32-bit values: the primitive reads their low 16 bits and writes its value
    // sign-extended. Object lists keep the primitive's 16-bit values.
    std::vector<std::int16_t>* found = nullptr;
    std::vector<std::int32_t>* foundNeighbor = nullptr;
    if (flags & kRelationshipNeighborIds) {
        // A and B are neighbor ids: use A's list towards B.
        const auto& neighbors = world().neighbors();
        if (!neighbors) {
            throw Stop{Outcome::Unsupported, "Relationship with neighbor ids needs the neighborhood", ""};
        }
        if (!neighbors->contains(from) || !neighbors->contains(to)) {
            throw Stop{Outcome::Error, "neighbor not found", std::to_string(from) + " " + std::to_string(to)};
        }
        foundNeighbor = &world().neighborRelationship(from, to);
    } else if (flags & kRelationshipOnlyA) {
        if (world().findIncludingRemoved(from) == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference", std::to_string(from)};
        }
        found = &world().relationship(from, to);
    } else {
        // An object removed this tick is still found by id, as in the game.
        const SimObject* a = world().findIncludingRemoved(from);
        const SimObject* b = world().findIncludingRemoved(to);
        if (a == nullptr || b == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference",
                       std::to_string(from) + " " + std::to_string(to)};
        }
        if (a->isPerson() && b->isPerson()) {
            // Between two Sims the variables live on their neighbors, found by GUID: A's list
            // towards B, the same one neighbor ids reach.
            if (!world().neighbors()) {
                throw Stop{Outcome::Unsupported, "Relationship between Sims needs the neighborhood", ""};
            }
            const std::int16_t neighborA = a->definition.guid() != 0 ? world().neighborIdOf(*a) : 0;
            const std::int16_t neighborB = b->definition.guid() != 0 ? world().neighborIdOf(*b) : 0;
            // The game doesn't check this and would crash. A Sim without a neighbor is a broken save.
            if (neighborA == 0 || neighborB == 0) {
                throw Stop{Outcome::Error, "Sim has no neighbor", std::to_string(from) + " " + std::to_string(to)};
            }
            foundNeighbor = &world().neighborRelationship(neighborA, neighborB);
        } else {
            found = &world().relationship(from, to);
        }
    }

    const auto access = [&](auto& values) {
        if (values.size() <= variable) {
            if (flags & kRelationshipFailIfMissing) {
                return false;
            }
            values.resize(variable + 1u, 0);
        }
        const auto valueData = static_cast<std::uint16_t>(o[9] | o[10] << 8);
        if (flags & kRelationshipWrite) {
            values[variable] = read(o[8], valueData, f);
        } else {
            write(o[8], valueData, f, static_cast<std::int16_t>(values[variable]));
        }
        return true;
    };
    return foundNeighbor != nullptr ? access(*foundNeighbor) : access(*found);
}

// Change Outfit. Always true. Byte 0 is flags, owner byte 9 / data 10-11 the Sim, byte 8 the outfit
// category (flag 0x04: owner byte 1 / data 2-3). The source GUID: flag 0x01 the stack object's type,
// 0x02 bytes 4-7, 0x40 temps 0 (low) and 1 (high). Flag 0x20 clears it (person data 0x77-0x78).
// A Sim with age data dresses from a working copy: flag 0x10 renews it from the Sim's own (clearing
// the source GUID), a source's outfit goes onto it, and the source GUID is kept unless the Sim's own.
// With a top and bottom or a full body for the category, person data 0x08 takes the outfit number.
// Flag 0x08 then writes the copy back into the Sim's age data.
bool Execution::changeOutfit(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint8_t kFromStackObject = 0x01, kGuidInOperands = 0x02, kCategoryFromValue = 0x04, kCommit = 0x08,
                           kRenewCopy = 0x10, kClearSource = 0x20, kGuidFromTemps = 0x40;
    constexpr std::size_t kCurrentOutfit = 0x08, kSourceGuidLow = 0x77, kSourceGuidHigh = 0x78;
    const auto& o = in.operands;
    const std::uint8_t flags = o[0];
    const std::int16_t simId = read(o[9], static_cast<std::uint16_t>(o[10] | o[11] << 8), f);
    SimObject* sim = world().findIncludingRemoved(simId);
    if (sim == nullptr) {
        throw Stop{Outcome::Error, "invalid object id", std::to_string(simId)};
    }
    if (!sim->isPerson()) {
        throw Stop{Outcome::Error, "object referred to must be a person", std::to_string(simId)};
    }
    SimObject::OutfitChange change;
    if (flags & kFromStackObject) {
        if (const SimObject* stack = world().findIncludingRemoved(stackObject())) {
            change.sourceGuid = stack->definition.guid();
        }
    } else if (flags & kGuidInOperands) {
        change.sourceGuid = static_cast<std::uint32_t>(o[4] | o[5] << 8 | o[6] << 16) | static_cast<std::uint32_t>(o[7]) << 24;
    } else if (flags & kGuidFromTemps) {
        change.sourceGuid = static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[1])) << 16 |
                            static_cast<std::uint16_t>(thread_.temps[0]);
    }
    change.category = (flags & kCategoryFromValue) ? read(o[1], static_cast<std::uint16_t>(o[2] | o[3] << 8), f)
                                                   : static_cast<std::int16_t>(o[8]);
    if (flags & kClearSource) {
        personData(*sim, kSourceGuidLow) = 0;
        personData(*sim, kSourceGuidHigh) = 0;
    }
    // Without age data the game changes nothing more.
    const ObjectType* type = code_.objectType(sim->definition.guid());
    const auto* outfits = type != nullptr ? code_.ageData(type->group) : nullptr;
    if (outfits == nullptr) {
        return true;
    }
    // The Sim keeps a working copy of its outfits from its load. Flag 0x10 makes it anew.
    if (flags & kRenewCopy) {
        personData(*sim, kSourceGuidLow) = 0;
        personData(*sim, kSourceGuidHigh) = 0;
    }
    if (const auto& build = world().outfitBuild()) {
        const auto built = build(*sim, {change.sourceGuid.value_or(0), (flags & kRenewCopy) != 0, (flags & kCommit) != 0});
        if (built) {
            if (change.sourceGuid && built->sourceFound) {
                const std::uint32_t kept = *change.sourceGuid != sim->definition.guid() ? *change.sourceGuid : 0;
                personData(*sim, kSourceGuidLow) = static_cast<std::int16_t>(kept & 0xFFFF);
                personData(*sim, kSourceGuidHigh) = static_cast<std::int16_t>(kept >> 16);
            }
            if (hasClothesFor(built->lists, change.categoryFlag())) {
                personData(*sim, kCurrentOutfit) = change.category;
                sim->outfitChange = change;
                sim->wornOutfit = change.category;
            }
            return true;
        }
    }
    if (change.sourceGuid) {
        diag::warnOnce("Change Outfit: an outfit from a source is only worn in the app, which builds the clothes");
        return true;
    }
    // A category with no clothes leaves the Sim as it is. A Sim that aged here is checked in its new
    // age's lists.
    const auto aged = world().agedOutfitLists.find(sim->definition.guid());
    if (!hasClothesFor(aged != world().agedOutfitLists.end() ? aged->second : filledOutfitLists(*outfits), change.categoryFlag())) {
        return true;
    }
    personData(*sim, kCurrentOutfit) = change.category;
    sim->outfitChange = change;
    sim->wornOutfit = change.category;
    return true;
}

// Age makes me operand 0's life stage at once and is true: 0 adult, 1 child, 2 toddler, 3 teen,
// 4 elder, 0x0D baby, 0x0E young adult (19 years with person data 0xAF), others nothing. Person data
// 0x3A gets the stage's years and 0x77-0x78 (outfit source GUID) is cleared. What my slots hold goes
// back into the same slots on the new body, built from the new age's data: each leaves its slot and
// is put back as the game's object moves do (see leaveSpot and putIntoSlot).
bool Execution::age(const bhav::Instruction& in) {
    constexpr std::size_t kOutfitSourceLow = 0x77, kOutfitSourceHigh = 0x78;
    if (!me().isPerson()) {
        throw Stop{Outcome::Error, "primitive not supported for this type of object", hex(kAgeOpcode, 4)};
    }
    // The years, and the age flag the scene dresses the Sim for (none for a baby, whose age data
    // the game leaves as it is).
    std::int16_t years = 0;
    std::optional<std::uint32_t> ageFlag;
    switch (in.operands[0]) {
    case 0x00: years = 19; ageFlag = 0x08; break;
    case 0x01: years = 3; ageFlag = 0x02; break;
    case 0x02: years = 2; ageFlag = 0x01; break;
    case 0x03: years = 16; ageFlag = 0x04; break;
    case 0x04: years = 51; ageFlag = 0x10; break;
    case 0x0D: years = 0; break;
    case 0x0E: years = 19; ageFlag = 0x40; break;
    default: return true;
    }
    SimObject& sim = me();
    std::int16_t& youngAdult = personData(sim, kYoungAdultPersonData);
    std::int16_t& sourceLow = personData(sim, kOutfitSourceLow);
    std::int16_t& sourceHigh = personData(sim, kOutfitSourceHigh);
    std::int16_t& ageYears = personData(sim, kNewAgePersonData);
    std::vector<std::pair<std::int16_t, std::int16_t>> held;  // (slot, object id)
    for (std::size_t i = 0; i < sim.slots.size(); ++i) {
        if (SimObject* object = sim.slots[i] != 0 ? world().find(sim.slots[i]) : nullptr) {
            held.emplace_back(static_cast<std::int16_t>(i), object->id);
            leaveSpot(*object, false);
        }
    }
    // The new age's data becomes the Sim's own at once, so a Change Outfit right after reads it.
    if (ageFlag) {
        const auto& build = world().ageDataBuild();
        auto lists = build ? build(sim, *ageFlag) : std::nullopt;
        if (lists) {
            world().agedOutfitLists[sim.definition.guid()] = std::move(*lists);
        }
        if (lists || !build) {
            sim.newAge = *ageFlag;
        }
        // The new body walks by its own set.
        sim.walkSets.clear();
        sim.walkEntry = kOwnRunEntry;
    }
    youngAdult = in.operands[0] == 0x0E ? 1 : 0;
    sourceLow = 0;
    sourceHigh = 0;
    ageYears = years;
    for (const auto& [slot, id] : held) {
        if (SimObject* object = world().find(id); object != nullptr && static_cast<std::size_t>(slot) < sim.slots.size()) {
            putIntoSlot(*object, sim, slot);
        }
    }
    return true;
}

// Operands: bytes 4-5 whose (0 mine, 1 the stack object's), bytes 6-7 search type (0-2, which all
// sort the same motives). Temps 0-4 get the five lowest motives, lowest first. Motives less than
// 0.01 apart count as equal, and the game's sort doesn't keep those in order.
bool Execution::findWorstMotives(const bhav::Instruction& in) {
    const auto& o = in.operands;
    const auto whose = static_cast<std::uint16_t>(o[4] | o[5] << 8);
    const auto type = static_cast<std::uint16_t>(o[6] | o[7] << 8);
    SimObject* sim = whose == 1 ? world().findIncludingRemoved(stackObject()) : whose == 2 ? nullptr : &me();
    if (sim == nullptr || !sim->isPerson()) {
        throw Stop{Outcome::Error, "Find 5 Worst Motives needs a person", std::to_string(whose)};
    }
    if (type > 2) {
        throw Stop{Outcome::Error, "search type is invalid", std::to_string(type)};
    }
    std::array<std::uint8_t, kWorstMotiveCandidates.size()> order = kWorstMotiveCandidates;
    gameQsort(order.begin(), order.end(), [&](std::uint8_t a, std::uint8_t b) {
        const double difference = static_cast<double>(motive(*sim, a)) - static_cast<double>(motive(*sim, b));
        return difference < -0.01 ? -1 : difference > 0.01 ? 1 : 0;
    });
    for (std::size_t i = 0; i < kWorstMotiveCount; ++i) {
        thread_.temps[i] = order[i];
    }
    return true;
}

// True when one of my interactions runs on the stack object: it is among the objects I use, the
// ones whose use count (object data 0x3E) my interactions raised. Other trees on my stack don't
// count, so a pie menu test run on an object doesn't make me its user ("Join" on a chess board).
bool Execution::testSimInteractingWith() {
    if (!me().isPerson()) {
        throw Stop{Outcome::Error, "primitive not supported for this type of object", hex(kTestSimInteractingWithOpcode, 4)};
    }
    // My own interactions, also when a check tree asks on a thread of its own.
    const std::int16_t target = stackObject();
    const auto& frames = me().thread.frames;
    return std::any_of(frames.begin(), frames.end(), [target](const Frame& frame) { return frame.inUseList && frame.runningOnId == target; });
}

// Follow Sim does nothing in this game build: false for Sims, unsupported for other objects.
bool Execution::followSim() {
    if (!me().isPerson()) {
        throw Stop{Outcome::Error, "primitive not supported for this type of object", hex(kFollowSimOpcode, 4)};
    }
    return false;
}

// Set Motive Change (Sims only). Byte 3 bit 0 clears all of my motive changes. Otherwise it adds a
// change for motive byte 2: a rate per Sim hour (owner byte 0, data bytes 4-5) up to a limit
// (owner byte 1, data bytes 6-7). With byte 3 bit 1 the motive also stops decaying by itself:
// its daily rate (person data) is set to 0.
bool Execution::setMotiveChange(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    SimObject& sim = me();
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "primitive not supported for this type of object", hex(kSetMotiveChangeOpcode, 4)};
    }
    if (o[3] & 0x01) {
        sim.motiveChanges.clear();
        return true;
    }
    const std::uint8_t motive = o[2];
    static constexpr std::array<std::uint8_t, 9> kChangeableMotives{0, 1, 5, 6, 7, 8, 9, 14, 15};
    if (std::find(kChangeableMotives.begin(), kChangeableMotives.end(), motive) == kChangeableMotives.end()) {
        throw Stop{Outcome::Error, "motive number out of range", std::to_string(motive)};
    }
    const std::int16_t rate = read(o[0], static_cast<std::uint16_t>(o[4] | o[5] << 8), f);
    const std::int16_t limit = read(o[1], static_cast<std::uint16_t>(o[6] | o[7] << 8), f);
    // A limit of ours, so a script adding changes every tick can't grow the list without end.
    constexpr std::size_t kMaxMotiveChanges = 64;
    if (sim.motiveChanges.size() >= kMaxMotiveChanges) {
        diag::warnOnce("motives: more than 64 motive changes at once drops the oldest");
        sim.motiveChanges.erase(sim.motiveChanges.begin());
    }
    if (o[3] & 0x02) {
        sim.personData[motiveRateField(motive)] = 0;
    }
    sim.motiveChanges.push_back({motive, rate / kTicksPerSimHour, static_cast<float>(limit)});
    return true;
}

bool Execution::satisfyWant(const content::WantDefinition& def, std::int16_t neighbor, swaf::Want request, std::int16_t value) {
    // A pet (species not 0) has no wants.
    if (world().neighbor(neighbor) == nullptr || world().neighborPersonValue(neighbor, kSpeciesPersonData) != 0) {
        return false;
    }
    request.id = static_cast<std::uint16_t>(neighbor);
    swaf::Want record = request;
    record.version = 10;
    record.tail = {0, 0, 0};
    const bool queued = world().wantsState().queue.contains(neighbor);
    auto& wants = world().neighborWants(neighbor);
    auto& fears = world().neighborFears(neighbor);
    bool satisfied = false, listsSaved = queued;
    std::int64_t points = 0, influence = 0;
    // The record keeps the numbers of the last want it met, and the Sim gets them all.
    const auto meet = [&](const swaf::Want& met) {
        record.tail[1] = met.tail.size() > 1 ? met.tail[1] : 0;
        record.tail[2] = met.tail.size() > 2 ? met.tail[2] : 0;
        points += record.tail[1];
        influence += record.tail[2];
    };
    const swaf::Want* lifetime = world().lifetimeWant(neighbor);
    const bool lifetimeMet = lifetime != nullptr && recordTime(*lifetime) == 0 && wantMatches(*lifetime, request, def.op);
    if (lifetimeMet) {
        meet(*lifetime);
        satisfied = true;
    }
    auto& list = def.isFear ? fears : wants;
    for (std::size_t at = 0; at < list.size(); ++at) {
        swaf::Want& w = list[at];
        if (w.guid == 0 || !wantMatches(w, request, def.op)) {
            continue;
        }
        if (!std::exchange(listsSaved, true)) {
            saveWantsForRefill(world(), neighbor);
        }
        meet(w);
        w = {};
        forgetWantPlace(world(), neighbor, at, def.isFear);
        ++world().wantsState().satisfied[neighbor][at + (def.isFear ? 1000 : 0)];
        satisfied = true;
    }
    const swaf::Want recorded = record;
    addWantHistory(world(), neighbor, std::move(record));
    if (lifetimeMet) {
        swaf::Want met = *lifetime;
        met.tail.resize(std::max<std::size_t>(met.tail.size(), 3));
        met.tail[0] = wantHistory(world(), neighbor).time;
        world().setLifetimeWant(neighbor, std::move(met));
    }
    // Far past any score, so that a broken save's numbers can't overflow the sums.
    constexpr std::int64_t kMost = 1000000;
    WantScore score{static_cast<std::int32_t>(std::clamp(points, -kMost, kMost)), static_cast<std::int32_t>(std::clamp(influence, -kMost, kMost))};
    if (satisfied) {
        giveWantPoints(neighbor, score);
        queueWantRefill(world(), neighbor, 3);
    } else {
        score = {def.score, def.influence};
    }
    runWantFeedback(def, neighbor, recorded, satisfied, score, value);
    return satisfied;
}

// Want Satisfy: satisfies the Sim's current wants that match. Operands:
//   byte 0, 1-2  the Sim (owner, data): an object id, or a neighbor id with flag bit 0
//   bytes 3-6    want GUID
//   byte 7, 8-9  argument (owner, data), what it is depends on the want
//   byte 10, 11-12 value (owner, data)
//   byte 13      flags: bit 0 the Sim is a neighbor id, bit 1 a Sim argument is a neighbor id
// Every satisfy goes into the want history the want trees read. True when a want (a fear, for a
// fear) or the Sim's lifetime want matched. A want leaves an empty place, and the lifetime want stays
// with the time it was met. The Sim gets their aspiration points and influence and is queued for new
// wants, and the definition's feedbackTree shows the score.
bool Execution::wantSatisfy(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    if (!world().neighbors() || !world().hasWantDefinitions()) {
        throw Stop{Outcome::Unsupported, "Want Satisfy needs the neighborhood and the want definitions", ""};
    }
    const std::uint8_t flags = o[13];
    const std::int16_t sim = toNeighbor(read(o[0], static_cast<std::uint16_t>(o[1] | o[2] << 8), f), flags & 0x01);
    const std::uint32_t guid = static_cast<std::uint32_t>(o[3] | o[4] << 8 | o[5] << 16) | static_cast<std::uint32_t>(o[6]) << 24;
    const content::WantDefinition* def = world().wantDefinition(guid);
    if (def == nullptr) {
        throw Stop{Outcome::Error, "data number out of range", hex(guid, 8)};
    }
    const std::int16_t argument = read(o[7], static_cast<std::uint16_t>(o[8] | o[9] << 8), f);
    const std::int16_t value = read(o[10], static_cast<std::uint16_t>(o[11] | o[12] << 8), f);

    // The request the Sim's wants are compared with.
    swaf::Want request;
    request.guid = guid;
    request.type = static_cast<std::uint8_t>(def->argument);
    request.value = value;
    switch (def->argument) {
    case content::WantArgument::None:
        request.value = argument;
        break;
    case content::WantArgument::Sim:
        request.argument = toNeighbor(argument, flags & 0x02);
        break;
    case content::WantArgument::Object:
    case content::WantArgument::Category:
        // Category wants are satisfied with an object. Its type decides the category.
        request.type = static_cast<std::uint8_t>(content::WantArgument::Object);
        // Wants name a multi-tile object by its master.
        request.argument = 0;
        if (argument != 0) {
            const std::uint32_t own = objectGuid(argument);
            const ObjectType* part = code_.objectType(own);
            request.argument = static_cast<std::int32_t>(part != nullptr ? code_.catalogType(*part).definition.guid() : own);
        }
        break;
    case content::WantArgument::Skill:
        request.argument = argument;
        break;
    case content::WantArgument::Career:
    case content::WantArgument::Badge:
        request.argument = static_cast<std::int32_t>(objectGuid(argument));
        break;
    }

    return satisfyWants(*def, sim, request, value);
}

bool Execution::satisfyWants(const content::WantDefinition& def, std::int16_t neighbor, const swaf::Want& request, std::int16_t value) {
    if (def.simArrayTree.empty()) {
        return satisfyWant(def, neighbor, request, value);
    }
    for (const std::int16_t listed : wantSimList(def.simArrayTree, neighbor)) {
        satisfyWant(def, listed, request, value);
    }
    return false;
}

// The Sims a want's Sim list tree lists for `sim` (neighbor ids). The tree is one of the "Wants -
// Check Trees" object's, found by name as Run Tree by Name finds it. It runs at once on the lot's
// "Wants - Controller", on its temps, with the Sim as param 0. When it is true, the list is array 0
// of the object whose id it left in temp 0. Without either object, the tree or that array, no Sims.
std::vector<std::int16_t> Execution::wantSimList(const std::string& treeName, std::int16_t sim) {
    constexpr std::uint32_t kWantsControllerGuid = 0x6D9E58F0, kWantsCheckTreesGuid = 0x8D92DD2E;
    SimObject* controller = world().nextAfter(0, [](const SimObject& s) { return s.definition.guid() == kWantsControllerGuid; });
    const ObjectType* checkTrees = code_.objectType(kWantsCheckTreesGuid);
    if (controller == nullptr || checkTrees == nullptr || treeName.empty()) {
        return {};
    }
    const std::uint32_t group = checkTrees->group;
    std::optional<std::uint16_t> tree;
    for (const std::uint32_t g : {group, code_.semiGlobalGroup(group), kGlobalGroup}) {
        if ((tree = code_.behaviorByName(g, treeName))) {
            break;
        }
    }
    if (!tree) {
        return {};
    }
    const std::array<std::int16_t, 4> args{sim, 0, 0, 0};
    const RunResult r = runOnObject(*controller, group, *tree, controller->id, args);
    if (r.outcome == Outcome::Unsupported || r.outcome == Outcome::MissingCode) {
        throw Stop{r.outcome, r.reason, r.detail};
    }
    if (r.outcome != Outcome::True) {
        return {};
    }
    const SimObject* list = world().find(controller->thread.temps[0]);
    if (list == nullptr || list->arrays.empty()) {
        return {};
    }
    return list->arrays[0];
}

// Adds a satisfied want's influence to a Sim's person data. The points (person data
// 0xB2) stay between the points kept (0xB1) and the most its influence level (0xB0, 0 to 4) holds.
// The Boundless Influence perk multiplies what is gained by the Business Rewards Tuning's number.
template <typename Values>
void Execution::giveInfluence(Values& values, std::int16_t neighbor, std::int32_t influence) {
    constexpr std::size_t kLevel = 0xB0, kKept = 0xB1, kPoints = 0xB2;
    std::int64_t gained = influence;
    if (influence > 0 && business_perks::has(world(), neighbor, "Boundless Influence")) {
        const auto* tuning = code_.constants(kGlobalGroup, business_perks::kTuning);
        gained *= tuning != nullptr && tuning->size() > business_perks::kBoundlessFactor ? (*tuning)[business_perks::kBoundlessFactor] : 1;
    }
    const int level = std::clamp<int>(values[kLevel], 0, 4);
    const content::TuningCurve* levels = world().influenceLevels();
    const float holds = levels != nullptr ? levels->inverse().at(static_cast<float>(level + 1)) : static_cast<float>((level + 1) * 15);
    const auto most = static_cast<std::int64_t>(std::clamp(holds, 0.0f, 32767.0f));
    // BUGFIX: the game keeps the sum in 16 bits before it limits it, so a lifetime want's 10,000 points
    // times 5 turned negative and took the Sim's influence away.
    const std::int64_t sum = std::max<std::int64_t>(values[kPoints] + gained, values[kKept]);
    values[kPoints] = static_cast<std::int16_t>(std::max<std::int64_t>(std::min(sum, most), 0));
    values[kLevel] = static_cast<std::int16_t>(level);
}

// A satisfied want's aspiration points and influence. The score (person data 0xA2, in tens) stays within the age's
// levels, or -1000..16000 for an age without them, unless person data 0xC1 holds it. Person data 0xA0
// follows as its level on -100..100. The lifetime total (person data 0xA1) stays within 0..32767.
void Execution::giveWantPoints(std::int16_t neighbor, WantScore given) {
    const std::int32_t points = given.points;
    constexpr std::size_t kLifeStage = 0x3A, kLevel = 0xA0, kLifetime = 0xA1, kScore = 0xA2, kHeld = 0xC1;
    constexpr std::int32_t kDefaultLowest = -1000, kDefaultHighest = 16000, kMostLifetime = 32767;
    const auto give = [&](auto& values) {
        if (values.size() <= kHeld) {
            return;
        }
        if (values[kHeld] == 0) {
            const auto& ages = world().wantDefinitions()->aspirationLevels;
            const auto age = ages.find(wantAgeCode(values[kLifeStage]));
            const std::int32_t lowest = age != ages.end() ? age->second.front() : kDefaultLowest;
            const std::int32_t highest = age != ages.end() ? age->second.back() : kDefaultHighest;
            const std::int32_t score = std::clamp(values[kScore] * 10 + points, lowest, highest) / 10;
            values[kScore] = static_cast<std::int16_t>(score);
            values[kLevel] = static_cast<std::int16_t>(age != ages.end() ? aspirationLevel(age->second, score * 10) : 0);
        }
        values[kLifetime] = static_cast<std::int16_t>(std::clamp(values[kLifetime] + points / 10, 0, kMostLifetime));
        giveInfluence(values, neighbor, given.influence);
    };
    if (SimObject* sim = world().find(world().neighborData(neighbor, 0).value_or(0))) {
        give(sim->personData);
    } else if (auto* saved = world().neighborPersonData(neighbor)) {
        give(*saved);
    }
}

// Generic call 0x27. A neighbor need not be on the lot.
void Execution::recalcWants() {
    // What temp 0 asks for my own wants. 10 more asks it for a neighbor's. The game does nothing for
    // other modes, but for 8, its cheat that offers wants without their checks, which no script uses.
    enum : std::int16_t { kRefill = 0, kClearHistory = 1, kSetLevel = 2, kSetScore = 3, kVerify = 4, kSetClock = 5, kMoveClock = 6, kLifetimeWant = 7 };
    constexpr std::int32_t kHour = 3600;
    const std::int16_t mode = thread_.temps[0];
    const bool mine = mode < 10;
    std::int16_t neighbor = 0;
    if (mine) {
        if (!me().isPerson()) {
            throw Stop{Outcome::Error, "not a person", ""};
        }
        neighbor = world().neighborIdOf(me());
    } else {
        neighbor = thread_.temps[1];
        if (const auto* ids = world().neighbors(); ids == nullptr || !ids->contains(neighbor)) {
            throw Stop{Outcome::Error, "neighbor not found", std::to_string(neighbor)};
        }
    }
    const std::int16_t value = thread_.temps[mine ? 1 : 2];
    const int asked = mine ? mode : mode - 10;
    if (asked == kSetLevel || asked == kSetScore) {
        setAspirationScore(mine ? &me() : nullptr, neighbor, asked == kSetLevel ? value : value * 10, asked == kSetLevel);
        return;
    }
    if (neighbor == 0) {
        return;
    }
    const WantContext context{world(), code_, *vm, gameEdition(globals_)};
    switch (asked) {
    case kRefill:
        // The value says how much goes (see WantsState::queue).
        queueWantRefill(world(), neighbor, value >= 0 && value <= 3 ? value : 0);
        break;
    case kClearHistory:
        clearWantHistory(context, neighbor);
        break;
    case kVerify:
        verifyWants(context, neighbor);
        break;
    case kSetClock:
        if (value > 0) {
            setWantClock(world(), neighbor, value * kHour);
        }
        break;
    case kMoveClock:
        moveWantClock(world(), neighbor, value * kHour);
        break;
    case kLifetimeWant:
        newLifetimeWant(context, neighbor,
                        value == 1   ? LifetimeWantPick::Next
                        : value == 2 ? LifetimeWantPick::NextUnchecked
                                     : LifetimeWantPick::Random);
        break;
    default:
        break;
    }
}

// Sets a Sim's aspiration score, unless person data 0xC1 holds it. `sim` is the Sim when known, else
// the neighbor's on the lot, and a neighbor elsewhere has its saved person data set. As a level (asLevel) the value
// is kept within -100..100 and becomes person data 0xA0, and the score (person data 0xA2, in tens)
// is the one that level stands for. Otherwise the value is the score in points, kept within
// -327680..327670, and its level follows. An age without levels gets 0 for the other.
void Execution::setAspirationScore(SimObject* sim, std::int16_t neighbor, std::int32_t value, bool asLevel) {
    if (sim == nullptr) {
        sim = world().nextAfter(0, [&](const SimObject& o) { return o.isPerson() && world().neighborIdOf(o) == neighbor; });
    }
    if (sim != nullptr) {
        giveAspiration(world().wantDefinitions(), sim->personData, value, asLevel);
    } else if (auto* saved = world().neighborPersonData(neighbor)) {
        giveAspiration(world().wantDefinitions(), *saved, value, asLevel);
    }
}

// Runs a want's feedbackTree (a "Wants - Check Trees" tree, by name) at once on the lot's "Wants -
// Controller" for a Sim on the lot, on every satisfy. A failing tree only loses its feedback. Params:
// 0 the Sim's neighbor id, 1-2 the want GUID (low, high), 3 the Sim it is about (neighbor id, else 0),
// 4-5 the object, career or badge GUID it is about, 6-7 the record's argument and value, 8 1 when a
// want matched, 9 the aspiration points, 10 the definition's level, 11-12 the score before the points and its
// level on -100..100, 13 the primitive's value, 14 the influence. Without a match the points and the
// influence are the definition's own.
void Execution::runWantFeedback(const content::WantDefinition& def, std::int16_t neighbor, const swaf::Want& record, bool satisfied, WantScore score,
                                std::int16_t value) {
    constexpr std::uint32_t kWantsControllerGuid = 0x6D9E58F0, kWantsCheckTreesGuid = 0x8D92DD2E;
    constexpr std::size_t kLifeStage = 0x3A, kScore = 0xA2;
    SimObject* sim = world().find(world().neighborData(neighbor, 0).value_or(0));
    SimObject* controller = world().nextAfter(0, [](const SimObject& s) { return s.definition.guid() == kWantsControllerGuid; });
    const ObjectType* checkTrees = code_.objectType(kWantsCheckTreesGuid);
    if (def.feedbackTree.empty() || sim == nullptr || controller == nullptr || checkTrees == nullptr || sim->personData.size() <= kScore) {
        return;
    }
    std::optional<std::uint16_t> tree;
    for (const std::uint32_t g : {checkTrees->group, code_.semiGlobalGroup(checkTrees->group), kGlobalGroup}) {
        if ((tree = code_.behaviorByName(g, def.feedbackTree))) {
            break;
        }
    }
    if (!tree) {
        return;
    }
    const std::int32_t before = sim->personData[kScore] * 10 - (satisfied ? score.points : 0);
    const auto& ages = world().wantDefinitions()->aspirationLevels;
    const auto age = ages.find(wantAgeCode(sim->personData[kLifeStage]));
    const auto kind = static_cast<content::WantArgument>(record.type);
    const bool longArgument = kind == content::WantArgument::Object || kind == content::WantArgument::Career || kind == content::WantArgument::Badge;
    const auto low = [](std::int32_t v) { return static_cast<std::int16_t>(v & 0xFFFF); };
    const auto high = [](std::int64_t v) { return static_cast<std::int16_t>(static_cast<std::uint32_t>(v) >> 16); };
    const std::array<std::int16_t, 15> params{
        neighbor,
        low(static_cast<std::int32_t>(record.guid)),
        high(record.guid),
        kind == content::WantArgument::Sim ? low(record.argument) : std::int16_t{0},
        longArgument ? low(record.argument) : std::int16_t{0},
        longArgument ? high(record.argument) : std::int16_t{0},
        low(record.argument),
        record.value,
        static_cast<std::int16_t>(satisfied ? 1 : 0),
        low(score.points),
        static_cast<std::int16_t>(def.level),
        low(before / 10),
        low(age != ages.end() ? aspirationLevel(age->second, before) : 0),
        value,
        low(score.influence),
    };
    const RunResult r = runOnObject(*controller, checkTrees->group, *tree, controller->id, params);
    if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
        diag::warnOnce("a want's feedback tree stopped: " + def.feedbackTree + ": " + r.reason);
    }
}

// A Sim reference as a neighbor id: an object id turned into its Sim's neighbor id, or a
// neighbor id checked to exist. Not a Sim (or an unknown neighbor) is an error.
std::int16_t Execution::toNeighbor(std::int16_t id, bool isNeighborId) {
    std::int16_t neighbor = 0;
    if (isNeighborId) {
        neighbor = world().neighbors()->contains(id) ? id : 0;
    } else {
        const SimObject* object = world().find(id);
        if (object == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference", std::to_string(id)};
        }
        neighbor = world().neighborIdOf(*object);
    }
    if (neighbor == 0) {
        throw Stop{Outcome::Error, "object referred to must be a person", std::to_string(id)};
    }
    return neighbor;
}

std::uint32_t Execution::objectGuid(std::int16_t id) {
    const SimObject* object = world().find(id);
    if (object == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(id)};
    }
    return object->definition.guid();
}

// Whether a Sim's want is satisfied by the request. An argument of 0 in the want accepts any.
bool Execution::wantMatches(const swaf::Want& want, const swaf::Want& request, content::WantOperator op) const {
    return sim::wantMatches(want, request, op, [this](std::uint32_t guid) {
        const ObjectType* type = code_.objectType(guid);
        return type != nullptr ? static_cast<std::int32_t>(code_.catalogType(*type).definition.field(kWantCategoryField)) : -1;
    });
}

} // namespace ts2::sim::vm_detail
