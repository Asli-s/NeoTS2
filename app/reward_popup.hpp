#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "popup_layout.hpp"
#include "swatch_strip.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

class RewardPopup {
public:
    struct Item {
        std::string name, text, ratings;
        std::string price;
        bool canHave = true;
        std::optional<ts2::tga::Pixels> picture;
        std::vector<SwatchStrip::Choices> strips;  // the colour choices, of which at most two show
    };

    void show(ts2::ui::Screen& screen, const Item& item, int left, int bottom, int width);
    void hide() { fade_.show(false); }
    void close() {
        fade_.show(false);
        fade_.jump();
    }
    bool shown() const { return fade_.shown(); }
    void tick() { fade_.tick(); }
    bool clicked(int window);
    bool takeColourPicked() { return std::exchange(colourPicked_, false); }
    std::vector<std::size_t> chosenColours() const;
    void showStripPictures(const std::vector<SwatchStrip::Choices>& strips);
    bool staysOpenAt(int list, int x, int y) const;

private:
    bool load();
    void showPrice(const std::string& price);
    int placeStrips(int above);
    void showPickedPicture();

    ts2::ui::Screen* screen_ = nullptr;
    int popup_ = -1;
    PopupMeasures measures_;
    int leastHeight_ = 0;
    int iconLeft_ = 0, priceLeft_ = 0, priceRight_ = 0;
    PopupFade fade_;
    SwatchStrip strips_[2];
    std::size_t stripCount_ = 0;
    std::optional<std::size_t> pickedStrip_;
    bool colourPicked_ = false;
};

} // namespace app
