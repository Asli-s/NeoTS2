#pragma once

#include "content/price_levels.hpp"
#include "description_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>

namespace app {

// "Set Price" and "Set Wage" (UI script 0xABBA3900), a business's windows for a thing it sells, its
// ticket machine and an employee's pay. A fan of seven buttons sets the level, with a face and a name
// for it. A thing's price can also be typed, on a second page its button turns to and back from.
class PriceDialog {
public:
    enum class Kind { Price, Markup, Wage };  // Markup sets a level only and shows no price
    struct Inputs {
        Kind kind = Kind::Price;
        std::int32_t price = 0, base = 0;
        ts2::content::PriceFactors factors{};
        int level = 0;  // 1 to 7, or kCustomPrice
        const ts2::tga::Pixels* picture = nullptr;  // the thing or the employee
    };
    struct Answer {
        int level = 0;
        std::int32_t price = 0;
    };
    // Shows the window in the middle of a `width` x `height` screen. False when its script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const Inputs& inputs);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when it answers: then `answer` is empty for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer);
    // The keyboard, and the mouse at (x, y) in UI pixels for the price box. True when it took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);
    // The picture once it is ready.
    void setPicture(ts2::ui::Screen& screen, const ts2::tga::Pixels* picture);

private:
    void showLevel(ts2::ui::Screen& screen);
    void step(ts2::ui::Screen& screen, std::int32_t by);
    void takeTyped(ts2::ui::Screen& screen);

    int root_ = -1, panel_ = -1, modalBefore_ = -1;
    Kind kind_ = Kind::Price;
    std::int32_t price_ = 0, base_ = 0;
    ts2::content::PriceFactors factors_{};
    int level_ = 0, lastLevel_ = 0;
    bool pictured_ = false;
    DescriptionBox text_;
};

} // namespace app
