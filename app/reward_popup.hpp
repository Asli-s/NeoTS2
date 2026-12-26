#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "popup_layout.hpp"
#include "ui/screen.hpp"

#include <optional>
#include <string>

namespace app {

class RewardPopup {
public:
    struct Item {
        std::string name, text, ratings;
        std::string price;
        bool canHave = true;
        std::optional<ts2::tga::Pixels> picture;
    };

    void show(ts2::ui::Screen& screen, const Item& item, int left, int bottom, int width);
    void hide() { fade_.show(false); }
    void close() {
        fade_.show(false);
        fade_.jump();
    }
    bool shown() const { return fade_.shown(); }
    void tick() { fade_.tick(); }

private:
    bool load();
    void showPrice(const std::string& price);

    ts2::ui::Screen* screen_ = nullptr;
    int popup_ = -1;
    PopupMeasures measures_;
    int leastHeight_ = 0;
    int iconLeft_ = 0, priceLeft_ = 0, priceRight_ = 0;
    PopupFade fade_;
};

} // namespace app
