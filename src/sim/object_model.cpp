#include "sim/object_model.hpp"

#include "formats/objd.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

namespace ts2::sim {

std::string drawnModelName(std::string model) {
    std::string low = model;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low.size() >= 5 && low.ends_with("_cres")) {
        model.resize(model.size() - 5);
        low.resize(low.size() - 5);
    }
    return low.empty() || low == "nullmodel" || low == "nomodel" ? std::string{} : model;
}

std::string createdModelName(const SimObject& object, const std::function<std::optional<std::string>(std::size_t row)>& modelNames) {
    if (!object.model.empty()) {
        return drawnModelName(object.model);
    }
    // A new object starts with its definition's model. A graphic with an empty row doesn't change it
    // (see Execution::showGraphic). Books share an Init that sets graphic 1, and a diary's row 1 is empty.
    const auto defaultRow = object.definition.field(objd::field::kDefaultModel);
    const auto own = static_cast<std::uint16_t>(object.data[0]);
    const std::uint16_t row = own != 0 ? own : defaultRow;
    auto name = row != 0 ? modelNames(row) : std::nullopt;
    if ((!name || name->empty()) && row != defaultRow && defaultRow != 0) {
        name = modelNames(defaultRow);
    }
    return name ? drawnModelName(*name) : std::string{};
}

namespace {

constexpr std::size_t kHiddenFlags = 0x22;  // object data

} // namespace

bool modelHidden(const SimObject& object) {
    constexpr std::int16_t kHidesModel = 0x21;
    return (object.data[kHiddenFlags] & kHidesModel) != 0;
}

std::uint8_t modelAlpha(const SimObject& object) {
    constexpr std::size_t kOtherAlpha = 0x39, kAlpha = 0x48;
    return static_cast<std::uint8_t>(std::min(object.data[kOtherAlpha], object.data[kAlpha]));
}

bool fadedOut(const SimObject& object) { return modelAlpha(object) == 0; }

bool hiddenUnderCover(const World& world, const SimObject& object, int viewed) {
    constexpr std::size_t kCategoryField = 0x3B, kFloorStandInField = 0x62;
    constexpr std::int16_t kColumns = 8, kStandsIn = 0x03;
    static constexpr std::array<std::uint16_t, 6> kAlwaysDrawn{kPersonType, 8, 9, 10, 11, 12};  // OBJD types: doors, windows and the kinds of stairs
    static constexpr std::array<std::uint32_t, 2> kHelpers{0xF37E5AE0, 0xECBBDC6F};  // the plumbob and "Head Slots Holder"
    const int storey = object.level - 1;
    if (storey >= viewed || object.x == kOffLot || object.y == kOffLot ||
        std::ranges::find(kAlwaysDrawn, object.definition.field(objd::field::kType)) != kAlwaysDrawn.end() || object.data[kCategoryField] == kColumns ||
        (object.data[kFloorStandInField] & kStandsIn) != 0 || std::ranges::find(kHelpers, object.definition.guid()) != kHelpers.end()) {
        return false;
    }
    constexpr float kFixed = 65536.0f;
    const float x = static_cast<float>(object.x) / kFixed, y = static_cast<float>(object.y) / kFixed;
    const auto indoors = [&](int at) {
        const std::int32_t region = world.weatherRegions().roomAtPosition(at, x, y);
        return region != 0 && region != RoomMap::kNoRoom;
    };
    const auto floorAbove = [&](int quarter) {
        const auto pattern = world.floorPattern() ? world.floorPattern()(storey + 1, static_cast<int>(std::floor(y)), static_cast<int>(std::floor(x)), quarter) : std::nullopt;
        return pattern.value_or(0) != 0;
    };
    return indoors(storey) && (std::ranges::any_of(std::array{0, 1, 2, 3}, floorAbove) || indoors(storey + 1));
}

bool effectsHidden(const SimObject& object) {
    constexpr std::int16_t kHidesEffects = 0x24;
    return (object.data[kHiddenFlags] & kHidesEffects) != 0;
}

} // namespace ts2::sim
