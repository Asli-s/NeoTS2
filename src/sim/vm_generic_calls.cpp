// Generic Sims Calls about families, their clothes, the game speed and starting objects over.
#include "sim/vm_execution.hpp"
#include "sim/clock.hpp"
#include "sim/clothing_token.hpp"
#include "sim/lot_businesses.hpp"

#include "formats/propset.hpp"

#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim::vm_detail {

namespace {

constexpr std::uint8_t kJoinFunds = 0x05, kSetGlobal1F = 0x0E, kTravelToLot = 0x11, kGameSpeed = 0x12, kTravelToFamilyHome = 0x13,
                       kMakeSpouse = 0x16, kFamilyAtLot = 0x24, kZits = 0x29, kAddOutfitObject = 0x3D, kScaledPersonData = 0x42,
                       kFitsWhereItStands = 0x44, kTakeBoughtClothes = 0x46, kRemappedLot = 0x4A, kWorkOutfitFits = 0x4C, kStartOver = 0x4F,
                       kAddOutfit = 0x52, kOwnsOutfit = 0x53, kOutfitExists = 0x54;

// The age flag an outfit is made for, from a Sim's years (person data 0x3A). A human of an adult's
// years with person data 0xAF set is a young adult.
std::uint32_t ageFlagOf(const SimObject& sim) {
    const std::int16_t years = sim.personData[kNewAgePersonData];
    if (years == -1 || (years >= 19 && years <= 50 && sim.personData[kYoungAdultPersonData] != 0 && sim.personData[kSpeciesPersonData] == 0)) {
        return 0x40;
    }
    return years >= 51 ? 0x10 : years >= 19 ? 0x08 : years >= 16 ? 0x04 : years >= 3 ? 0x02 : years == 2 ? 0x01 : years == 1 ? 0x20 : 0xFFFFFFFFu;
}

// Two 16-bit temps as one number, the high half first.
std::uint32_t joined(std::int16_t high, std::int16_t low) {
    return static_cast<std::uint32_t>(static_cast<std::uint16_t>(high)) << 16 | static_cast<std::uint16_t>(low);
}

} // namespace

void Execution::giveBeachJewelry() {
    const SimObject* sim = world().findIncludingRemoved(thread_.temps[0]);
    const auto& jewelry = world().beachJewelry();
    if (sim == nullptr || !sim->isPerson() || !jewelry) {
        return;
    }
    const auto family = static_cast<std::uint32_t>(std::int32_t{sim->personData[kFamilyPersonData]});
    if (!world().hasFamily(family)) {
        return;
    }
    for (const std::int16_t index : {thread_.temps[1], thread_.temps[2]}) {
        if (const auto piece = index >= 0 ? jewelry(static_cast<std::size_t>(index)) : std::nullopt) {
            world().addToFamilyWardrobe(family, *piece);
        }
    }
}

// Generic Sims Call 0x3B: a plastic surgery that went wrong gives me one of the game's botched faces. A
// Sim without a character file of its own keeps its face, and the call is true. A pet's is false.
bool Execution::failedSurgery() {
    const SimObject& self = me();
    if (!self.isPerson()) {
        return false;
    }
    if (const auto& hasFile = world().hasCharacterFile(); hasFile && !hasFile(world().neighborIdOf(self))) {
        return true;
    }
    if (self.personData[kSpeciesPersonData] != 0) {
        return false;
    }
    const auto& surgery = world().failedSurgery();
    return !surgery || surgery(self);
}

