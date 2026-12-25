#include "sim/stored_objects.hpp"

#include "sim/code_source.hpp"
#include "sim/lot_save.hpp"
#include "sim/object_model.hpp"

#include <algorithm>
#include <bit>

namespace ts2::sim {

namespace {

constexpr std::size_t kContainerField = 0x02, kSlotField = 0x03;

StoredObject fromRecord(const archive::Object& archived) {
    StoredObject out;
    out.guid = archived.guid;
    const auto& scene = archived.scene.object;
    out.model = drawnModelName(scene.model);
    out.materials = storedMaterials(archived);
    out.shapes = storedShapes(scene);
    if (!archived.parts.empty()) {
        out.semiAttributes = archived.parts.front().state.semiAttributes;
    }
    return out;
}

StoredObject fromObject(const SimObject& object, CodeSource& code) {
    constexpr std::uint16_t kModelNames = 0x85;
    StoredObject out;
    out.guid = object.definition.guid();
    out.model = createdModelName(object, [&](std::size_t row) { return code.dataName(object.group, kModelNames, row); });
    out.materials = object.materialChanges;
    out.shapes = object.storedShapes;
    out.semiAttributes.assign(object.semiAttributes.begin(), object.semiAttributes.end());
    out.fromLot = true;
    out.animation = object.animation;
    return out;
}

archive::Value storedValue(const datatables::Value& v) {
    using Type = datatables::Value::Type;
    archive::Value out;
    out.type = static_cast<std::uint8_t>(v.type);
    switch (v.type) {
    case Type::Float: out.word = std::bit_cast<std::uint32_t>(v.f); break;
    case Type::Int: out.word = static_cast<std::uint32_t>(v.i); break;
    case Type::Unsigned: out.word = v.u; break;
    case Type::Bool: out.word = v.b ? 1 : 0; break;
    case Type::String: out.text = v.s; break;
    case Type::Table:
        for (const auto& [key, value] : v.table) {
            out.pairs.push_back(storedValue(key));
            out.pairs.push_back(storedValue(value));
        }
        break;
    }
    return out;
}

DataValue valueOf(const archive::Value& v) {
    using Type = datatables::Value::Type;
    DataValue out;
    switch (static_cast<Type>(v.type)) {
    case Type::Float: return DataValue::ofFloat(std::bit_cast<float>(v.word));
    case Type::Int: return DataValue::ofInt(static_cast<std::int32_t>(v.word));
    case Type::Unsigned: out.kind = DataValue::Kind::Unsigned; out.u = v.word; return out;
    case Type::Bool: return DataValue::ofBool(v.word != 0);
    case Type::String: return DataValue::ofString(v.text);
    case Type::Table: {
        DataValue::Table table;
        for (std::size_t i = 0; i + 1 < v.pairs.size(); i += 2) {
            table[valueOf(v.pairs[i])] = valueOf(v.pairs[i + 1]);
        }
        return DataValue::ofTable(std::move(table));
    }
    }
    return out;
}

} // namespace

std::vector<archive::NamedValues> storedTables(const DataTables& tables) {
    std::vector<archive::NamedValues> out;
    for (const datatables::Table& table : savedDataTables(tables).tables) {
        archive::NamedValues& stored = out.emplace_back();
        stored.key = static_cast<std::int32_t>(table.id);
        stored.name = table.name;
        for (const auto& [key, value] : table.values) {
            stored.pairs.push_back(storedValue(key));
            stored.pairs.push_back(storedValue(value));
        }
    }
    return out;
}

DataTables tablesOf(const std::vector<archive::NamedValues>& stored) {
    DataTables tables;
    for (const archive::NamedValues& from : stored) {
        DataTable& table = tables[static_cast<std::uint32_t>(from.key)];
        table.name = from.name;
        for (std::size_t i = 0; i + 1 < from.pairs.size(); i += 2) {
            table.values[valueOf(from.pairs[i])] = valueOf(from.pairs[i + 1]);
        }
    }
    return tables;
}

std::vector<MaterialChange> storedMaterials(const archive::Object& archived) {
    std::vector<MaterialChange> out;
    for (const cobject::NodeMaterials& node : archived.scene.object.materials) {
        for (const auto& [material, group] : node.subsets) {
            if (!group.empty()) {
                out.push_back({group, material});
            }
        }
    }
    if (!archived.parts.empty() && archived.parts.front().state.tail) {
        for (const auto& chosen : archived.parts.front().state.tail->materials) {
            if (!chosen.subset.empty() && !chosen.material.empty()) {
                out.push_back({chosen.subset, chosen.material});
            }
        }
    }
    return out;
}

std::vector<cobject::SavedBlend> storedShapes(const cobject::ObjectPart& scene) {
    std::vector<cobject::SavedBlend> out;
    for (const cobject::NamedWeight& blend : scene.blends) {
        out.push_back({blend.first, blend.second, std::bit_cast<float>(blend.weight)});
    }
    return out;
}

std::vector<StoredObject> storedObjects(const World& world, CodeSource& code, std::uint32_t archive, std::int16_t owner) {
    std::vector<StoredObject> out;
    std::vector<std::int16_t> holders;
    const auto add = [&](StoredObject object, const auto& data) {
        object.id = data[kObjectIdField];
        object.slot = static_cast<std::size_t>(std::max<std::int16_t>(data[kSlotField], 0));
        holders.push_back(data[kContainerField]);
        out.push_back(std::move(object));
    };
    const World::PendingArchive* pending = archive != 0 ? world.findPendingArchive(archive, owner) : nullptr;
    if (pending != nullptr && pending->record.empty()) {
        for (const World::PendingObject& object : pending->objects) {
            const auto lead = object.parts.empty() ? pending->state.end() : std::ranges::find(pending->state, object.parts.front(), &SimObject::id);
            if (lead != pending->state.end()) {
                add(fromObject(*lead, code), lead->data);
            }
        }
    } else if (const auto bytes = pending != nullptr ? std::optional(pending->record) : archive != 0 ? world.archive(archive, owner) : std::nullopt) {
        if (const auto record = archive::readRecord(*bytes)) {
            for (const archive::Object& object : record->objects) {
                if (!object.parts.empty()) {
                    add(fromRecord(object), object.parts.front().state.data);
                }
            }
        }
    }
    for (std::size_t i = 1; i < out.size(); ++i) {
        const auto holder = std::ranges::find(out, holders[i], &StoredObject::id);
        // Only an object before it can hold it, so a broken file can't hang two in each other.
        if (holders[i] > 0 && holder - out.begin() < static_cast<std::ptrdiff_t>(i)) {
            out[i].holder = static_cast<std::size_t>(holder - out.begin());
        }
    }
    return out;
}

} // namespace ts2::sim
