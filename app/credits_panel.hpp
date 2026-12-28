#pragma once

#include "game_scroll_bar.hpp"
#include "options_menu.hpp"
#include "platform/platform.hpp"
#include "ui/fonts.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::audio {
class System;
}

namespace app {

struct CreditsLine {
    std::string text;
    ts2::ui::FontStyle style;
    std::array<float, 4> color{0, 0, 0, 1};
    int top = 0, height = 0;
};

// The credits as the game builds its page: an HTML table, a section for each installed pack from the
// newest down and the base game's last. A section's template is a string table whose $n markers take
// string n + 1 of its own table (Credits.package for the base game, EPText.package for a pack).
std::string creditsPage(ts2::content::UiData& data, const std::filesystem::path& install);

// The page's lines laid out `width` pixels wide. Each table row is a centered paragraph, broken at
// <br> and at the width.
std::vector<CreditsLine> layOutCredits(std::string_view html, ts2::ui::Fonts& fonts, int width);

// The options menu's Credits panel (script 0x49060F08), in a lot's menu, the neighborhood's and
// Create a Sim's. The page scrolls up by itself 3 seconds after it opens, 40 pixels a second, and
// stops at its end.
class CreditsPanel {
public:
    CreditsPanel(ts2::ui::Screen& screen, OptionsMenu& menu) : screen_(screen), menu_(menu) {}

    void setMusic(ts2::audio::System* music) { music_ = music; }
    void readCredits(const std::filesystem::path& install);
    void takeCredits(const CreditsPanel& other) { page_ = other.page_; }
    void load();
    void remove();
    void show(bool show);
    bool shown() const { return menu_.isOpen(panel_); }
    // True when the click was on the Credits button or the panel.
    bool clicked(int window);
    void tick(std::uint64_t ms);
    // True when the panel took the event.
    bool mouseEvent(const ts2::platform::Event& e, int x, int y, std::uint64_t ms);

private:
    void layOut();
    void showFrom(int top);
    void followMusic();
    int lastTop() const;

    ts2::ui::Screen& screen_;
    OptionsMenu& menu_;
    ts2::audio::System* music_ = nullptr;
    bool playing_ = false;
    int panel_ = -1, view_ = -1;
    GameScrollBar scroll_;
    std::shared_ptr<const std::string> page_;
    std::vector<CreditsLine> lines_;
    int pageHeight_ = 0;
    std::vector<int> pool_;          // the windows lines are drawn in
    std::vector<std::size_t> drawn_;  // the line each pool window shows
    // Each pool window's picture: its width and height, and how far below the line's top it starts.
    std::vector<std::array<int, 3>> sizes_;
    bool opening_ = false, manual_ = false, scrolling_ = false;
    // When the wait began, and when the page would have left its top at the speed it scrolls.
    std::uint64_t waitFrom_ = 0, scrollFrom_ = 0;
    int top_ = -1;
};

} // namespace app
