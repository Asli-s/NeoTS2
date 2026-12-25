#include "sim/vm_execution.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::sim::vm_detail {

namespace {

constexpr const char* kPreventGift = "CT - Prevent Give As Gift";
// The gift social's "CT - Set Result", given what the gifts cost. False when they are turned down.
constexpr std::uint16_t kSetResultTree = 0x1004;

} // namespace

// The things a Sim can give: what its inventory shows, but no memories, and nothing whose type has a
// "CT - Prevent Give As Gift" that is true.
std::vector<World::StockRequest::Good> Execution::giftsOf(const Inventory& inventory) {
    constexpr std::size_t kMostNumbers = 0x7FFF;
    std::vector<World::StockRequest::Good> gifts;
    std::unordered_map<std::uint32_t, bool> allowed;
    // A script run below may change the list.
    const auto tokens = inventory.singular;
    for (std::size_t i = 0; i < std::min(tokens.size(), kMostNumbers); ++i) {
        const InventoryToken& token = *tokens[i];
        if (!isShownItem(token)) {
            continue;
        }
        const auto [known, fresh] = allowed.try_emplace(token.guid, false);
        if (const ObjectType* type = fresh ? code_.objectType(token.guid) : nullptr) {
            const auto tree = code_.treeNamed(type->group, kPreventGift);
            const auto temps = thread_.temps;
            known->second = !tree || runOnMe(type->group, *tree, me().id, {}).outcome != Outcome::True;
            thread_.temps = temps;
        }
        if (known->second) {
            gifts.push_back({token.guid, static_cast<std::int16_t>(i + 1), token.value2});
        }
    }
    return gifts;
}

// "Give a Gift". The stack object is the social, whose attributes 0 and 1 are the giver and the
// receiver. Its own tree grades the gifts by what they cost, and they only change hands when it is
// true. The dialog is true for OK also when they are turned down.
std::optional<bool> Execution::giftDialog(Frame& f) {
    const SimObject* social = world().find(stackObject());
    const auto person = [&](std::size_t attribute) {
        return social != nullptr && attribute < social->attributes.size() ? world().find(social->attributes[attribute]) : nullptr;
    };
    const SimObject *giver = person(0), *receiver = person(1);
    const std::int16_t from = giver != nullptr ? world().neighborIdOf(*giver) : std::int16_t{0};
    const std::int16_t to = receiver != nullptr ? world().neighborIdOf(*receiver) : std::int16_t{0};
    Inventory* inventory = from != 0 ? world().inventory(InventoryKind::Neighbor, from) : nullptr;
    if (f.dialogOpen) {
        const auto answer = world().takeGiftAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer || (*answer)->empty()) {
            return false;
        }
        if (inventory != nullptr && to != 0) {
            giveGifts(giver->personData[kCurrentObjectPersonData], *inventory, from, to, **answer);
        }
        return true;
    }
    World::GiftRequest request;
    request.asker = me().id;
    request.giver = from;
    request.receiver = to;
    if (inventory != nullptr) {
        request.gifts = giftsOf(*inventory);
    }
    world().askGift(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

void Execution::giveGifts(std::int16_t socialId, Inventory& inventory, std::int16_t from, std::int16_t to,
                          const std::vector<std::int16_t>& numbers) {
    const auto tokenAt = [&](std::int16_t number) -> InventoryToken* {
        const bool there = number >= 1 && static_cast<std::size_t>(number) <= inventory.singular.size();
        InventoryToken* token = there ? inventory.singular[static_cast<std::size_t>(number) - 1].get() : nullptr;
        return token != nullptr && isShownItem(*token) ? token : nullptr;
    };
    SimObject* social = world().find(socialId);
    if (social == nullptr) {
        return;
    }
    // What they cost new in the catalog, not what they are worth now.
    std::int64_t cost = 0;
    for (const std::int16_t number : numbers) {
        const InventoryToken* token = tokenAt(number);
        const ObjectType* type = token != nullptr ? code_.objectType(token->guid) : nullptr;
        cost += type != nullptr ? std::int64_t{type->definition.field(objd::field::kPrice)} : 0;
    }
    // BUGFIX: The original gives the tree the low 16 bits, so gifts for over 32767 Simoleons in all
    // counted as nearly worthless and could be turned down.
    const auto most = static_cast<std::int64_t>(std::numeric_limits<std::int16_t>::max());
    const std::array<std::int16_t, 4> params{static_cast<std::int16_t>(std::min(cost, most)), 0, 0, 0};
    if (runOnObject(*social, social->group, kSetResultTree, socialId, params).outcome != Outcome::True) {
        return;
    }
    for (const std::int16_t number : numbers) {
        InventoryToken* token = tokenAt(number);
        if (token != nullptr && world().copyToken(InventoryKind::Neighbor, from, number - 1, InventoryKind::Neighbor, to)) {
            token->flags |= kTokenDeleted;
        }
    }
    dropDeletedTokens(inventory, from);
}

} // namespace ts2::sim::vm_detail
