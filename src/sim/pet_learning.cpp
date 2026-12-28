#include "sim/pet_learning.hpp"

#include <algorithm>

namespace ts2::sim::pet_learning {

namespace {

constexpr std::size_t kKind = 0x4B, kNumber = 0x4C;
constexpr std::uint32_t kMostRecentTable = 7;
constexpr std::int32_t kMostRecentGuid = 1, kMostRecentTime = 2;

bool isKind(const ObjectType& type, Kind kind) { return type.definition.field(kKind) == static_cast<std::uint16_t>(kind); }

} // namespace

std::vector<Item> items(World& world, CodeSource& code, std::int16_t neighbor, Kind kind) {
    std::vector<Item> out;
    const DataTables& tables = world.neighborDataTables(neighbor);
    const auto table = tables.find(kDataTable);
    if (table == tables.end()) {
        return out;
    }
    for (const auto& [key, value] : table->second.values) {
        const auto guid = static_cast<std::uint32_t>(wholeNumber(key));
        const ObjectType* type = code.objectType(guid);
        if (type != nullptr && isKind(*type, kind)) {
            out.push_back({guid, wholeNumber(value)});
        }
    }
    return out;
}

std::vector<Item> learnedCommands(World& world, CodeSource& code, std::int16_t neighbor) {
    std::vector<Item> out = items(world, code, neighbor, Kind::Command);
    std::erase_if(out, [](const Item& item) { return item.value < kLearnedFrom; });
    return out;
}

std::map<std::int16_t, std::uint32_t> commandTypes(CodeSource& code) {
    std::map<std::int16_t, std::uint32_t> out;
    for (const std::uint32_t guid : code.objectTypeGuids()) {
        const ObjectType* type = code.objectType(guid);
        if (type != nullptr && isKind(*type, Kind::Command)) {
            out.insert_or_assign(static_cast<std::int16_t>(type->definition.field(kNumber)), guid);
        }
    }
    return out;
}

std::vector<std::uint32_t> commandsForPromotion(CodeSource& code, const ObjectType& career, int level,
                                                const std::map<std::int16_t, std::uint32_t>& commands, const std::vector<Item>& learned) {
    constexpr std::uint16_t kCommands = 0x1004;
    std::vector<std::uint32_t> out;
    const auto* pairs = code.constants(career.group, kCommands);
    for (std::size_t i = 0; pairs != nullptr && i + 1 < pairs->size(); i += 2) {
        const auto command = commands.find((*pairs)[i]);
        if ((*pairs)[i + 1] > level + 1 || command == commands.end()) {
            continue;
        }
        const bool known = std::ranges::any_of(learned, [&](const Item& item) { return item.type == command->second && item.value >= kLearnedFrom; });
        if (!known) {
            out.push_back(command->second);
        }
    }
    return out;
}

Texts texts(CodeSource& code, std::uint32_t type) {
    const ObjectType* object = code.objectType(type);
    if (object == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(object->definition.field(objd::field::kCatalogStringsId));
    return {code.catalogString(object->group, set, 0).value_or(""), code.catalogString(object->group, set, 1).value_or("")};
}

Texts oppositeTexts(CodeSource& code, std::uint32_t type) {
    constexpr std::uint16_t kDialogStrings = 0x12D;
    const ObjectType* object = code.objectType(type);
    if (object == nullptr) {
        return {};
    }
    return {code.string(object->group, kDialogStrings, 0).value_or(""), code.string(object->group, kDialogStrings, 1).value_or("")};
}

std::int32_t trainingTimeLeft(const SimObject& pet) {
    const auto table = pet.dataTables.find(kMostRecentTable);
    if (table == pet.dataTables.end()) {
        return 0;
    }
    const auto valueOf = [&](std::int32_t key) {
        const auto value = table->second.values.find(DataValue::ofInt(key));
        return value != table->second.values.end() ? wholeNumber(value->second) : 0;
    };
    return valueOf(kMostRecentGuid) != 0 ? std::max(valueOf(kMostRecentTime), 0) : 0;
}

void countTrainingTime(SimObject& pet) {
    constexpr std::size_t kTraining = 0x18;
    constexpr std::int16_t kPraisedOrScolded = 0x200;
    if ((pet.semiAttributes[kTraining] & kPraisedOrScolded) != 0) {
        return;
    }
    if (const std::int32_t left = trainingTimeLeft(pet); left > 0) {
        pet.dataTables[kMostRecentTable].values[DataValue::ofInt(kMostRecentTime)] = DataValue::ofInt(left - 1);
        pet.dataTablesChanged = true;
    }
}

} // namespace ts2::sim::pet_learning
