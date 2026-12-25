#include "sim/vm_execution.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace ts2::sim::vm_detail {

namespace {

using Request = World::StockRequest;

// OBJD field 0x4B is 0x7C on what a Sim harvests or fishes. Its field 0x4C is then 0 for produce and
// the kind of fish otherwise. Field 0x4B is 0xAA on the old boot.
constexpr std::size_t kGoods = 0x4B, kGoodsKind = 0x4C;
constexpr std::uint16_t kHarvest = 0x7C, kOldBoot = 0xAA;
constexpr const char* kFreshFoodPoints = "CT - Get Fresh Food Points";
// The juicer's "CT - Add Produce" and "CT - Remove Produce", given the object's id.
constexpr std::uint16_t kAddProduceTree = 0x2010, kRemoveProduceTree = 0x2011;
constexpr std::size_t kFreshFoodAttribute = 3;
constexpr int kMostFreshFood = 30000;

bool isProduce(const ObjectType& type) {
    return type.definition.field(kGoods) == kHarvest && type.definition.field(kGoodsKind) == 0;
}

bool accepts(Request::Kind kind, const ObjectType& type) {
    const std::uint16_t goods = type.definition.field(kGoods);
    return kind == Request::Kind::Fridge ? goods == kHarvest : isProduce(type) || goods == kOldBoot;
}

} // namespace

