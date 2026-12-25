#pragma once

#include "content/purchase_amount.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace app {

// The window that asks how much to buy: "Buy Food" for groceries by phone or computer (UI script
// 0x2CB242F8) and in a shop (0xABBA9000), which also shows the stock left, the Grim Reaper's "How
// much would you like to pay?" (0x2CB242F9) and the Gypsy Matchmaker's window (0xCAFE0060). A meter holds the amount, moved by its arrows or a drag.
class PurchaseDialog {
public:
    enum class Kind { Groceries, ShopFood, Resurrection, Matchmaking };
    struct Inputs {
        Kind kind = Kind::Groceries;
        ts2::content::PurchaseAmount amount;
        std::int32_t stockMost = 0;
        std::int64_t funds = 0;
        std::string name;                           // the Sim to resurrect, or the matchmaker
        const ts2::tga::Pixels* portrait = nullptr;
    };
    // Shows the window in the middle of a `width` x `height` screen. False when its script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const Inputs& inputs);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // The mouse at (x, y) in UI pixels, for a drag of the meter. True when it took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    // A released button. True when it answers: then `answer` is the amount, empty for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::int32_t>& answer);

private:
    struct Meter {
        int fill = -1;
        ts2::tga::Pixels picture, gradient;
    };
    Meter meter(ts2::ui::Screen& screen, std::uint32_t control) const;
    void paint(ts2::ui::Screen& screen, const Meter& meter, std::int32_t value, std::int32_t most) const;
    // Takes a value of the meter, the amount there already and the one bought together.
    void take(ts2::ui::Screen& screen, std::int32_t value);
    void dragTo(ts2::ui::Screen& screen, int x, int y);

    int root_ = -1, modalBefore_ = -1;
    bool flat_ = false;  // the meter fills from the left, not from the bottom
    bool held_ = false;
    ts2::content::PurchaseAmount amount_;
    std::int32_t stockMost_ = 0, bought_ = 0;
    std::int64_t funds_ = 0;
    Meter bar_, stock_;
};

} // namespace app
