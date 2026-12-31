#include "sim/lot_value.hpp"

#include "formats/simi.hpp"
#include "sim/clock.hpp"
#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <bit>
#include <limits>
#include <unordered_set>

namespace ts2::sim {

std::int32_t landValue(std::int32_t width, std::int32_t depth, std::uint8_t roadSides) {
    constexpr double kLotTilesPerTile = 10;
    constexpr float kPerTile = 6.5f, kHundredth = 0.01f;
    for (int side = 0; side < 4; ++side) {
        if ((roadSides & (1u << side)) != 0) {
            (side % 2 == 0 ? width : depth) -= 1;
        }
    }
    // The game keeps the product unrounded and rounds only the sum with 1.5 x 2^23 to single precision,
    // so 97.5 just below its float becomes 97.
    const double scaled = static_cast<double>(width) * kLotTilesPerTile * static_cast<double>(depth) * kLotTilesPerTile *
                          static_cast<double>(kPerTile) * static_cast<double>(kHundredth);
    const auto shifted = static_cast<float>(scaled + 12582912.0);
    const std::int32_t rounded = std::bit_cast<std::int32_t>(shifted) - 0x4B400000;
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(rounded) * 100u - 1000u);
}

std::int32_t saleValue(const SimObject& object, bool partBroken) {
    constexpr std::size_t kHalved = 0x0F, kCurrentValue = 0x29, kSalePrice = 0x69, kSaleFlags = 0x6A;
    constexpr std::int16_t kUseSalePrice = 1, kWorthless = 2;
    std::int32_t value = object.data[kCurrentValue];
    if ((object.data[kSaleFlags] & kWorthless) != 0) {
        value = 0;
    } else if ((object.data[kSaleFlags] & kUseSalePrice) != 0) {
        value = object.data[kSalePrice];
    }
    return partBroken || object.data[kHalved] != 0 ? value / 2 : value;
}

void passDay(SimObject& object, CodeSource& code, std::span<const std::int16_t> globals, bool keepsValue) {
    constexpr std::size_t kYears = 0x12, kLead = 0x13, kCurrentValue = 0x29, kBirthYear = 0x2D, kBirthMonth = 0x2E, kBirthDay = 0x2F,
                          kMonths = 0x30, kDaysLeft = 0x53;
    constexpr std::size_t kFirstLoss = 0x23, kDailyLoss = 0x24, kNoLoss = 0x25, kLowestValue = 0x26;
    const auto wrapped = [](std::int32_t v) { return static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(v))); };
    if (globals.size() > global::kYear) {
        std::int32_t years = globals[global::kYear] - object.data[kBirthYear];
        std::int32_t months = globals[global::kMonth] - object.data[kBirthMonth];
        if (globals[global::kDayOfMonth] < object.data[kBirthDay]) {
            --months;
        }
        if (months < 0) {
            months += 12;
            --years;
        }
        object.data[kYears] = wrapped(years);
        object.data[kMonths] = wrapped(years * 12 + months);
    }
    const objd::ObjectDefinition* priced = &object.definition;
    if (object.definition.field(objd::field::kMultiTileMasterId) != 0) {
        const ObjectType* own = code.objectType(object.definition.guid());
        const ObjectType* master = own != nullptr && object.data[kLead] == object.id ? code.multiTileMaster(*own) : nullptr;
        if (master == nullptr) {
            return;
        }
        priced = &master->definition;
    }
    if (priced->field(kNoLoss) == 0 && !keepsValue) {
        const std::uint16_t first = priced->field(kFirstLoss);
        const std::int16_t value = wrapped(object.data[kCurrentValue] - (first != 0 ? first : priced->field(kDailyLoss)));
        const std::uint16_t lowest = priced->field(kLowestValue);
        object.data[kCurrentValue] = value < lowest ? wrapped(lowest) : value;
    }
    object.data[kDaysLeft] = wrapped(object.data[kDaysLeft] - 1);
}

std::optional<std::int32_t> lotWorth(const World& world, CodeSource& code, std::int16_t neighborhoodType, std::int32_t lot, bool played) {
    constexpr std::int16_t kCollege = 2;
    const std::uint8_t type = world.placedLotType(lot).value_or(0);
    const std::optional<World::SavedLotMoney> saved = world.savedLotMoney(lot);
    std::optional<std::int32_t> home;
    if (played) {
        home = world.lotValueParts() ? std::optional(lotValue(*world.lotValueParts())) : std::nullopt;
    } else {
        home = saved ? saved->value : std::nullopt;
    }
    if (!home || !saved || world.businessUnreadable(lot)) {
        return std::nullopt;
    }
    if (neighborhoodType == kCollege) {
        home = simi::collegeLotValue(*home, type, code.familyTunings());
    }
    const business::Business* business = world.business(lot);
    if (business == nullptr) {
        return home;
    }
    const std::int32_t value = business::value(*business, code.familyTunings());
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(*home) + static_cast<std::uint32_t>(value));
}

