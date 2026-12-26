#pragma once

#include "sim/inventory.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace ts2::sim {

// What a Sim took in a shop and hasn't paid for, as the rewards panel's cart tab lists it: tokens in
// the lot's inventory, one item each. An item taken out is only marked for deletion until the tab
// closes, so undo can bring it back.
class ShoppingCart {
public:
    using Token = std::shared_ptr<InventoryToken>;

    static std::vector<Token> carriedBy(const Inventory& lot, std::int16_t buyer);

    void update(const Inventory& lot, std::int16_t buyer);
    const std::vector<Token>& items() const { return items_; }

    void remove(std::size_t item);
    void undo();
    void redo();
    bool canUndo() const { return done_ > 0; }
    bool canRedo() const { return done_ < history_.size(); }

    std::vector<Token> close();

private:
    void takeOut(const Token& token);

    std::vector<Token> items_, history_;
    std::size_t done_ = 0;
};

} // namespace ts2::sim
