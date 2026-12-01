#include "season_indicator.hpp"

#include "content/ui_text.hpp"

#include <algorithm>
#include <cstdint>
#include <string>

namespace app {

namespace {

// Each quadrant's place on the meter holds a button per season (spring, summer, fall, winter), and
// has its own progress picture and tooltip button.
constexpr std::uint32_t kPositions = 0xB000, kSeasonButtons = 0xA000, kProgress = 0xC000, kTips = 0xD001;
constexpr int kSeasons = 4, kNoSeason = 4;
// A progress picture holds four frames side by side, a quarter of the season each.
constexpr int kProgressFrames = 4;
// The tooltips: Live text table 0x1F4, a line by season for a season that never ends, for its last
// day and for the days left (with the count).
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kSeasonText = 0x1F4;
constexpr std::uint32_t kNeverEnds[] = {0x1A, 0x1B, 0x18, 0x19};
constexpr std::uint32_t kLastDay[] = {0x16, 0x17, 0x14, 0x15};
constexpr std::uint32_t kDaysLeft[] = {0x11, 0x12, 0x0F, 0x10};

bool validQuadrant(int q) { return q >= 0 && q < kSeasons; }

} // namespace

void SeasonIndicator::attach(ts2::ui::Screen& screen, int indicator) {
    screen_ = &screen;
    indicator_ = indicator;
    for (int i = 0; i < kSeasons; ++i) {
        const auto n = static_cast<std::uint32_t>(i);
        positions_[n] = screen.find(indicator, kPositions + n);
        states_[n] = screen.find(indicator, kProgress + n);
        tips_[n] = screen.find(indicator, kTips + n);
    }
    highlighted_ = -1;
    shown_.reset();
}

void SeasonIndicator::show(const State& state) {
    if (screen_ == nullptr || indicator_ < 0 || shown_ == state) {
        return;
    }
    shown_ = state;
    highlight(state.quadrant);
    showProgress(state);
    for (int i = 0; i < kSeasons; ++i) {
        showSeason(i, state.seasons[static_cast<std::size_t>(i)]);
    }
    showTips(state);
}

int SeasonIndicator::shownSeason(int position) const {
    for (int s = 0; s < kSeasons; ++s) {
        if (screen_->visible(screen_->find(positions_[static_cast<std::size_t>(position)], kSeasonButtons + static_cast<std::uint32_t>(s)))) {
            return s;
        }
    }
    return kNoSeason;
}

// Shows only the season's button at a position, highlighted when it is the current quadrant's.
void SeasonIndicator::showSeason(int position, int season) {
    if (season < 0 || season >= kSeasons) {
        return;
    }
    const int place = positions_[static_cast<std::size_t>(position)];
    for (int s = 0; s < kSeasons; ++s) {
        const int button = screen_->find(place, kSeasonButtons + static_cast<std::uint32_t>(s));
        screen_->setVisible(button, s == season);
        screen_->setChecked(button, s == season && position == highlighted_);
    }
}

void SeasonIndicator::highlight(int quadrant) {
    if (!validQuadrant(quadrant)) {
        return;
    }
    highlighted_ = quadrant;
    for (int i = 0; i < kSeasons; ++i) {
        const int shown = shownSeason(i);
        for (int s = 0; s < kSeasons; ++s) {
            screen_->setChecked(screen_->find(positions_[static_cast<std::size_t>(i)], kSeasonButtons + static_cast<std::uint32_t>(s)),
                                s == shown && i == quadrant);
        }
    }
}

// The current quadrant's progress picture shows the quarter of the season gone by. A season that
// never ends shows the first. Days that don't add up leave the pictures as they were.
void SeasonIndicator::showProgress(const State& state) {
    if (!validQuadrant(state.quadrant) || state.daysLeft < 0 || state.daysAdded < -1) {
        return;
    }
    int percent = 0;
    if (state.daysAdded != -1) {
        const std::int64_t gone = std::int64_t{state.seasonLength} - state.daysLeft;
        const std::int64_t total = std::int64_t{state.seasonLength} + state.daysAdded;
        if (gone < 0 || total < 1 || gone > total) {
            return;
        }
        percent = static_cast<int>(static_cast<double>(gone) / total * 100.0);
    }
    for (int i = 0; i < kSeasons; ++i) {
        const int picture = states_[static_cast<std::size_t>(i)];
        screen_->setVisible(picture, i == state.quadrant);
        if (i != state.quadrant || picture < 0) {
            continue;
        }
        const int frame = std::clamp(percent / 25 + 1, 1, kProgressFrames) - 1;
        const int w = screen_->width(picture), h = screen_->height(picture);
        screen_->setImagePart(picture, {w * frame, 0, w * (frame + 1), h});
    }
}

// Only the current quadrant's tooltip button is shown, its tip the season's days left.
void SeasonIndicator::showTips(const State& state) {
    if (!validQuadrant(state.quadrant) || state.daysLeft < 0 || state.daysAdded < -1) {
        return;
    }
    for (int i = 0; i < kSeasons; ++i) {
        const int tip = tips_[static_cast<std::size_t>(i)];
        if (i != state.quadrant) {
            screen_->setVisible(tip, false);
            continue;
        }
        const int season = shownSeason(i);
        std::string text;
        if (season != kNoSeason) {
            const auto s = static_cast<std::size_t>(season);
            const std::int64_t left = std::int64_t{state.daysLeft} + state.daysAdded;
            auto line = [&](std::uint32_t n) { return screen_->data().text(kUiText, kSeasonText << 16 | n); };
            if (state.daysAdded == -1) {
                text = line(kNeverEnds[s]);
            } else if (left <= 1) {
                text = line(kLastDay[s]);
            } else {
                text = ts2::content::formatted(line(kDaysLeft[s]), {std::to_string(left)});
            }
        }
        screen_->setVisible(tip, true);
        screen_->setTip(tip, text);
    }
}

} // namespace app