// Moves goods between the running Sim's inventory and the stack object. Type 0x3F puts what was
// harvested or fished in the fridge. Type 0x41 fills a juicer that holds temp 1 of at most temp 2, or
// with temp 0 at 1 takes out the fruit listed in its object array 0. True for OK.
std::optional<bool> Execution::stockDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* container = world().find(stackObject());
    const std::int16_t neighbor = world().neighborIdOf(me());
    Inventory* inventory = neighbor != 0 ? world().inventory(InventoryKind::Neighbor, neighbor) : nullptr;
    if (f.dialogOpen) {
        const auto answer = world().takeStockAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        const World::StockAnswer& picked = **answer;
        if (container == nullptr || inventory == nullptr) {
            return true;
        }
        if (picked.kind == Request::Kind::TakeOut) {
            takeOutGoods(*container, *inventory, neighbor, picked.numbers);
        } else {
            stockGoods(picked.kind, *container, *inventory, neighbor, picked.numbers);
        }
        return true;
    }
    Request request;
    request.asker = me().id;
    request.object = stackObject();
    if (in.operands[5] == kStockFridge) {
        request.kind = Request::Kind::Fridge;
    } else if (thread_.temps[0] == 1) {
        request.kind = Request::Kind::TakeOut;
    } else {
        request.kind = Request::Kind::Juicer;
        request.held = thread_.temps[1];
        request.most = thread_.temps[2];
    }
    if (request.kind == Request::Kind::TakeOut) {
        if (container != nullptr && !container->arrays.empty()) {
            for (const std::int16_t id : container->arrays[0]) {
                if (const SimObject* made = world().find(id)) {
                    request.goods.push_back({made->definition.guid(), id, 0});
                }
            }
        }
    } else if (inventory != nullptr) {
        constexpr std::size_t kMostNumbers = 0x7FFF;
        const auto& tokens = inventory->singular;
        for (std::size_t i = 0; i < std::min(tokens.size(), kMostNumbers); ++i) {
            const InventoryToken& token = *tokens[i];
            const ObjectType* type = isShownItem(token) ? code_.objectType(token.guid) : nullptr;
            if (type != nullptr && accepts(request.kind, *type)) {
                request.goods.push_back({token.guid, static_cast<std::int16_t>(i + 1), token.value2});
            }
        }
    }
    world().askStock(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// In the fridge, produce becomes fresh food and a fish is counted in the lot's inventory, by its type
// and its token's property 1. The juicer runs its own tree on each.
void Execution::stockGoods(Request::Kind kind, SimObject& container, Inventory& inventory, std::int16_t neighbor,
                           const std::vector<std::int16_t>& numbers) {
    const std::int16_t containerId = container.id;
    // The scripts run below may change the list.
    const TokenList tokens = inventory.singular;
    for (const std::int16_t number : numbers) {
        const std::size_t at = static_cast<std::size_t>(number) - 1;
        if (number < 1 || at >= tokens.size() || (tokens[at]->flags & kTokenDeleted) != 0) {
            continue;
        }
        InventoryToken& token = *tokens[at];
        const ObjectType* type = code_.objectType(token.guid);
        SimObject* into = world().find(containerId);
        if (type == nullptr || into == nullptr || !accepts(kind, *type)) {
            continue;
        }
        token.flags |= kTokenDeleted;
        if (kind == Request::Kind::Fridge && !isProduce(*type)) {
            const auto lot = world().lotNumber();
            if (Inventory* stock = lot ? world().inventory(InventoryKind::Lot, *lot) : nullptr) {
                addCounted(stock->counted, token.guid, property(token, 1), static_cast<std::uint16_t>(token.flags & ~kTokenDeleted), 1, 0);
            }
            continue;
        }
        const std::array<std::int16_t, 4> params{1, static_cast<std::int16_t>(InventoryKind::Neighbor), neighbor, static_cast<std::int16_t>(at)};
        const std::int16_t id = token.value2 != 0 ? restoreArchive(token.value2, params) : createOutOfWorld(token.guid);
        if (id == 0) {
            // It can't be made, so it stays in the inventory.
            token.flags = static_cast<std::uint16_t>(token.flags & ~kTokenDeleted);
            diag::warnOnce("simulation: goods that can't be made from their archive or type stay in the Sim's inventory");
            continue;
        }
        SimObject* made = world().find(id);
        if (made == nullptr) {
            continue;
        }
        if (kind == Request::Kind::Fridge) {
            const auto tree = code_.treeNamed(made->group, kFreshFoodPoints);
            if (tree && runOnObject(*made, made->group, *tree, id, {}).outcome == Outcome::True) {
                into = world().find(containerId);
                made = world().find(id);
                if (into != nullptr && made != nullptr && into->attributes.size() > kFreshFoodAttribute) {
                    auto& food = into->attributes[kFreshFoodAttribute];
                    food = static_cast<std::int16_t>(std::min(food + made->thread.temps[0], kMostFreshFood));
                }
            }
        } else {
            const std::array<std::int16_t, 4> args{id, 0, 0, 0};
            runOnObject(*into, into->group, kAddProduceTree, containerId, args);
        }
        if (SimObject* left = world().find(id)) {
            takeAway(*left, true);
        }
    }
    dropDeletedTokens(inventory, neighbor);
}

void Execution::dropDeletedTokens(Inventory& inventory, std::int16_t neighbor) {
    std::erase_if(inventory.singular, [&](const auto& token) {
        if ((token->flags & kTokenDeleted) == 0) {
            return false;
        }
        if (token->value2 != 0) {
            world().deleteArchive(token->value2, neighbor);
            world().takePendingArchive(token->value2, neighbor);
        }
        return true;
    });
}

// BUGFIX: The original puts a fruit in the Sim's inventory as soon as it is moved in the window, and
// Cancel leaves it there while the juicer still counts it. Here only OK moves anything.
void Execution::takeOutGoods(SimObject& container, Inventory& inventory, std::int16_t neighbor, const std::vector<std::int16_t>& ids) {
    constexpr std::size_t kMostTokens = 0x7FFF;
    const std::int16_t containerId = container.id;
    const std::vector<std::int16_t> made = container.arrays.empty() ? std::vector<std::int16_t>{} : container.arrays[0];
    for (const std::int16_t id : ids) {
        SimObject* object = world().find(id);
        SimObject* from = world().find(containerId);
        if (object == nullptr || from == nullptr || inventory.singular.size() >= kMostTokens || std::ranges::find(made, id) == made.end()) {
            continue;
        }
        const auto archive = archiveObject(*object, static_cast<int>(InventoryKind::Neighbor), neighbor, false, false);
        if (!archive) {
            continue;
        }
        auto token = std::make_shared<InventoryToken>();
        token->guid = object->definition.guid();
        token->flags = kTokenShown;
        token->value2 = *archive;
        inventory.singular.push_back(std::move(token));
        const std::array<std::int16_t, 4> args{id, 0, 0, 0};
        runOnObject(*from, from->group, kRemoveProduceTree, containerId, args);
        if (SimObject* left = world().find(id)) {
            takeAway(*left, true);
        }
    }
}

} // namespace ts2::sim::vm_detail
