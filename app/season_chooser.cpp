#include "season_chooser.hpp"

#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kSeasonChooser = 0xDAFE0050;
constexpr std::uint32_t kOk = 0x11111111, kCancel = 0x22222222;
// A button's low 16 bits hold one bit per season (spring to winter) in its quadrant's nibble.
// 0x0001xxxx are the quadrant buttons, 0x0002xxxx the fan buttons and 0x0008000n the fans.
constexpr std::uint32_t kQuadrantButton = 0x00010000, kFanButton = 0x00020000, kFan = 0x00080000;
constexpr int kSeasons = 4, kQuadrants = 4;

constexpr std::uint32_t seasonBits(int quadrant, int season) {
    return 1u << static_cast<unsigned>(season + 4 * quadrant);
}

// -1 when no bit is set.
int quadrantOf(std::uint32_t bits) {
    for (int q = 0; q < kQuadrants; ++q) {
        if ((bits >> (4 * q) & 0xF) != 0) {
            return q;
        }
    }
    return -1;
}

int seasonOf(std::uint32_t bits) {
    for (int s = 0; s < kSeasons; ++s) {
        if ((bits & (0x1111u << s)) != 0) {
            return s;
        }
    }
    return -1;
}

} // namespace

bool SeasonChooser::open(ts2::ui::Screen& screen, int width, int height, const Seasons& seasons) {
    close(screen);
    for (const int s : seasons) {
        if (s < 0 || s >= kSeasons) {
            return false;
        }
    }
    root_ = screen.load(kScripts, kSeasonChooser, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    for (int q = 0; q < kQuadrants; ++q) {
        showSeason(screen, q, seasons[static_cast<std::size_t>(q)]);
    }
    showFan(screen, -1);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void SeasonChooser::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
}

void SeasonChooser::showSeason(ts2::ui::Screen& screen, int quadrant, int season) {
    seasons_[static_cast<std::size_t>(quadrant)] = season;
    for (int s = 0; s < kSeasons; ++s) {
        screen.setVisible(screen.find(root_, kQuadrantButton | seasonBits(quadrant, s)), s == season);
    }
}

void SeasonChooser::uncheck(ts2::ui::Screen& screen, int quadrant) {
    for (int s = 0; s < kSeasons; ++s) {
        screen.setChecked(screen.find(root_, kQuadrantButton | seasonBits(quadrant, s)), false);
    }
}

void SeasonChooser::showFan(ts2::ui::Screen& screen, int quadrant) {
    for (int q = 0; q < kQuadrants; ++q) {
        screen.setVisible(screen.find(root_, kFan | 1u << static_cast<unsigned>(q)), q == quadrant);
        if (quadrant >= 0 && q != quadrant) {
            uncheck(screen, q);
        }
    }
    screen.setEnabled(screen.find(root_, kOk), quadrant < 0);
}

SeasonChooser::Answer SeasonChooser::clicked(ts2::ui::Screen& screen, int window) {
    Answer answer;
    if (root_ < 0) {
        return answer;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        answer.kind = Answer::Kind::Ok;
        answer.seasons = seasons_;
        return answer;
    }
    if (id == kCancel) {
        answer.kind = Answer::Kind::Cancel;
        return answer;
    }
    const std::uint32_t bits = id & 0xFFFF;
    const int quadrant = quadrantOf(bits);
    const int season = seasonOf(bits);
    if (quadrant < 0 || season < 0) {
        return answer;
    }
    if ((id & ~0xFFFFu) == kQuadrantButton) {
        screen.setChecked(window, !screen.checked(window));
        showFan(screen, screen.checked(window) ? quadrant : -1);
    } else if ((id & ~0xFFFFu) == kFanButton) {
        uncheck(screen, quadrant);
        showSeason(screen, quadrant, season);
        showFan(screen, -1);
    }
    return answer;
}

} // namespace app
