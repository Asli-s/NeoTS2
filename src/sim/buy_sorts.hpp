#pragma once

#include "sim/move_in_rules.hpp"

#include <cstdint>

namespace ts2::sim {

// The object data that sorts Buy mode's catalog, each a set of flags: rooms (OBJD 0x27), functions
// (0x28), function subsorts (0x5E) and community uses (0x64).
struct BuySorts {
    std::uint16_t rooms = 0, functions = 0, subsorts = 0, communities = 0;
};

// Community lots and hotels sort goods by community use, where every other lot sorts them by room.
constexpr bool sortsByCommunity(std::uint8_t lotType) {
    return lotType == lot_type::kCommunity || lotType == lot_type::kHotel;
}

// Whether goods stay out of Buy and Build mode's catalogs on lots of this type. OBJD 0x69 has a bit for
// each lot type they are hidden on.
constexpr bool hiddenOnLot(std::uint16_t hiddenLotTypes, std::uint8_t lotType) {
    return lotType < 16 && (hiddenLotTypes >> lotType & 1) != 0;
}

// Every lot takes building parts (OBJD 0x45).
constexpr bool soldForLot(std::uint16_t buildType, std::uint16_t rooms, std::uint16_t communities, std::uint8_t lotType) {
    return buildType != 0 || (sortsByCommunity(lotType) ? communities : rooms) != 0;
}

// Whether the function sort lists goods under a function and a subsort of it (0 for all). Lots that
// sort by community use list only goods with one, and while buying at wholesale those with a room too.
constexpr bool inFunctionSort(const BuySorts& goods, int function, int subsort, bool byCommunity, bool wholesale) {
    const bool offered = byCommunity ? goods.communities != 0 || (wholesale && goods.rooms != 0) : goods.rooms != 0;
    return offered && (goods.functions & function) != 0 && (subsort == 0 || (goods.subsorts & subsort) != 0);
}

// Whether the room or the community sort lists goods under one of its groups, `flags` being the
// goods' rooms or community uses, and a function in it (0 for all).
constexpr bool inGroupSort(std::uint16_t flags, std::uint16_t functions, int group, int function) {
    return (flags & group) != 0 && (function == 0 || (functions & function) != 0);
}

} // namespace ts2::sim
