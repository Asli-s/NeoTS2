#include "sim/come_and_see.hpp"

#include "sim/code_source.hpp"
#include "sim/snap.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <array>

namespace ts2::sim {

std::int16_t placeComeAndSee(World& world, Vm& vm, CodeSource& code, std::uint32_t guid, std::int16_t object, const SnapTarget& spot) {
    const ObjectType* type = code.objectType(guid);
    if (type == nullptr || world.find(object) == nullptr) {
        return 0;
    }
    SimObject* made = vm.create(guid);
    if (made == nullptr || made->removed) {
        return 0;
    }
    const std::int16_t id = made->id;
    snapTo(world, *made, spot);
    if (const auto tree = code.behaviorByName(type->group, "CT - Owner Object")) {
        const std::array<std::int16_t, 4> args{object, 0, 0, 0};
        vm.runEvent(*made, type->group, *tree, id, args);
    }
    return id;
}

} // namespace ts2::sim
