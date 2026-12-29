#include "swatch_strip.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kArea = 0x1006;
constexpr std::uint32_t kSwatch = 0x3C605F86, kSwatchButton = 0x0001, kSwatchPicture = 0x0002, kSwatchIcon = 0x0003;
constexpr int kSwatchStep = 50;
constexpr std::uint32_t kClickSound = 0xFF33902E;
constexpr std::uint32_t kImages = 0x499DB772, kEditArt = 0x000B0250;
constexpr int kEditWidth = 21, kEditHeight = 15, kEditX = 30, kEditY = 1;

int addEdit(ts2::ui::Screen& screen, int cell) {
    const ts2::ui::Window made{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", kEditWidth, kEditHeight)}, {"showcaption", "no"},
                                {"tips", "yes"}, {"tiptext", "Edit This Recolor"}, {"btnclicksnd", std::format("{{00000000,{:08x}}}", kClickSound)}},
                               {}};
    const int button = screen.addWindows({made}, kEditX, kEditY, cell);
    if (const auto art = screen.data().image(kImages, kEditArt)) {
        auto small = ts2::content::scaled(*art, kEditWidth * 4, kEditHeight);
        // Some UI mods have see-through icons, which don't show on a picture.
        for (std::size_t i = 3; i < small.rgba.size(); i += 4) {
            small.rgba[i] = static_cast<std::uint8_t>(std::min(small.rgba[i] * 2, 255));
        }
        screen.setImage(button, std::move(small));
    }
    return button;
}

} // namespace

void SwatchStrip::attach(ts2::ui::Screen& screen, int strip, int perPage, int columns, int rowStep) {
    screen_ = &screen;
    strip_ = strip;
    cells_.clear();
    edits_.clear();
    edit_ = false;
    const int area = screen.find(strip, kArea);
    const int across = columns > 0 ? columns : std::max(perPage, 1);
    for (int i = 0; i < perPage; ++i) {
        const int cell = screen.load(kScripts, kSwatch, screen.x(area) + i % across * kSwatchStep, screen.y(area) + i / across * rowStep, strip);
        screen.setVisible(screen.find(cell, kSwatchIcon), false);
        screen.setVisible(cell, false);
        cells_.push_back(cell);
    }
}

void SwatchStrip::set(const Choices* choices) {
    if (choices != nullptr) {
        choices_ = *choices;
    } else {
        choices_.reset();
    }
    page_ = choices_ && !cells_.empty() ? static_cast<int>((choices_->chosen < count() ? choices_->chosen : 0) / cells_.size()) : 0;
    show();
}

void SwatchStrip::mark(std::size_t chosen) {
    if (choices_ && choices_->chosen != chosen) {
        choices_->chosen = chosen;
        show();
    }
}

void SwatchStrip::markEdited(std::size_t choice) {
    edited_ = choice;
    show();
}

void SwatchStrip::setPictures(const Choices& pictures) {
    if (!choices_ || pictures.pictures.size() != choices_->pictures.size() || pictures.large.size() != choices_->large.size()) {
        return;
    }
    choices_->pictures = pictures.pictures;
    choices_->large = pictures.large;
    choices_->editable = pictures.editable;
    show();
}

void SwatchStrip::show() {
    if (screen_ == nullptr || strip_ < 0) {
        return;
    }
    auto& s = *screen_;
    const std::size_t total = count(), size = cells_.size();
    const std::size_t first = static_cast<std::size_t>(page_) * size;
    for (std::size_t i = 0; i < size; ++i) {
        const int cell = cells_[i];
        const std::size_t at = first + i;
        s.setVisible(cell, at < total);
        if (at >= total) {
            continue;
        }
        const int picture = s.find(cell, kSwatchPicture);
        s.setVisible(picture, choices_->pictures[at] != nullptr);
        if (choices_->pictures[at] != nullptr) {
            s.setImage(picture, *choices_->pictures[at]);
        }
        s.setChecked(s.find(cell, kSwatchButton), at == choices_->chosen);
        const bool editable = at < choices_->editable.size() && choices_->editable[at];
        edits_.resize(size, -1);
        if (editable && edits_[i] < 0) {
            edits_[i] = addEdit(s, cell);
        }
        if (edits_[i] >= 0) {
            s.setVisible(edits_[i], editable);
            s.setChecked(edits_[i], at == edited_);
        }
    }
    s.setVisible(s.find(strip_, kPrevious), first != 0);
    s.setVisible(s.find(strip_, kNext), first + size < total);
}

std::optional<std::size_t> SwatchStrip::clicked(int window, bool& handled) {
    handled = false;
    if (screen_ == nullptr || strip_ < 0 || !choices_) {
        return std::nullopt;
    }
    auto& s = *screen_;
    if (window == s.find(strip_, kPrevious) || window == s.find(strip_, kNext)) {
        page_ = std::max(0, page_ + (s.id(window) == kNext ? 1 : -1));
        show();
        handled = true;
        return std::nullopt;
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const std::size_t at = static_cast<std::size_t>(page_) * cells_.size() + i;
        const bool edit = i < edits_.size() && edits_[i] >= 0 && window == edits_[i];
        if ((edit || (s.id(window) == kSwatchButton && s.parent(window) == cells_[i])) && at < count()) {
            edit_ = edit;
            choices_->chosen = at;
            show();
            handled = true;
            return at;
        }
    }
    return std::nullopt;
}

} // namespace app
