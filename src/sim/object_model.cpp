#include "sim/object_model.hpp"

#include "formats/objd.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cctype>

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

bool effectsHidden(const SimObject& object) {
    constexpr std::int16_t kHidesEffects = 0x24;
    return (object.data[kHiddenFlags] & kHidesEffects) != 0;
}

} // namespace ts2::sim
