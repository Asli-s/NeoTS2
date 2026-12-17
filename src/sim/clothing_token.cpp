#include "sim/clothing_token.hpp"

#include "sim/inventory.hpp"

#include <algorithm>
#include <memory>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kClothingToken = 0x1085F757;
constexpr std::uint16_t kShoppingFlags = 0x01 | 0x08;  // visible, shopping
constexpr std::int16_t kSuggested = 2;

// The token's values. The totals are for all its pieces, in ten thousands and the rest. From kPieces
// each piece has eight: its key's type, group and two instance halves, low 16 bits first.
enum Value : std::size_t {
    kBuyer = 0, kPriceHigh = 1, kPriceLow = 2, kValueHigh = 3, kValueLow = 4, kState = 5, kCategory = 9, kOutfit = 10,
    kPiecePrice = 11, kPieceValue = 12, kPieces = 13
};
constexpr std::size_t kPieceSize = 8;
constexpr std::int32_t kTenThousand = 10000;

bool holdsClothes(const InventoryToken& token) {
    return token.guid == kClothingToken && token.properties.size() >= kPieces && (token.properties.size() - kPieces) % kPieceSize == 0;
}

} // namespace

int storeSuggestedClothes(Inventory& lot, const ClothingChoice& choice, std::span<const scenegraph::Link> pieces) {
    const auto sameSuggestion = [&](const std::shared_ptr<InventoryToken>& t) {
        if (!t || !holdsClothes(*t)) {
            return false;
        }
        const auto& v = t->properties;
        return v[kBuyer] == choice.buyer && v[kState] == kSuggested && v[kOutfit] == choice.outfit && v[kPiecePrice] == choice.price &&
               v[kPieceValue] == choice.value;
    };
    const auto known = std::ranges::find_if(lot.singular, sameSuggestion);
    std::shared_ptr<InventoryToken> token;
    if (known != lot.singular.end()) {
        token = *known;
    } else {
        token = std::make_shared<InventoryToken>();
        token->guid = kClothingToken;
        token->flags = kShoppingFlags;
        token->properties.resize(kPieces);
        lot.singular.push_back(token);
    }
    auto& v = token->properties;
    const auto before = static_cast<int>((v.size() - kPieces) / kPieceSize);
    const auto count = static_cast<std::int64_t>(pieces.size());
    const auto total = [&](std::int32_t each, std::size_t high, std::size_t low) {
        const std::int64_t all = each * count;
        v[high] = static_cast<std::int16_t>(all / kTenThousand);
        v[low] = static_cast<std::int16_t>(all % kTenThousand);
    };
    v[kBuyer] = choice.buyer;
    total(choice.price, kPriceHigh, kPriceLow);
    total(choice.value, kValueHigh, kValueLow);
    v[kState] = kSuggested;
    v[kCategory] = static_cast<std::int16_t>(choice.category);
    v[kOutfit] = choice.outfit;
    v[kPiecePrice] = static_cast<std::int16_t>(choice.price);
    v[kPieceValue] = static_cast<std::int16_t>(choice.value);
    // BUGFIX: the game writes fewer pieces over an earlier suggestion's without dropping the rest, so
    // a dress suggested after a top and trousers leaves the trousers on the token too.
    v.resize(kPieces);
    for (const auto& piece : pieces) {
        for (const std::uint32_t part : {piece.type, piece.group, piece.instance, piece.instanceHigh}) {
            v.push_back(static_cast<std::int16_t>(part & 0xFFFF));
            v.push_back(static_cast<std::int16_t>(part >> 16));
        }
    }
    return static_cast<int>(count) - before;
}

std::optional<ClothingPurchase> readClothingToken(const InventoryToken& token) {
    if (!holdsClothes(token)) {
        return std::nullopt;
    }
    const auto& v = token.properties;
    ClothingPurchase purchase;
    purchase.choice = {v[kBuyer], v[kOutfit], static_cast<std::uint16_t>(v[kCategory]), v[kPiecePrice], v[kPieceValue]};
    for (std::size_t at = kPieces; at < v.size(); at += kPieceSize) {
        const auto joined = [&](std::size_t i) {
            return static_cast<std::uint32_t>(static_cast<std::uint16_t>(v[at + i])) |
                   static_cast<std::uint32_t>(static_cast<std::uint16_t>(v[at + i + 1])) << 16;
        };
        purchase.pieces.push_back({joined(0), joined(2), joined(4), joined(6)});
    }
    return purchase;
}

} // namespace ts2::sim