std::int32_t lotValue(const LotValueParts& parts) {
    return simi::lotValue({parts.land, parts.furnishings, parts.buildObjects, parts.building}, false);
}

std::int32_t railingsOf(std::int16_t modelType) {
    return modelType == 4 ? 2 : modelType == 2 || modelType == 3 ? 1 : 0;
}

bool isFurnishing(const SimObject& object, CodeSource& code) {
    constexpr std::size_t kBuildType = 0x45, kFlags2B = 0x2B;
    constexpr std::int16_t kNotFurnishing = 0x10;
    const ObjectType* own = code.objectType(object.definition.guid());
    const ObjectType* master = own != nullptr ? code.multiTileMaster(*own) : nullptr;
    const objd::ObjectDefinition& catalog = master != nullptr ? master->definition : object.definition;
    return object.isPerson() || (catalog.field(kBuildType) == 0 && (object.data[kFlags2B] & kNotFurnishing) == 0);
}

// A part of a multi-tile object takes its master's OBJD fields 0x28 and 0x45.
ObjectsValue objectsValue(const World& world, CodeSource& code) {
    constexpr std::uint16_t kLeftOutType = 7, kRailingType = 11, kStairRailingType = 12;
    constexpr std::size_t kBuildType = 0x45, kCatalogFlags = 0x28, kLeadField = 0x13;
    constexpr std::uint16_t kLeftOutFlag = 0x400;
    constexpr std::size_t kCategory = 0x3B, kSpeciesPersonData = 0xBA, kAgePersonData = 0x3A;
    constexpr std::int16_t kTelephone = 1, kComputer = 30, kToddlerAge = 2;
    ObjectsValue out;
    const auto add = [](std::int32_t& sum, std::int32_t value) {
        sum = static_cast<std::int32_t>(static_cast<std::uint32_t>(sum) + static_cast<std::uint32_t>(value));
    };
    std::unordered_set<std::int16_t> brokenLeads;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& part) {
        constexpr std::size_t kBroken = 0x0F;
        if (part.data[kBroken] != 0 && part.definition.field(objd::field::kMultiTileMasterId) != 0) {
            brokenLeads.insert(part.data[kLeadField]);
        }
        return false;
    });
    for (const SimObject* o = world.nextAfter(std::numeric_limits<std::int16_t>::min(), [](const SimObject&) { return true; });
         o != nullptr; o = world.nextAfter(o->id, [](const SimObject&) { return true; })) {
        if (o->isPerson()) {
            out.baby = out.baby || (o->personData[kSpeciesPersonData] == 0 && o->personData[kAgePersonData] < kToddlerAge);
        } else {
            out.telephone = out.telephone || o->data[kCategory] == kTelephone;
            out.computer = out.computer || o->data[kCategory] == kComputer;
        }
        const std::uint16_t type = o->definition.field(objd::field::kType);
        const ObjectType* own = code.objectType(o->definition.guid());
        const ObjectType* master = own != nullptr ? code.multiTileMaster(*own) : nullptr;
        const objd::ObjectDefinition& catalog = master != nullptr ? master->definition : o->definition;
        if (!o->tile || type == kLeftOutType || (catalog.field(kCatalogFlags) & kLeftOutFlag) != 0) {
            continue;
        }
        if (o->definition.field(objd::field::kMultiTileMasterId) != 0 && o->data[kLeadField] != o->id) {
            continue;
        }
        constexpr std::size_t kHouseField = 0x27;
        if (!out.house && (o->definition.field(kHouseField) != 0 || o->definition.field(kCatalogFlags) != 0 || o->definition.field(kBuildType) != 0)) {
            // The grid counts tiles as scripts do, an object's y first, and storeys from 0.
            out.house = !world.lockedTile() || !world.lockedTile()(o->tile->level - 1, o->tile->y, o->tile->x).value_or(false);
        }
        const bool buildType = catalog.field(kBuildType) != 0;
        const std::int32_t worth = saleValue(*o, brokenLeads.contains(o->id));
        if (isFurnishing(*o, code)) {
            add(out.furnishings, worth);
        } else if (buildType) {
            add(out.buildObjects, worth);
        } else if (type == kRailingType || type == kStairRailingType) {
            add(out.buildObjects, worth);
            out.stairPieces.push_back(o->id);
        }
    }
    return out;
}

} // namespace ts2::sim
