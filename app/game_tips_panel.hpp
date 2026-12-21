#pragma once

#include "content/game_tips.hpp"
#include "options_menu.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace app {

// The options menu's Game Tip Encyclopedia (script 0x49060F06), in a lot's menu, the neighborhood's
// and Create a Sim's. A tab for each installed pack lists its Game Tips by id, and picking one shows
// its picture, title and text.
class GameTipsPanel {
public:
    GameTipsPanel(ts2::ui::Screen& screen, OptionsMenu& menu) : screen_(screen), menu_(menu) {}

    void readTips(const std::filesystem::path& install);
    void takeTips(const GameTipsPanel& other) {
        tips_ = other.tips_;
        installed_ = other.installed_;
    }
    void load();
    void remove();
    void show(bool show);
    bool shown() const { return menu_.isOpen(panel_); }
    // True when the click was on the Game Tip Encyclopedia button or the panel.
    bool clicked(int window);

private:
    void pickTab(std::uint16_t product);
    void pickTip(std::size_t row);
    void showTip();

    ts2::ui::Screen& screen_;
    OptionsMenu& menu_;
    int panel_ = -1;
    std::shared_ptr<const std::vector<ts2::content::GameTip>> tips_;
    std::uint32_t installed_ = 0;  // a bit for each installed pack
    std::uint16_t tab_ = 0;
    std::vector<const ts2::content::GameTip*> shownTips_;
    std::vector<int> rows_;                                 // each row's button
    std::uint32_t picked_ = 0;                              // the picked tip's id, 0 for none
};

} // namespace app
