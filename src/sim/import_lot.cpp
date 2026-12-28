#include "sim/import_lot.hpp"

#include "sim/code_source.hpp"
#include "sim/inventory.hpp"
#include "sim/stored_objects.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

namespace ts2::sim {

namespace {

bool holdsTypeWithTree(const World& world, CodeSource& code, std::uint32_t archive, std::int16_t neighbor, const std::string& name) {
    return std::ranges::any_of(archivedGuids(world, archive, world.archiveOwner(InventoryKind::Neighbor, neighbor)), [&](std::uint32_t guid) {
        const ObjectType* type = code.objectType(guid);
        return type != nullptr && code.treeNamed(type->group, name).has_value();
    });
}

} // namespace

void runTreeOnInventories(World& world, CodeSource& code, Vm& vm, const std::string& name, std::span<const std::int16_t> args,
                          const std::function<void(const RunResult& result, std::int16_t object)>& ran) {
    const std::vector<std::int16_t> sims = world.personList();
    for (const std::int16_t sim : sims) {
        const SimObject* person = world.find(sim);
        const std::int16_t neighbor = person != nullptr ? world.neighborIdOf(*person) : std::int16_t{0};
        const Inventory* inventory = neighbor > 0 ? world.inventory(InventoryKind::Neighbor, neighbor) : nullptr;
        if (inventory == nullptr) {
            continue;
        }
        // A copy, as the trees may change the inventory.
        const std::vector<std::shared_ptr<InventoryToken>> tokens = inventory->singular;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const std::shared_ptr<InventoryToken>& token = tokens[i];
            constexpr std::uint16_t kMarkedDeleted = 4;
            if (!token || (token->flags & kMarkedDeleted) != 0 || token->value2 == 0 ||
                !holdsTypeWithTree(world, code, token->value2, neighbor, name)) {
                continue;
            }
            // The Load functions get 1, the inventory's kind and owner, and the token's place from 1.
            const std::array<std::int16_t, 4> load{1, static_cast<std::int16_t>(InventoryKind::Neighbor), neighbor, static_cast<std::int16_t>(i + 1)};
            const std::int16_t id = vm.objectFromToken(token->guid, token->value2, load);
            SimObject* object = world.find(id);
            if (object == nullptr) {
                continue;
            }
            if (const auto tree = code.treeNamed(object->group, name)) {
                ran(vm.runEvent(*object, object->group, *tree, 0, args), id);
            }
            object = world.find(id);
            if (object == nullptr) {
                continue;
            }
            if (const auto archive = vm.copyToArchive(*object, InventoryKind::Neighbor, neighbor)) {
                world.deleteArchiveOf(*token, InventoryKind::Neighbor, neighbor);
                token->value2 = *archive;
            }
            vm.removeObject(*object);
        }
    }
}

} // namespace ts2::sim
