#include "sim/own_texts.hpp"

#include "sim/world.hpp"

#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kSalesInfo = 1;
constexpr const char* kSalesInfoName = "Sales Info";
constexpr int kName = 3, kDescription = 4, kNote = 5;

std::string textOf(const SimObject& object, int key) {
    const auto table = object.dataTables.find(kSalesInfo);
    if (table == object.dataTables.end()) {
        return {};
    }
    const auto text = table->second.values.find(DataValue::ofInt(key));
    return text != table->second.values.end() && text->second.kind == DataValue::Kind::String ? text->second.s : std::string();
}

} // namespace

std::string ownName(const SimObject& object) { return textOf(object, kName); }

std::string ownDescription(const SimObject& object) { return textOf(object, kDescription); }

std::string descriptionNote(const SimObject& object) { return textOf(object, kNote); }

void setOwnName(SimObject& object, std::string name) {
    DataTable& table = object.dataTables[kSalesInfo];
    if (table.name.empty()) {
        table.name = kSalesInfoName;
    }
    table.values[DataValue::ofInt(kName)] = DataValue::ofString(std::move(name));
    object.dataTablesChanged = true;
}

void setOwnTexts(SimObject& object, std::string name, std::string description) {
    setOwnName(object, std::move(name));
    object.dataTables[kSalesInfo].values[DataValue::ofInt(kDescription)] = DataValue::ofString(std::move(description));
}

} // namespace ts2::sim
