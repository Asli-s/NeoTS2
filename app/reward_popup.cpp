#include "reward_popup.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kPopup = 0x49064815;
constexpr std::uint32_t kName = 0x3000, kText = 0x4000, kRatings = 0x5000, kFrame = 0x8000, kPicture = 0x8001;
constexpr std::uint32_t kIcon = 0xB000, kPrice = 0xC000;
constexpr std::uint32_t kDebug = 0x6000, kStrips[] = {0x9000, 0xA000};
constexpr int kSwatchesShown = 6, kStripGap = 5;

constexpr std::array<float, 4> colour(int red, int green, int blue) {
    return {static_cast<float>(red) / 255, static_cast<float>(green) / 255, static_cast<float>(blue) / 255, 1};
}
constexpr auto kCanHave = colour(5, 6, 113), kCannotHave = colour(255, 0, 0);

} // namespace

bool RewardPopup::load() {
    auto& s = *screen_;
    popup_ = s.load(kScripts, kPopup, 0, 0);
    if (popup_ < 0) {
        return false;
    }
    fade_.attach(s, popup_);
    s.setPassive(popup_);
    leastHeight_ = s.height(popup_);
    measures_ = measurePopup(s, popup_, kName);
    s.setVisible(s.find(popup_, kDebug), false);
    for (std::size_t k = 0; k < std::size(kStrips); ++k) {
        if (const int strip = s.find(popup_, kStrips[k]); strip >= 0) {
            strips_[k].attach(s, strip, kSwatchesShown);
            s.setVisible(strip, false);
        }
    }
    s.setWrapped(s.find(popup_, kText), true);
    s.setWrapped(s.find(popup_, kRatings), true);
    const int price = s.find(popup_, kPrice);
    iconLeft_ = s.x(s.find(popup_, kIcon));
    priceLeft_ = s.x(price);
    priceRight_ = priceLeft_ + s.width(price);
    return true;
}

void RewardPopup::showPrice(const std::string& price) {
    auto& s = *screen_;
    const int name = s.find(popup_, kName), icon = s.find(popup_, kIcon), text = s.find(popup_, kPrice);
    s.setVisible(icon, !price.empty());
    s.setVisible(text, !price.empty());
    int end = priceRight_;
    if (!price.empty()) {
        s.setText(text, price);
        const int width = s.textWidth(text);
        s.resize(text, width, s.height(text));
        s.move(text, priceRight_ - width, s.y(text));
        end = iconLeft_ + priceRight_ - width - priceLeft_;
        s.move(icon, end, s.y(icon));
    }
    s.resize(name, std::max(1, end - s.x(name)), s.height(name));
}

void RewardPopup::show(ts2::ui::Screen& screen, const Item& item, int left, int bottom, int width) {
    screen_ = &screen;
    if (popup_ < 0 && !load()) {
        return;
    }
    auto& s = *screen_;
    const auto bottomOf = [&](int w) { return s.y(w) + s.height(w); };
    const int name = s.find(popup_, kName), text = s.find(popup_, kText), ratings = s.find(popup_, kRatings);
    showPrice(item.price);
    s.setText(name, item.name);
    s.setTextColor(name, item.canHave ? kCanHave : kCannotHave);
    s.fitHeightToText(name);
    s.move(text, s.x(text), bottomOf(name));
    s.setText(text, item.text);
    s.fitHeightToText(text);
    int last = text;
    s.setVisible(ratings, !item.ratings.empty());
    if (!item.ratings.empty()) {
        s.move(ratings, s.x(ratings), bottomOf(text));
        s.setText(ratings, item.ratings);
        s.fitHeightToText(ratings);
        last = ratings;
    }
    stripCount_ = std::min(item.strips.size(), std::size(strips_));
    pickedStrip_.reset();
    colourPicked_ = false;
    for (std::size_t k = 0; k < std::size(strips_); ++k) {
        strips_[k].set(k < stripCount_ ? &item.strips[k] : nullptr);
    }
    last = placeStrips(last);
    const int height = std::max(bottomOf(last) + s.y(name) + measures_.pointerHeight - measures_.overlap, leastHeight_);
    const int picture = s.find(popup_, kPicture), frame = s.find(popup_, kFrame);
    s.setVisible(picture, item.picture.has_value());
    if (item.picture) {
        s.setImage(picture, *item.picture);
    }
    s.move(frame, s.x(frame), (height - measures_.pointerHeight - s.height(frame)) / 2 + 2);
    placePopup(s, popup_, measures_, height, measures_.pointerHeight, left, bottom, width);
    fade_.show(true);
    s.raise(popup_);
}

int RewardPopup::placeStrips(int above) {
    auto& s = *screen_;
    for (std::size_t k = 0; k < std::size(strips_); ++k) {
        const int strip = strips_[k].window();
        if (strip < 0) {
            continue;
        }
        s.setVisible(strip, k < stripCount_);
        if (k < stripCount_) {
            s.move(strip, s.x(strip), s.y(above) + s.height(above) + kStripGap);
            above = strip;
        }
    }
    return above;
}

bool RewardPopup::clicked(int window) {
    if (screen_ == nullptr || popup_ < 0 || !shown() || window < 0) {
        return false;
    }
    int root = window;
    while (root >= 0 && root != popup_) {
        root = screen_->parent(root);
    }
    if (root < 0) {
        return false;
    }
    for (std::size_t k = 0; k < stripCount_; ++k) {
        bool handled = false;
        if (strips_[k].clicked(window, handled)) {
            colourPicked_ = true;
            pickedStrip_ = k;
            showPickedPicture();
        }
        if (handled) {
            break;
        }
    }
    return true;
}

void RewardPopup::showPickedPicture() {
    const auto* choices = pickedStrip_ ? strips_[*pickedStrip_].choices() : nullptr;
    if (choices == nullptr || choices->chosen >= choices->large.size() || choices->large[choices->chosen] == nullptr) {
        return;
    }
    const int picture = screen_->find(popup_, kPicture);
    screen_->setImage(picture, *choices->large[choices->chosen]);
    screen_->setVisible(picture, true);
}

std::vector<std::size_t> RewardPopup::chosenColours() const {
    std::vector<std::size_t> chosen;
    for (std::size_t k = 0; k < stripCount_; ++k) {
        const auto* choices = strips_[k].choices();
        chosen.push_back(choices != nullptr ? choices->chosen : 0);
    }
    return chosen;
}

void RewardPopup::showStripPictures(const std::vector<SwatchStrip::Choices>& strips) {
    for (std::size_t k = 0; k < stripCount_ && k < strips.size(); ++k) {
        strips_[k].setPictures(strips[k]);
    }
    showPickedPicture();
}

bool RewardPopup::staysOpenAt(int list, int x, int y) const {
    if (screen_ == nullptr || list < 0) {
        return false;
    }
    const auto& s = *screen_;
    auto [left, top] = s.position(list);
    int right = left + s.width(list), bottom = top + s.height(list);
    for (std::size_t k = 0; k < stripCount_; ++k) {
        const int strip = strips_[k].window();
        if (strip < 0) {
            continue;
        }
        const auto [stripLeft, stripTop] = s.position(strip);
        left = std::min(left, stripLeft);
        top = std::min(top, stripTop);
        right = std::max(right, stripLeft + s.width(strip));
        bottom = std::max(bottom, stripTop + s.height(strip));
    }
    return x >= left && x < right && y >= top && y < bottom;
}

} // namespace app
