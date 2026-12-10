#include "sim/lot_value.hpp"

#include "formats/simi.hpp"
#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <bit>
#include <limits>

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

std::int32_t saleValue(const SimObject& object) {
    constexpr std::size_t kHalved = 0x0F, kCurrentValue = 0x29, kSalePrice = 0x69, kSaleFlags = 0x6A;
    constexpr std::int16_t kUseSalePrice = 1, kWorthless = 2;
    std::int32_t value = object.data[kCurrentValue];
    if ((object.data[kSaleFlags] & kWorthless) != 0) {
        value = 0;
    } else if ((object.data[kSaleFlags] & kUseSalePrice) != 0) {
        value = object.data[kSalePrice];
    }
    return object.data[kHalved] != 0 ? value / 2 : value;
}

std::int32_t lotValue(const LotValueParts& parts) {
    return simi::lotValue({parts.land, parts.furnishings, parts.buildObjects, parts.building}, false);
}

std::int32_t railingsOf(std::int16_t modelType) {
    return modelType == 4 ? 2 : modelType == 2 || modelType == 3 ? 1 : 0;
}

// A part of a multi-tile object takes its master's OBJD fields 0x28 and 0x45.
ObjectsValue objectsValue(const World& world, CodeSource& code) {
    constexpr std::uint16_t kPerson = 2, kLeftOutType = 7, kRailingType = 11, kStairRailingType = 12;
    constexpr std::size_t kBuildType = 0x45, kCatalogFlags = 0x28, kLeadField = 0x13, kFlags2B = 0x2B;
    constexpr std::uint16_t kLeftOutFlag = 0x400;
    constexpr std::int16_t kNotFurnishing = 0x10;
    ObjectsValue out;
    const auto add = [](std::int32_t& sum, std::int32_t value) {
        sum = static_cast<std::int32_t>(static_cast<std::uint32_t>(sum) + static_cast<std::uint32_t>(value));
    };
    for (const SimObject* o = world.nextAfter(std::numeric_limits<std::int16_t>::min(), [](const SimObject&) { return true; });
         o != nullptr; o = world.nextAfter(o->id, [](const SimObject&) { return true; })) {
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
        const bool furnishing = type == kPerson || (!buildType && (o->data[kFlags2B] & kNotFurnishing) == 0);
        if (furnishing) {
            add(out.furnishings, saleValue(*o));
        } else if (buildType) {
            add(out.buildObjects, saleValue(*o));
        } else if (type == kRailingType || type == kStairRailingType) {
            add(out.buildObjects, saleValue(*o));
            out.stairPieces.push_back(o->id);
        }
    }
    return out;
}

} // namespace ts2::sim
