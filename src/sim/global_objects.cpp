#include "sim/global_objects.hpp"

#include "sim/code_source.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <unordered_set>

namespace ts2::sim {

void makeGlobalObjects(World& world, CodeSource& code, Vm& vm) {
    constexpr std::uint16_t kGlobalType = 7;
    constexpr std::size_t kMadeOnLoadField = 0x2A, kNotInCreateSimField = 0x1A;
    constexpr std::uint16_t kEveryLot = 1;
    const auto isGlobal = [&](std::uint32_t guid) {
        const ObjectType* type = code.objectType(guid);
        return type != nullptr && type->definition.field(objd::field::kType) == kGlobalType &&
               (type->definition.field(kMadeOnLoadField) & kEveryLot) != 0;
    };
    const auto leftOut = [&](std::uint32_t guid) {
        return world.createSimLot() && code.objectType(guid)->definition.field(kNotInCreateSimField) != 0;
    };
    std::unordered_set<std::uint32_t> kept;
    for (const std::int16_t id : world.listOrder()) {
        SimObject* object = world.find(id);
        if (object == nullptr) {
            continue;
        }
        const std::uint32_t guid = object->definition.guid();
        if (isGlobal(guid) && (leftOut(guid) || !kept.insert(guid).second)) {
            world.remove(*object);
        }
    }
    for (const std::uint32_t guid : code.objectDefinitionGuids()) {
        if (isGlobal(guid) && !leftOut(guid) && kept.insert(guid).second) {
            vm.create(guid, true);
        }
    }
}

} // namespace ts2::sim
