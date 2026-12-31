#include "chimney_hand.hpp"

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

namespace app {

using ts2::sim::FireplacePiece;

LotLife::HandSpot ChimneyHand::spotFor(const LotLife::HandSpot& mantle, int storey) {
    const auto offset = ts2::sim::chimneyOffset(mantle.facing);
    return {mantle.x + static_cast<float>(offset[0]), mantle.y + static_cast<float>(offset[1]), storey, mantle.facing};
}

void ChimneyHand::hold(LotLife& lot, std::uint32_t object) {
    release(lot);
    if (!planner_.known || !planner_.plan || !lot.handIsFireplace(object)) {
        return;
    }
    const auto item = lot.handSale(object);
    if (!item || !planner_.known(item->guid)) {
        return;
    }
    held_ = lot.handLead(object);
    guid_ = item->guid;
    hearth_ = lot.fireplaceLink(held_).kind == FireplacePiece::Hearth;
}

void ChimneyHand::lift(LotLife& lot, std::uint32_t object) {
    hold(lot, object);
    if (held_ == 0) {
        return;
    }
    lifted_ = lot.fireplaceChain(held_);
    Pieces others;
    std::ranges::copy_if(lifted_, std::back_inserter(others), [this](std::uint32_t id) { return id != held_; });
    if (std::ranges::any_of(others, [&](std::uint32_t id) { return ts2::sim::isFireside(lot.fireplaceLink(id).kind); })) {
        rest_ = std::move(others);
        lot.linkFireplace(rest_);
    } else {
        for (const std::uint32_t id : others) {
            take(lot, id, taken_, takenValue_);
        }
    }
    lot.linkFireplace(std::span(&held_, 1));
}

bool ChimneyHand::wouldStrand(LotLife& lot, std::uint32_t object) const {
    if (!planner_.known || !lot.handIsFireplace(object)) {
        return false;
    }
    const auto item = lot.handSale(object);
    return (!item || !planner_.known(item->guid)) && lot.fireplaceChain(lot.handLead(object)).size() > 1;
}

void ChimneyHand::take(LotLife& lot, std::uint32_t piece, Pieces& taken, std::int32_t& value) {
    const auto sale = lot.handSale(piece);
    if (lot.handKeep(piece, 0)) {
        taken.push_back(piece);
        value += sale ? sale->value : 0;
    }
}

bool ChimneyHand::build(LotLife& lot, const LotLife::HandSpot& spot, bool joins) {
    const auto plan = planner_.plan(guid_, spot, hearth_, joins);
    if (!plan) {
        return false;
    }
    for (const auto& piece : plan->pieces) {
        const auto made = lot.addChimneyPiece(piece.guid, piece.spot, piece.elevation);
        if (made) {
            built_.push_back(*made);
        }
        if (!made || (piece.needsFreeTile && !lot.chimneyTileFree(*made, built_))) {
            dropBuilt(lot);
            return false;
        }
    }
    chain_ = built_;
    chain_.insert(chain_.begin() + static_cast<std::ptrdiff_t>(std::min(plan->below, chain_.size())), held_);
    return true;
}

void ChimneyHand::dropBuilt(LotLife& lot) {
    for (const std::uint32_t id : built_) {
        lot.handDrop(id);
    }
    built_.clear();
    chain_.clear();
}

bool ChimneyHand::show(LotLife& lot, const LotLife::HandSpot& spot) {
    drop(lot);
    if (held_ == 0) {
        return true;
    }
    if (!hearth_) {
        const auto standing = lot.chimneyBehind(held_);
        if (standing.refused) {
            return false;
        }
        if (standing.piece != 0) {
            joined_ = standing.piece;
            return true;
        }
    }
    if (!build(lot, spot, false)) {
        return false;
    }
    lot.linkFireplace(chain_);
    return true;
}

void ChimneyHand::drop(LotLife& lot) {
    unsettle(lot);
    joined_ = 0;
    if (!built_.empty()) {
        dropBuilt(lot);
        lot.linkFireplace(std::span(&held_, 1));
    }
    chain_.clear();
}

void ChimneyHand::turnPieces(LotLife& lot, std::span<const std::uint32_t> pieces, const LotLife::HandSpot& spot) {
    for (const std::uint32_t id : pieces) {
        const auto at = lot.handSpotOf(id);
        const auto kind = lot.fireplaceLink(id).kind;
        if (!at || (kind == FireplacePiece::Mantle && at->facing != spot.facing)) {
            return;
        }
        auto to = spotFor(spot, at->storey);
        to.elevation = at->elevation;
        if (!ts2::sim::isFireside(kind) && (at->facing != to.facing || at->x != to.x || at->y != to.y)) {
            lot.handPut(id, to);
            turned_.push_back({id, *at, to});
        }
    }
}

bool ChimneyHand::settle(LotLife& lot, const LotLife::HandSpot& spot) {
    if (held_ == 0) {
        return true;
    }
    if (joined_ == 0 && chain_.empty() && !show(lot, spot)) {
        return false;
    }
    if (joined_ == 0) {
        return true;
    }
    auto standing = lot.fireplaceChain(joined_);
    const auto at = std::ranges::find(standing, joined_);
    if (at == standing.end()) {
        return false;
    }
    const auto below = at - standing.begin();
    joinedChain_ = std::move(standing);
    settled_ = true;
    const auto from = std::span<const std::uint32_t>(joinedChain_).subspan(static_cast<std::size_t>(below));
    Pieces chain(joinedChain_.begin(), joinedChain_.begin() + below);
    if (lot.fireplaceLink(joined_).kind == FireplacePiece::Chimney) {
        turnPieces(lot, from, spot);
        chain.push_back(held_);
        chain.insert(chain.end(), from.begin(), from.end());
    } else {
        // The chimney ended here, so it gets a new end above the mantle.
        for (const std::uint32_t id : from) {
            take(lot, id, joinedTaken_, joinedValue_);
        }
        if (!build(lot, spot, true)) {
            unsettle(lot);
            return false;
        }
        chain.insert(chain.end(), chain_.begin(), chain_.end());
    }
    chain_ = std::move(chain);
    lot.linkFireplace(chain_);
    return true;
}

void ChimneyHand::unsettle(LotLife& lot) {
    if (!std::exchange(settled_, false)) {
        return;
    }
    dropBuilt(lot);
    for (const std::uint32_t id : joinedTaken_) {
        (void)lot.handRestore(id, 0);
    }
    for (const auto& piece : turned_ | std::views::reverse) {
        lot.handPut(piece.object, piece.from);
    }
    lot.linkFireplace(joinedChain_);
    lot.linkFireplace(std::span(&held_, 1));
    joinedChain_.clear();
    joinedTaken_.clear();
    joinedValue_ = 0;
    turned_.clear();
}

std::int32_t ChimneyHand::cost(LotLife& lot) {
    std::int32_t total = -takenValue_ - joinedValue_;
    for (const std::uint32_t id : built_) {
        total += lot.handPurchasePrice(id);
    }
    return total;
}

std::optional<ChimneyHand::Change> ChimneyHand::keep() {
    if (held_ == 0) {
        return std::nullopt;
    }
    Change change;
    change.fireplace = held_;
    change.taken = std::exchange(taken_, {});
    change.taken.insert(change.taken.end(), joinedTaken_.begin(), joinedTaken_.end());
    change.built = std::exchange(built_, {});
    change.turned = std::exchange(turned_, {});
    // The fireplace's own chain is linked last.
    if (settled_) {
        change.before.push_back(std::move(joinedChain_));
    }
    change.before.push_back(lifted_.empty() ? Pieces{held_} : std::move(lifted_));
    change.after.push_back(std::move(rest_));
    change.after.push_back(std::move(chain_));
    settled_ = false;
    joinedTaken_.clear();
    return change;
}

std::optional<ChimneyHand::Change> ChimneyHand::sell(LotLife& lot) {
    drop(lot);
    if (held_ == 0 || lifted_.empty()) {
        return std::nullopt;
    }
    Change change;
    change.fireplace = held_;
    change.taken = std::exchange(taken_, {});
    change.before.push_back(std::move(lifted_));
    change.after.push_back(std::move(rest_));
    return change;
}

void ChimneyHand::putBack(LotLife& lot) {
    drop(lot);
    for (const std::uint32_t id : taken_) {
        (void)lot.handRestore(id, 0);
    }
    lot.linkFireplace(lifted_);
    taken_.clear();
    lifted_.clear();
}

void ChimneyHand::leaveStanding(LotLife& lot) {
    std::erase(lifted_, held_);
    putBack(lot);
}

void ChimneyHand::release(LotLife& lot) {
    drop(lot);
    *this = ChimneyHand{std::move(planner_)};
}

bool ChimneyHand::undo(LotLife& lot, const Change& change) {
    if (!lot.handHas(change.fireplace) ||
        !std::ranges::all_of(change.built, [&](std::uint32_t id) { return lot.handHas(id) && lot.handKeep(id, 0); }) ||
        !std::ranges::all_of(change.taken, [&](std::uint32_t id) { return lot.handRestore(id, 0); })) {
        return false;
    }
    for (const auto& piece : change.turned | std::views::reverse) {
        lot.handPut(piece.object, piece.from);
    }
    for (const auto& chain : change.before) {
        lot.linkFireplace(chain);
    }
    return true;
}

bool ChimneyHand::redo(LotLife& lot, const Change& change) {
    if (!lot.handHas(change.fireplace) ||
        !std::ranges::all_of(change.taken, [&](std::uint32_t id) { return lot.handHas(id) && lot.handKeep(id, 0); }) ||
        !std::ranges::all_of(change.built, [&](std::uint32_t id) { return lot.handRestore(id, 0); })) {
        return false;
    }
    for (const auto& piece : change.turned) {
        lot.handPut(piece.object, piece.to);
    }
    for (const auto& chain : change.after) {
        lot.linkFireplace(chain);
    }
    return true;
}

} // namespace app
