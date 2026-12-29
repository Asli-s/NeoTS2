#include "design_dialog.hpp"

#include "content/downloads.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <cstdint>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x3C605F85;
// The backgrounds for two strips and for one, the name, the strips, and the panel at the bottom with
// the cost line and the buttons.
constexpr std::uint32_t kTwoRows = 0xA1000, kOneRow = 0xA2000, kName = 0xA3000, kStrips[] = {0xA4000, 0xA5000};
constexpr std::uint32_t kPanel = 0xA6000, kCost = 0xA6001, kAccept = 0xA6002, kCancel = 0xA6003, kMoveBar = 0xA7000;
// Each strip's button that deletes a custom colour, hidden for the game's own.
constexpr std::uint32_t kDeleteCustom = 0x000A;
constexpr int kSwatchesShown = 5;
constexpr std::uint32_t kImages = 0x499DB772, kBrushArt = 0xBC800280, kClickSound = 0xFF33902E;
constexpr int kBrushRight = 342, kBrushMiddle = 55;

} // namespace

bool DesignDialog::open(ts2::ui::Screen& screen, int mouseX, int mouseY, const std::string& name, const std::string& cost,
                        const std::vector<SwatchStrip::Choices>& strips) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.setText(screen.find(root_, kName), name);
    screen.setText(screen.find(root_, kCost), cost);
    if (brushShown_ && ts2::content::customContentAllowed()) {
        addBrush(screen);
    }
    stripCount_ = std::min<std::size_t>(strips.size(), 2);
    for (std::size_t k = 0; k < 2; ++k) {
        const int strip = screen.find(root_, kStrips[k]);
        screen.setVisible(screen.find(strip, kDeleteCustom), false);
        strips_[k].attach(screen, strip, kSwatchesShown);
        strips_[k].set(k < stripCount_ ? &strips[k] : nullptr);
    }
    // With two strips the taller background shows. With one the second strip hides and the panel
    // moves up to the bottom of the shorter one. The dialog takes its background's size.
    const bool two = stripCount_ > 1;
    const int background = screen.find(root_, two ? kTwoRows : kOneRow);
    screen.setVisible(screen.find(root_, kTwoRows), two);
    screen.setVisible(screen.find(root_, kOneRow), !two);
    screen.setVisible(screen.find(root_, kStrips[1]), two);
    const int panel = screen.find(root_, kPanel);
    screen.move(panel, screen.x(panel), screen.height(background) - screen.height(panel));
    const int w = screen.width(background), h = screen.height(background);
    screen.resize(root_, w, h);
    screen.move(root_, mouseX > w ? mouseX - w : mouseX, mouseY > h ? mouseY - h : mouseY);
    screen.raise(root_);
    screen.setModal(root_);
    heldAt_.reset();
    return true;
}

DesignDialog::Hold DesignDialog::drag(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const int bar = screen.find(root_, kMoveBar);
    const bool left = e.button == ts2::platform::MouseButton::Left, over = bar >= 0 && screen.buttonAt(x, y) == bar;
    if (e.type == Type::MouseUp && left) {
        heldAt_.reset();
    } else if (e.type == Type::MouseDown && left && over) {
        const auto at = place(screen);
        heldAt_ = {x - at[0], y - at[1]};
        screen.hideTip();
    }
    if (heldAt_) {
        moveTo(screen, x - (*heldAt_)[0], y - (*heldAt_)[1]);
        return Hold::Held;
    }
    return over ? Hold::Over : Hold::None;
}

void DesignDialog::moveTo(ts2::ui::Screen& screen, int x, int y) {
    const auto [width, height] = screen.size();
    screen.move(root_, std::clamp(x, 0, std::max(0, width - screen.width(root_))), std::clamp(y, 0, std::max(0, height - screen.height(root_))));
}

void DesignDialog::addBrush(ts2::ui::Screen& screen) {
    const auto art = screen.data().image(kImages, kBrushArt);
    if (!art || art->width < 4) {
        return;
    }
    const int width = static_cast<int>(art->width / 4), height = static_cast<int>(art->height);
    ts2::ui::Window made;
    made.attributes = {{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", width, height)}, {"image", std::format("{{{:08x},{:08x}}}", kImages, kBrushArt)}, {"showcaption", "no"}, {"tips", "yes"},
                       {"tiptext", "Create a Recolor"}, {"btnclicksnd", std::format("{{00000000,{:08x}}}", kClickSound)}};
    brushButton_ = screen.addWindows({made}, kBrushRight - width, kBrushMiddle - height / 2, root_);
    const int name = screen.find(root_, kName);
    screen.resize(name, kBrushRight - width - screen.x(name), screen.height(name));
}

void DesignDialog::refuseBrush(ts2::ui::Screen& screen, const std::string& reason) {
    if (brushButton_ >= 0) {
        screen.setEnabled(brushButton_, false);
        screen.setTip(brushButton_, reason);
    }
}

void DesignDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    brushButton_ = -1;
    brush_ = false;
    edit_.reset();
    stripCount_ = 0;
}

bool DesignDialog::clicked(ts2::ui::Screen& screen, int window, bool& accepted) {
    if (root_ < 0) {
        return false;
    }
    if (window == screen.find(root_, kAccept) || window == screen.find(root_, kCancel)) {
        accepted = window == screen.find(root_, kAccept);
        return true;
    }
    if (window >= 0 && window == brushButton_) {
        brush_ = true;
        return false;
    }
    for (std::size_t k = 0; k < stripCount_; ++k) {
        if (window == screen.find(screen.find(root_, kStrips[k]), kDeleteCustom)) {
            delete_ = k;
            break;
        }
        bool handled = false;
        if (strips_[k].clicked(window, handled)) {
            picked_ = true;
            if (strips_[k].takeEdit()) {
                edit_ = k;
            }
        }
        if (handled) {
            break;
        }
    }
    return false;
}

void DesignDialog::showDelete(ts2::ui::Screen& screen, std::size_t strip, bool show) {
    if (root_ >= 0 && strip < stripCount_) {
        screen.setVisible(screen.find(screen.find(root_, kStrips[strip]), kDeleteCustom), show);
    }
}

void DesignDialog::showChoices(std::vector<SwatchStrip::Choices> strips, const std::vector<std::size_t>& chosen) {
    for (std::size_t k = 0; k < stripCount_ && k < strips.size() && k < chosen.size(); ++k) {
        strips[k].chosen = chosen[k];
        strips_[k].set(&strips[k]);
    }
}

std::vector<std::size_t> DesignDialog::chosen() const {
    std::vector<std::size_t> out;
    for (std::size_t k = 0; k < stripCount_; ++k) {
        out.push_back(strips_[k].choices()->chosen);
    }
    return out;
}

void DesignDialog::showPictures(const std::vector<SwatchStrip::Choices>& strips) {
    for (std::size_t k = 0; k < stripCount_ && k < strips.size(); ++k) {
        strips_[k].setPictures(strips[k]);
    }
}

} // namespace app