std::optional<bool> Execution::familyAndClothesCall(std::uint8_t call) {
    auto& temps = thread_.temps;
    switch (call) {
    case kJoinFunds: return addFamilyWorthToFunds();
    case kSetGlobal1F: globals_[0x1F] = temps[0]; return true;
    case kTravelToLot: return goToLot(temps[0], 0);
    case kGameSpeed: return setGameSpeed();
    case kTravelToFamilyHome: return goHome(world().transitionsEnabled() ? static_cast<std::int16_t>(familyOfNeighbor(temps[0])) : std::int16_t{0});
    case kMakeSpouse: {
        const std::int16_t a = temps[0], b = temps[1];
        for (const std::int16_t id : {a, b}) {
            if (world().neighbor(id) == nullptr) {
                throw Stop{Outcome::Error, "neighbor not found", std::to_string(id)};
            }
        }
        world().setFamilyTie(a, b, famt::TieType::Spouse);
        return true;
    }
    case kFamilyAtLot: {
        const auto family = world().familyAtHomeOn(temps[0]);
        temps[1] = family ? static_cast<std::int16_t>(*family) : std::int16_t{-1};
        return true;
    }
    case kZits: return setZits();
    case kAddOutfitObject: return addOutfitObjectToFamily();
    case kScaledPersonData: return setScaledPersonData();
    case kFitsWhereItStands: {
        SimObject* object = world().findIncludingRemoved(stackObject());
        if (object == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        return fitsWhereItStands(*object);
    }
    case kTakeBoughtClothes: return takeBoughtClothes();
    case kRemappedLot: {
        const auto& lots = world().lotRemap();
        const auto it = lots.find(static_cast<std::uint32_t>(std::int32_t{temps[0]}));
        temps[1] = it != lots.end() ? static_cast<std::int16_t>(it->second) : std::int16_t{-1};
        return true;
    }
    case kWorkOutfitFits: return workOutfitFits();
    case kStartOver:
        if (const SimObject* object = world().findIncludingRemoved(temps[0]); object != nullptr && startOver) {
            startOver(object->id);
        }
        return true;
    case kAddOutfit:
    case kOwnsOutfit: {
        const scenegraph::Link outfit = outfitInTemps();
        const std::uint32_t family = familyOfNeighbor(temps[1]);
        if (call == kOwnsOutfit) {
            return world().familyWardrobeHas(family, outfit);
        }
        world().addToFamilyWardrobe(family, outfit);
        return true;
    }
    case kOutfitExists: return outfitExists(outfitInTemps());
    default: return std::nullopt;
    }
}

// The clothes on shopping token number temp 0 of the lot's inventory, as their buyer pays. With temp 1
// at 0 they join the wardrobe of the buyer's household, and one it already has is left out. Otherwise I
// put them on, as a shopper who isn't played. Temp 1 becomes how many didn't join a wardrobe, and temps
// 2 and 3 what those cost the shop, in ten thousands and the rest, which the script pays its owner.
// False for a token without clothes.
bool Execution::takeBoughtClothes() {
    constexpr std::int32_t kTenThousand = 10000;
    auto& temps = thread_.temps;
    const auto lot = world().lotNumber();
    const Inventory* inventory = lot ? world().inventory(InventoryKind::Lot, *lot) : nullptr;
    const std::int32_t index = temps[0] - 1;
    if (inventory == nullptr || index < 0 || static_cast<std::size_t>(index) >= inventory->singular.size()) {
        return false;
    }
    const auto& token = inventory->singular[static_cast<std::size_t>(index)];
    const auto purchase = token ? readClothingToken(*token) : std::nullopt;
    if (!purchase || purchase->pieces.empty()) {
        return false;
    }
    std::vector<scenegraph::Link> found;
    for (const auto& piece : purchase->pieces) {
        if (outfitExists(piece)) {
            found.push_back(piece);
        }
    }
    std::int32_t joined = 0;
    if (temps[1] != 0) {
        if (!found.empty()) {
            me().boughtClothes.push_back({purchase->choice.category, std::move(found)});
        }
    } else {
        const auto* data = world().neighbor(purchase->choice.buyer) != nullptr ? world().livePersonData(purchase->choice.buyer) : nullptr;
        const auto family = data != nullptr ? static_cast<std::uint32_t>(std::int32_t{(*data)[kFamilyPersonData]}) : 0u;
        const bool household = family <= 31999 && world().hasFamily(family);
        for (const auto& piece : found) {
            if (household && !world().familyWardrobeHas(family, piece)) {
                world().addToFamilyWardrobe(family, piece);
                ++joined;
            }
        }
    }
    const std::int32_t others = static_cast<std::int32_t>(purchase->pieces.size()) - joined;
    const std::int64_t worth = std::int64_t{purchase->choice.value} * others;
    temps[1] = static_cast<std::int16_t>(others);
    temps[2] = static_cast<std::int16_t>(worth / kTenThousand);
    temps[3] = static_cast<std::int16_t>(worth % kTenThousand);
    return true;
}

// The family (person data 0x3D) of a neighbor, which both must exist.
std::uint32_t Execution::familyOfNeighbor(std::int16_t neighbor) {
    constexpr std::int32_t kLastFamily = 31999;
    const auto* data = world().neighbor(neighbor) != nullptr ? world().livePersonData(neighbor) : nullptr;
    if (data == nullptr) {
        throw Stop{Outcome::Error, "neighbor not found", std::to_string(neighbor)};
    }
    const std::int32_t family = (*data)[kFamilyPersonData];
    if (family < 1 || family > kLastFamily || !world().hasFamily(static_cast<std::uint32_t>(family))) {
        throw Stop{Outcome::Error, "family not found", std::to_string(family)};
    }
    return static_cast<std::uint32_t>(family);
}

// An outfit's key in temps 2 to 7: instance, group, then type.
scenegraph::Link Execution::outfitInTemps() const {
    const auto& t = thread_.temps;
    scenegraph::Link key;
    key.type = joined(t[6], t[7]);
    key.group = joined(t[4], t[5]);
    key.instance = joined(t[2], t[3]);
    key.instanceHigh = 0;
    return key;
}

bool Execution::outfitExists(const scenegraph::Link& outfit) {
    const auto& inPackages = world().outfitExists();
    return code_.hasResource(outfit) || (inPackages && inPackages(outfit));
}

void Execution::putOutfitInTemps(const scenegraph::Link& outfit) {
    constexpr std::size_t kFirst = 2;
    std::size_t at = kFirst;
    for (const std::uint32_t part : {outfit.instance, outfit.group, outfit.type}) {
        thread_.temps[at++] = static_cast<std::int16_t>(part >> 16);
        thread_.temps[at++] = static_cast<std::int16_t>(part & 0xFFFF);
    }
}

// The worth of the family in temp 0 (its funds and its home) joins the lot's funds, as income of the
// "other" kind for a business. False for a family that doesn't exist.
bool Execution::addFamilyWorthToFunds() {
    constexpr std::int32_t kOtherKind = 2;
    const std::int16_t id = thread_.temps[0];
    if (id < 0 || !world().hasFamily(static_cast<std::uint32_t>(id))) {
        return false;
    }
    const auto family = static_cast<std::uint32_t>(id);
    const std::optional<std::int32_t> home = homeValue(family);
    if (!home) {
        throw Stop{Outcome::Unsupported, "worth of a family whose lot can't be read", std::to_string(id)};
    }
    spendFunds(&world(), globals_, kOtherKind, -(std::int64_t{fundsOf(family)} + *home));
    return true;
}

// Temp 0: 0 pauses the game, 1 lets it run again, and 2 and up sets the speed without unpausing.
bool Execution::setGameSpeed() {
    const std::int16_t asked = thread_.temps[0];
    if (asked >= static_cast<std::int16_t>(Speed::Normal)) {
        setSpeed(globals_, asked);
    } else {
        globals_[global::kPaused] = asked == 1 ? 0 : 1;
    }
    return true;
}

// Person data `param 0` becomes the point between params 1 and 2 that person data `param 3` gives in
// thousandths, rounded. Nothing changes for an object, or with a range past -1001 to 1001.
bool Execution::setScaledPersonData() {
    constexpr std::int16_t kLimit = 1002;
    const auto& params = thread_.frames.back().params;
    if (params.size() < 4) {
        throw Stop{Outcome::Error, "too few parameters for Generic Sims Call 0x42", std::to_string(params.size())};
    }
    const std::int16_t field = params[0], low = params[1], high = params[2], share = params[3];
    SimObject& self = me();
    const auto inRange = [&](std::int16_t f) { return f >= 0 && static_cast<std::size_t>(f) < self.personData.size(); };
    if (field < 0) {
        throw Stop{Outcome::Error, "bad person data number", std::to_string(field)};
    }
    if (low <= -kLimit || high >= kLimit || !self.isPerson() || !inRange(field) || !inRange(share)) {
        return true;
    }
    const float value = static_cast<float>(high - low) * static_cast<float>(self.personData[static_cast<std::size_t>(share)]) * 0.001f + static_cast<float>(low);
    // Halves round to the even number, as adding 1.5 x 2^23 in single precision does.
    const auto rounded = std::bit_cast<std::int32_t>(static_cast<float>(12582912.0 + static_cast<double>(value))) - 0x4B400000;
    self.personData[static_cast<std::size_t>(field)] = static_cast<std::int16_t>(rounded);
    return true;
}

// The stack object gets zits (temp 0 = 1) or loses them.
bool Execution::setZits() {
    SimObject* sim = world().findIncludingRemoved(stackObject());
    if (sim == nullptr) {
        throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
    }
    if (!sim->isPerson()) {
        throw Stop{Outcome::Error, "zits on an object that isn't a Sim", std::to_string(sim->id)};
    }
    queueFaceOverride(*sim, "c5702693-eddc-467f-832a-f5746c79", thread_.temps[0] == 1);
    return true;
}

// The clothes of the outfit object type in temps 1 (high) and 0 that suit the gender of the neighbor
// in temp 2 join its family's wardrobe. None that do is an error.
bool Execution::addOutfitObjectToFamily() {
    const auto& t = thread_.temps;
    const std::uint32_t guid = joined(t[1], t[0]);
    const std::uint32_t family = familyOfNeighbor(t[2]);
    const std::uint32_t own = world().neighbor(t[2])->guid;
    for (const std::uint32_t type : {guid, own}) {
        if (code_.objectType(type) == nullptr) {
            throw Stop{Outcome::Error, "object type not found", hex(type, 8)};
        }
    }
    const auto& clothesOf = world().outfitObjectClothes();
    if (!clothesOf) {
        throw Stop{Outcome::Unsupported, "adding an outfit object to a wardrobe needs the Sims' looks", ""};
    }
    const auto clothes = clothesOf(guid, t[2]);
    if (!clothes.simFound) {
        return false;
    }
    if (!clothes.anyFits) {
        throw Stop{Outcome::Error, "no outfit of the object suits the Sim", hex(guid, 8)};
    }
    for (const scenegraph::Link& outfit : clothes.outfits) {
        world().addToFamilyWardrobe(family, outfit);
    }
    return true;
}

// Whether the lot has the work outfit numbered temp 0 and it suits the age and gender of the Sim in
// temp 1. An outfit without an age or a gender suits all.
bool Execution::workOutfitFits() {
    const auto& outfits = world().lotOutfits();
    const auto it = outfits.find(static_cast<std::uint32_t>(std::int32_t{thread_.temps[0]}));
    if (it == outfits.end()) {
        return false;
    }
    std::uint32_t simAge = 0xFFFFFFFFu, simGender = 0xFFFFFFFFu;
    if (const SimObject* sim = world().findIncludingRemoved(thread_.temps[1]); sim != nullptr && sim->isPerson()) {
        simAge = ageFlagOf(*sim);
        const std::int16_t gender = sim->personData[kGenderPersonData];
        simGender = gender == 1 ? 1u : gender == 0 ? 2u : 0xFFFFFFFFu;
    }
    const std::uint32_t age = propset::number(it->second.properties, "age"), gender = propset::number(it->second.properties, "gender");
    return (age == 0 || (age & simAge) != 0) && (gender == 0 || (gender & simGender) != 0);
}

} // namespace ts2::sim::vm_detail
