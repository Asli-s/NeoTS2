#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::sim {

// Why a spot fails the placement test: the game's placement error code (0 for a failure with no
// message) and where its message points, as a position (x, y in tiles) on a level.
struct PlacementError {
    std::int16_t code = 0;
    float x = 0, y = 0;
    std::int32_t level = 1;
};

// The codes whose message lists the places an object may stand in.
bool listsPlaces(std::int16_t code);

// Everything wrong with a spot. The game tests every rule and shows one message, that of the lowest
// code. A list of places counts as 9, so a spot off the lot (2) or a wall in the way (8) comes before it
// and an object in the way (0xC) after it.
class PlacementErrors {
public:
    // With `firstOnly` the test may stop at the first error, when only whether the spot fits is asked.
    explicit PlacementErrors(bool firstOnly = false) : firstOnly_(firstOnly) {}

    void add(const PlacementError& error) { errors_.push_back(error); }
    // Drops every other error.
    void replace(const PlacementError& error) { errors_.assign(1, error); }
    [[nodiscard]] bool enough() const { return firstOnly_ && !errors_.empty(); }
    [[nodiscard]] std::size_t count() const { return errors_.size(); }
    // The first error added with this code.
    [[nodiscard]] std::optional<PlacementError> find(std::int16_t code) const;
    // The error to show. Of equal ones at different spots it is the one with the lowest y, then x. The
    // game orders errors that name an object by where the object is in memory, and here the first found
    // is taken.
    [[nodiscard]] std::optional<PlacementError> shown() const;

private:
    bool firstOnly_ = false;
    std::vector<PlacementError> errors_;
};

} // namespace ts2::sim
