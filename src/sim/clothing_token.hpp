#pragma once

#include "formats/scenegraph.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::sim {

struct Inventory;
struct InventoryToken;

// "Token - Shopping - Clothing" (0x1085F757): the clothes a Sim is about to buy in a shop, or had
// suggested to them, kept in the lot's inventory until the Sim pays.
struct ClothingChoice {
    std::int16_t buyer = 0;        // the neighbor who pays
    std::int16_t outfit = 0;       // the outfit's number, as in person data 0x08
    std::uint32_t category = 1;    // and its flag, as age data keys its lists
    std::int32_t price = 0;        // of one piece
    std::int32_t value = 0;        // what one piece cost the shop
    bool collar = false;           // pet collars, whose cart is a token apart from the clothes'
};

struct ClothingPurchase {
    ClothingChoice choice;
    std::vector<scenegraph::Link> pieces;
};

// Keeps suggested pieces in the lot's inventory, in the token of an earlier suggestion of the same
// buyer, outfit and prices when there is one. Gives how many more pieces it holds than before.
int storeSuggestedClothes(Inventory& lot, const ClothingChoice& choice, std::span<const scenegraph::Link> pieces);

// What the buyer took from a rack and hasn't paid for yet, at this outfit and these prices.
std::vector<scenegraph::Link> clothesCart(const Inventory& lot, const ClothingChoice& choice);
// Keeps `pieces` as that cart. An empty cart takes its token out. Gives how many more pieces it holds
// than before, below 0 when some were put back.
int storeClothesCart(Inventory& lot, const ClothingChoice& choice, std::span<const scenegraph::Link> pieces);

// Nothing for another kind of token, or one whose values don't make whole pieces.
std::optional<ClothingPurchase> readClothingToken(const InventoryToken& token);

} // namespace ts2::sim
