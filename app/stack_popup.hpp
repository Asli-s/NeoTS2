#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "popup_layout.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

class StackPopup {
public:
    struct Item {
        std::string name, text;
        std::optional<ts2::tga::Pixels> picture;
    };
    struct Anchor {
        int left = 0, bottom = 0, width = 0;
    };

    void show(ts2::ui::Screen& screen, const Item& item, std::size_t count, std::size_t place, const Anchor& anchor);
    void showItem(const Item& item, std::size_t place);
    void hide() { fade_.show(false); }
    void close() {
        fade_.show(false);
        fade_.jump();
    }
    bool shown() const { return fade_.shown(); }
    int window() const { return popup_; }
    void tick() { fade_.tick(); }

    bool clicked(int window);
    std::optional<std::size_t> takePicked() { return std::exchange(picked_, std::nullopt); }

private:
    bool load();
    void fill(const Item& item);
    void showPage();

    ts2::ui::Screen* screen_ = nullptr;
    int popup_ = -1;
    PopupMeasures measures_;
    int leastHeight_ = 0;
    PopupFade fade_;
    Anchor anchor_;
    std::vector<int> cells_;
    std::size_t rows_ = 1, columns_ = 1;
    std::size_t count_ = 0, place_ = 0, page_ = 0;
    std::optional<ts2::tga::Pixels> picture_;
    std::optional<std::size_t> picked_;
};

} // namespace app
