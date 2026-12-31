// A chimney is a chain of objects from the bottom up, the mantle or hearth included. Each names the one below and above it.
#include "lot_life.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <set>

namespace app {

namespace {

using ts2::sim::FireplacePiece;

constexpr std::int32_t kTile = 65536;

bool onTile(const ts2::sim::SimObject& object, std::int32_t x, std::int32_t y, std::int32_t level) {
    return object.x != ts2::sim::kOffLot && object.y != ts2::sim::kOffLot && object.level == level && object.x / kTile == x &&
           object.y / kTile == y;
}

} // namespace

LotLife::FireplaceLink LotLife::fireplaceLink(std::uint32_t object) {
    auto* o = lotObject(object);
    const auto kind = o != nullptr ? fireplacePiece(*o) : std::int16_t{0};
    // The tree may have deleted the object.
    o = lotObject(object);
    if (o == nullptr || kind < static_cast<std::int16_t>(FireplacePiece::Mantle) || kind > static_cast<std::int16_t>(FireplacePiece::Foundation)) {
        return {};
    }
    const auto linked = [&](std::int16_t id) { return id > 0 && handHas(static_cast<std::uint32_t>(id)) ? handLead(static_cast<std::uint32_t>(id)) : 0u; };
    return {linked(o->thread.temps[0]), linked(o->thread.temps[1]), static_cast<FireplacePiece>(kind)};
}

std::uint32_t LotLife::firesideOf(std::uint32_t object) {
    const std::uint32_t lead = handLead(object);
    const auto link = fireplaceLink(lead);
    return link.kind == FireplacePiece::Chimney && link.below != 0 && ts2::sim::isFireside(fireplaceLink(link.below).kind) ? link.below : lead;
}

std::vector<std::uint32_t> LotLife::fireplaceChain(std::uint32_t object) {
    constexpr std::size_t kLongest = 256;  // a broken save can link the pieces in a loop
    const std::uint32_t start = handLead(object);
    std::set<std::uint32_t> seen{start};
    // A neighbour that doesn't name the piece back belongs to another chimney.
    const auto next = [&](std::uint32_t from, std::uint32_t FireplaceLink::*way, std::uint32_t FireplaceLink::*back) -> std::uint32_t {
        const std::uint32_t to = fireplaceLink(from).*way;
        return to != 0 && seen.size() < kLongest && fireplaceLink(to).*back == from && seen.insert(to).second ? to : 0u;
    };
    std::vector<std::uint32_t> chain{start};
    while (const std::uint32_t below = next(chain.back(), &FireplaceLink::below, &FireplaceLink::above)) {
        chain.push_back(below);
    }
    std::ranges::reverse(chain);
    while (const std::uint32_t above = next(chain.back(), &FireplaceLink::above, &FireplaceLink::below)) {
        chain.push_back(above);
    }
    return chain;
}

void LotLife::linkFireplace(std::span<const std::uint32_t> chain) {
    constexpr std::uint16_t kLinkFunction = 0x23;  // OBJf entry, which also picks the piece's model
    std::vector<std::uint32_t> pieces;
    std::ranges::copy_if(chain, std::back_inserter(pieces), [this](std::uint32_t id) { return handHas(id); });
    // Twice, as a piece's model depends on the links of all the others.
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const std::array<std::int16_t, 2> neighbours{i > 0 ? static_cast<std::int16_t>(pieces[i - 1]) : std::int16_t{-1},
                                                         i + 1 < pieces.size() ? static_cast<std::int16_t>(pieces[i + 1]) : std::int16_t{-1}};
            for (const std::int16_t id : handGroup(pieces[i])) {
                sim_->runObjectFunction(id, kLinkFunction, neighbours);
            }
        }
    }
}

bool LotLife::chimneyTileFree(std::uint32_t piece, std::span<const std::uint32_t> chimney) {
    constexpr std::size_t kPlacementFlags = 0x2A;
    constexpr std::uint16_t kSharesTile = 0x0001;
    auto& world = sim_->world();
    return std::ranges::all_of(handGroup(piece), [&](std::int16_t id) {
        const auto* part = world.find(id);
        if (part == nullptr) {
            return false;
        }
        const std::int32_t x = part->x / kTile, y = part->y / kTile, level = part->level;
        // The lot's grids have x and y the other way round.
        for (int quarter = 0; level == 1 && quarter < 4; ++quarter) {
            if (world.poolQuarter(0, y, x, quarter)) {
                return false;
            }
        }
        const auto* inTheWay = world.nextAfter(std::int16_t{0}, [&](const ts2::sim::SimObject& o) {
            return onTile(o, x, y, level) && (static_cast<std::uint16_t>(o.data[kPlacementFlags]) & kSharesTile) == 0 &&
                   std::ranges::find(chimney, handLead(static_cast<std::uint32_t>(o.id))) == chimney.end();
        });
        return inTheWay == nullptr;
    });
}

std::optional<std::uint32_t> LotLife::addChimneyPiece(std::uint32_t guid, const HandSpot& spot, float elevation) {
    const auto id = handCreate(guid);
    if (!id) {
        return std::nullopt;
    }
    if (handPlaceRefusal(*id, spot)) {
        handDrop(*id);
        return std::nullopt;
    }
    HandSpot raised = spot;
    raised.elevation = elevation;
    handPut(*id, raised);
    return id;
}

LotLife::StandingChimney LotLife::chimneyBehind(std::uint32_t mantle) {
    const auto parts = handGroup(mantle);
    if (parts.size() < 2) {
        return {};
    }
    auto& world = sim_->world();
    std::size_t matched = 0;
    bool behind = false;
    StandingChimney found;
    for (const std::int16_t id : parts) {
        const auto* part = world.find(id);
        if (part == nullptr) {
            return {};
        }
        const auto offset = ts2::sim::chimneyOffset(part->data[1]);
        const std::int32_t x = part->x / kTile + offset[0], y = part->y / kTile + offset[1], level = part->level;
        for (const std::int16_t other : world.idsIncludingRemoved([&](const ts2::sim::SimObject& o) { return !o.removed && onTile(o, x, y, level); })) {
            const auto piece = static_cast<std::uint32_t>(other);
            const auto link = fireplaceLink(piece);
            behind = behind || link.kind == FireplacePiece::Chimney || link.kind == FireplacePiece::Cap;
            const auto* o = lotObject(piece);
            const bool bottomCap = link.kind == FireplacePiece::Cap && o != nullptr && std::abs(o->elevation) < 0.001f;
            if (link.kind != FireplacePiece::Chimney && !bottomCap) {
                continue;
            }
            // A sledgehammered mantle leaves its name behind, and a new one can get its id.
            const auto below = fireplaceLink(link.below);
            if (link.below != 0 && below.kind == FireplacePiece::Mantle && below.above == handLead(piece)) {
                return {0, true};
            }
            found.piece = found.piece == 0 ? handLead(piece) : found.piece;
            ++matched;
        }
    }
    // A chimney at a quarter turn is behind some of the parts only. A cap over another one
    // can't be joined.
    return !behind || matched == parts.size() ? found : StandingChimney{0, true};
}

} // namespace app
