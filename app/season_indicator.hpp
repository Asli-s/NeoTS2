#pragma once

#include "ui/screen.hpp"

#include <array>
#include <optional>

namespace app {

// The live panel's season meter (Seasons): the season of each of the neighborhood's four quadrants
// in turn, the current one highlighted with how far through it the neighborhood is, and a tooltip
// with the days left over the current one.
class SeasonIndicator {
public:
    struct State {
        int quadrant = 0;                // the current quadrant, 0-3
        int daysLeft = 0;                // the current season's days left
        int daysAdded = 0;               // days added to it, -1 for a season that never ends
        int seasonLength = 0;            // the current season's standard length in days
        std::array<int, 4> seasons{};    // each quadrant's season: 0 spring, 1 summer, 2 fall, 3 winter

        bool operator==(const State&) const = default;
    };

    // `indicator` is the panel's Season Indicator window.
    void attach(ts2::ui::Screen& screen, int indicator);
    void show(const State& state);

private:
    void showSeason(int position, int season);
    void highlight(int quadrant);
    void showProgress(const State& state);
    void showTips(const State& state);
    // The season a position shows, 4 for none.
    int shownSeason(int position) const;

    ts2::ui::Screen* screen_ = nullptr;
    int indicator_ = -1;
    std::array<int, 4> positions_{-1, -1, -1, -1}, states_{-1, -1, -1, -1}, tips_{-1, -1, -1, -1};
    int highlighted_ = -1;  // the quadrant highlighted, -1 for none
    std::optional<State> shown_;
};

} // namespace app
