#include "game_tips_panel.hpp"

#include "content/install.hpp"
#include "diag/log.hpp"
#include "formats/str.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kGameTips = 0x49060F06;
constexpr std::uint32_t kMenuButton = 0x0000A247;
// A pack's tab is button 0xE000 + its bit in the installed packs' mask. There is no base game tab.
constexpr std::uint32_t kTabBase = 0xE000;
constexpr std::uint16_t kLastProductBit = 17;
constexpr std::uint32_t kPicture = 0xA9000003, kTitle = 0xA900000B, kText = 0xA9000004;
constexpr std::uint32_t kPictureGroup = 0x499DB772;
// The list on the left: one column of 18 rows, each made from row script 0xFEEDCAD5, whose button 3 is
// the row's toggle.
constexpr std::uint32_t kGrid = 0x0000D001, kGridArea = 0x00001006, kRowScript = 0xFEEDCAD5, kRowButton = 3;
constexpr std::size_t kRows = 18;
constexpr int kRowHeight = 20;
// Reset Game Tips, which turns every pack's tips back on.
constexpr std::uint32_t kReset = 0xAABBCCDD;

const std::string kNotWorking = "Not working in NeoTS2 yet.";

} // namespace

void GameTipsPanel::readTips(const std::filesystem::path& install) {
    const auto products = ts2::content::findProducts(install);
    installed_ = 0;
    for (const auto& product : products) {
        const int number = ts2::content::gameNumber(product);
        if (number > 0 && number <= kLastProductBit) {
            installed_ |= 1u << number;
        }
    }
    tips_ = std::make_shared<const std::vector<ts2::content::GameTip>>(ts2::content::readGameTips(products, ts2::str::textLanguage()));
}

void GameTipsPanel::load() {
    remove();
    panel_ = screen_.load(kScripts, kGameTips, 0, 0, menu_.menu());
    if (panel_ < 0) {
        ts2::diag::warnOnce("game tips: the panel's script is missing, so the Game Tip Encyclopedia opens nothing");
        return;
    }
    screen_.setVisible(panel_, false);
    menu_.place(panel_);
    screen_.setTip(screen_.find(panel_, kReset), kNotWorking);
    // The game draws the tabs over the page frame below them, so the frame's top edge is hidden under
    // each tab and the picked tab opens into the page. The script lists the frame after the tabs.
    if (const int firstTab = screen_.find(panel_, kTabBase + 1); firstTab >= 0) {
        const int frameTop = screen_.y(firstTab) + screen_.height(firstTab) - 1;
        const std::vector<int> parts = screen_.children(panel_);
        for (const int part : parts) {
            if (screen_.y(part) == frameTop && screen_.id(part) == 0) {
                screen_.placeUnder(part, firstTab);
            }
        }
    }
    const int area = screen_.find(screen_.find(panel_, kGrid), kGridArea);
    const int top = area >= 0 ? (screen_.height(area) - static_cast<int>(kRows) * kRowHeight) / 2 : 0;
    for (std::size_t i = 0; area >= 0 && i < kRows; ++i) {
        const int row = screen_.load(kScripts, kRowScript, 0, top + static_cast<int>(i) * kRowHeight, area);
        if (row >= 0) {
            screen_.move(row, (screen_.width(area) - screen_.width(row)) / 2, top + static_cast<int>(i) * kRowHeight);
        }
        rows_.push_back(row >= 0 ? screen_.find(row, kRowButton) : -1);
    }
}

void GameTipsPanel::remove() {
    if (panel_ >= 0) {
        if (shown()) {
            menu_.close();
        }
        screen_.remove(panel_);
    }
    panel_ = -1;
    rows_.clear();
    shownTips_.clear();
}

void GameTipsPanel::show(bool show) {
    if (panel_ < 0 || show == shown()) {
        return;
    }
    if (show && menu_.isOutdated(panel_)) {
        menu_.close();
        load();
    }
    if (show) {
        if (tab_ == 0) {
            for (std::uint16_t bit = 0; bit <= kLastProductBit && tab_ == 0; ++bit) {
                if ((installed_ >> bit & 1u) != 0 && screen_.find(panel_, kTabBase + bit) >= 0) {
                    tab_ = bit;
                }
            }
        }
        pickTab(tab_);
        menu_.open(panel_, kMenuButton);
    } else {
        menu_.close();
    }
}

void GameTipsPanel::pickTab(std::uint16_t product) {
    tab_ = product;
    for (std::uint16_t bit = 0; bit <= kLastProductBit; ++bit) {
        screen_.setChecked(screen_.find(panel_, kTabBase + bit), bit == product);
    }
    shownTips_.clear();
    if (tips_) {
        for (const auto& tip : *tips_) {
            if (tip.product == product) {
                shownTips_.push_back(&tip);
            }
        }
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const bool used = i < shownTips_.size();
        screen_.setVisible(screen_.parent(rows_[i]), used);
        screen_.setText(rows_[i], used ? shownTips_[i]->name : std::string{});
    }
    pickTip(0);
}

void GameTipsPanel::pickTip(std::size_t row) {
    picked_ = row < shownTips_.size() ? shownTips_[row]->id : 0;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen_.setChecked(rows_[i], i < shownTips_.size() && shownTips_[i]->id == picked_);
    }
    showTip();
}

void GameTipsPanel::showTip() {
    const auto tip = std::find_if(shownTips_.begin(), shownTips_.end(), [&](const auto* t) { return t->id == picked_; });
    const int picture = screen_.find(panel_, kPicture);
    if (tip == shownTips_.end()) {
        screen_.setVisible(picture, false);
        screen_.setText(screen_.find(panel_, kTitle), {});
        screen_.setText(screen_.find(panel_, kText), {});
        return;
    }
    screen_.setVisible(picture, screen_.setImage(picture, kPictureGroup, (*tip)->image));
    screen_.setText(screen_.find(panel_, kTitle), (*tip)->title);
    screen_.setText(screen_.find(panel_, kText), (*tip)->body);
}

bool GameTipsPanel::clicked(int window) {
    if (panel_ < 0 || window < 0) {
        return false;
    }
    if (window == menu_.button(kMenuButton)) {
        show(!shown());
        return true;
    }
    bool inPanel = false;
    for (int w = window; w >= 0 && !inPanel; w = screen_.parent(w)) {
        inPanel = w == panel_;
    }
    if (!inPanel) {
        return false;
    }
    if (const auto row = std::find(rows_.begin(), rows_.end(), window); row != rows_.end()) {
        pickTip(static_cast<std::size_t>(row - rows_.begin()));
        return true;
    }
    const std::uint32_t id = screen_.id(window);
    if (id >= kTabBase && id <= kTabBase + kLastProductBit && (installed_ >> (id - kTabBase) & 1u) != 0) {
        pickTab(static_cast<std::uint16_t>(id - kTabBase));
    } else if (id >= kTabBase && id <= kTabBase + kLastProductBit) {
        pickTab(tab_);
    }
    return true;
}

} // namespace app
