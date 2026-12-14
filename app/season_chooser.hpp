#pragma once

#include "ui/screen.hpp"

#include <array>

namespace app {

// The Season Chooser (Seasons): one button per quadrant of the year shows its season and opens a
// fan of the four seasons. OK can't be pressed while a fan is open.
class SeasonChooser {
public:
    // Each quadrant's season: 0 spring, 1 summer, 2 fall, 3 winter.
    using Seasons = std::array<int, 4>;

    // False when the script is missing or a season is out of range.
    bool open(ts2::ui::Screen& screen, int width, int height, const Seasons& seasons);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    struct Answer {
        enum class Kind { None, Cancel, Ok } kind = Kind::None;
        Seasons seasons{};  // for Ok
    };
    Answer clicked(ts2::ui::Screen& screen, int window);

private:
    void showSeason(ts2::ui::Screen& screen, int quadrant, int season);
    void uncheck(ts2::ui::Screen& screen, int quadrant);
    // -1 closes every fan.
    void showFan(ts2::ui::Screen& screen, int quadrant);

    int root_ = -1;
    int modalBefore_ = -1;
    Seasons seasons_{};
};

} // namespace app
