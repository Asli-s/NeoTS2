#include "reward_popup.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kPopup = 0x49064815;
constexpr std::uint32_t kName = 0x3000, kText = 0x4000, kRatings = 0x5000, kFrame = 0x8000, kPicture = 0x8001;
constexpr std::uint32_t kIcon = 0xB000, kPrice = 0xC000;
constexpr std::uint32_t kHidden[] = {0x6000, 0x9000, 0xA000};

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
    for (const std::uint32_t id : kHidden) {
        s.setVisible(s.find(popup_, id), false);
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

} // namespace app
