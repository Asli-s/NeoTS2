#include "sim/shopping_cart.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kShown = 0x1, kMemory = 0x2, kDeleted = 0x4, kShopping = 0x8;

} // namespace

std::vector<ShoppingCart::Token> ShoppingCart::carriedBy(const Inventory& lot, std::int16_t buyer) {
    std::vector<Token> found;
    std::ranges::copy_if(lot.singular, std::back_inserter(found), [&](const Token& t) {
        return t && (t->flags & (kShown | kMemory | kDeleted | kShopping)) == (kShown | kShopping) && !t->properties.empty() && t->properties[0] == buyer;
    });
    return found;
}

void ShoppingCart::update(const Inventory& lot, std::int16_t buyer) {
    const auto carried = carriedBy(lot, buyer);
    const auto isIn = [](const std::vector<Token>& list, const Token& token) { return std::ranges::find(list, token) != list.end(); };
    std::erase_if(items_, [&](const Token& t) { return !isIn(carried, t); });
    std::ranges::copy_if(carried, std::back_inserter(items_), [&](const Token& t) { return !isIn(items_, t); });
}

void ShoppingCart::takeOut(const Token& token) {
    token->flags |= kDeleted;
    std::erase(items_, token);
}

void ShoppingCart::remove(std::size_t item) {
    if (item >= items_.size()) {
        return;
    }
    const Token token = items_[item];
    history_.resize(done_);
    history_.push_back(token);
    ++done_;
    takeOut(token);
}

void ShoppingCart::undo() {
    if (canUndo()) {
        const Token& token = history_[--done_];
        token->flags = static_cast<std::uint16_t>((token->flags & ~kDeleted) | kShown);
        items_.push_back(token);
    }
}

void ShoppingCart::redo() {
    if (canRedo()) {
        takeOut(history_[done_++]);
    }
}

std::vector<ShoppingCart::Token> ShoppingCart::close() {
    history_.resize(done_);
    done_ = 0;
    items_.clear();
    return std::exchange(history_, {});
}

} // namespace ts2::sim
