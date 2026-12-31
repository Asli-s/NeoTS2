#pragma once

#include "lot_life.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace app {

// The chimney of the fireplace or stove in the hand, built anew at each spot it fits.
// A mantle in front of a standing chimney joins it instead.
class ChimneyHand {
public:
    struct Plan {
        struct Piece {
            std::uint32_t guid = 0;
            LotLife::HandSpot spot;
            float elevation = 0;
            bool needsFreeTile = false;
        };
        std::vector<Piece> pieces;
        std::size_t below = 0;
    };
    struct Planner {
        std::function<bool(std::uint32_t mantle)> known;
        // `joins` is for a mantle over the lower part of a standing chimney.
        std::function<std::optional<Plan>(std::uint32_t mantle, const LotLife::HandSpot& spot, bool hearth, bool joins)> plan;
    };
    struct Change {
        struct Turned {
            std::uint32_t object = 0;
            LotLife::HandSpot from, to;
        };
        std::uint32_t fireplace = 0;
        std::vector<std::uint32_t> taken, built;
        std::vector<Turned> turned;
        std::vector<std::vector<std::uint32_t>> before, after;
    };

    ChimneyHand() = default;
    static LotLife::HandSpot spotFor(const LotLife::HandSpot& mantle, int storey);
    void setPlanner(Planner planner) { planner_ = std::move(planner); }
    void hold(LotLife& lot, std::uint32_t object);
    // The chimney stays when another fireplace uses it.
    void lift(LotLife& lot, std::uint32_t object);
    std::span<const std::uint32_t> aside() const { return taken_; }
    // Whether the chimney can't be built anew, as fireplaces.txt doesn't list the fireplace.
    bool wouldStrand(LotLife& lot, std::uint32_t object) const;
    // False when the chimney doesn't fit at `spot`.
    bool show(LotLife& lot, const LotLife::HandSpot& spot);
    void drop(LotLife& lot);
    // Joins the standing chimney show() found.
    bool settle(LotLife& lot, const LotLife::HandSpot& spot);
    void unsettle(LotLife& lot);
    // What the new pieces cost, less the value of those taken away.
    std::int32_t cost(LotLife& lot);
    std::optional<Change> keep();
    std::optional<Change> sell(LotLife& lot);
    void putBack(LotLife& lot);
    // The fireplace goes into an inventory and its chimney stays on the lot.
    void leaveStanding(LotLife& lot);
    void release(LotLife& lot);

    // False when a piece is gone for good or the fireplace is in an inventory.
    static bool undo(LotLife& lot, const Change& change);
    static bool redo(LotLife& lot, const Change& change);

private:
    using Pieces = std::vector<std::uint32_t>;
    bool build(LotLife& lot, const LotLife::HandSpot& spot, bool joins);
    void dropBuilt(LotLife& lot);
    void take(LotLife& lot, std::uint32_t piece, Pieces& taken, std::int32_t& value);
    // Stops at the next mantle that faces another way.
    void turnPieces(LotLife& lot, std::span<const std::uint32_t> pieces, const LotLife::HandSpot& spot);

    explicit ChimneyHand(Planner planner) : planner_(std::move(planner)) {}

    Planner planner_;
    std::uint32_t held_ = 0;
    std::uint32_t guid_ = 0;
    bool hearth_ = false;
    Pieces lifted_, rest_;  // its old chain, and what still stands of it
    Pieces taken_;
    std::int32_t takenValue_ = 0;
    Pieces built_, chain_;  // the new pieces, and the whole new chain
    std::uint32_t joined_ = 0;
    bool settled_ = false;
    Pieces joinedChain_, joinedTaken_;
    std::int32_t joinedValue_ = 0;
    std::vector<Change::Turned> turned_;
};

} // namespace app
