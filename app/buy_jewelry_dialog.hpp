#pragma once

#include "shop_dialog.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The game's Buy Jewelry window (Dialog types 0x0C and 0x2C, UI script 0xACDC3000), opened at a shop's
// jewelry counter (see ShopDialog). Five buttons pick where the jewelry is worn, and seven the outfit
// the figure wears with it.
class BuyJewelryDialog : public ShopDialog {
public:
    struct Jewelry {
        Piece piece;
        std::uint32_t age = 0, gender = 0;  // flags of those it is for
        std::uint32_t bin = 0;              // where it is worn
        std::string family;
    };
    struct Source {
        Goods goods;
        std::vector<Jewelry> jewelry;  // all the counter sells, in its order
        // `families` is the jewelry the figure wears and `category` its outfit, as a flag.
        std::function<std::optional<ts2::tga::Pixels>(std::uint32_t age, std::uint32_t gender, const std::vector<std::string>& families,
                                                      std::uint32_t category, unsigned width, unsigned height, float turn)>
            simView;
    };

    // Shows the window over everything, in the middle of a `width` x `height` screen. False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source);

private:
    void fillRack();

    const std::vector<Piece>& offered() const override { return offered_; }
    Layout rackLayout() const override;
    Layout cartLayout() const override;
    std::uint32_t rackList() const override;
    bool sells(std::uint32_t age) override;
    void pickStart() override {}
    void picked() override;
    void added() override { rackPick_.reset(); }
    void shopFor(ts2::ui::Screen& screen, std::uint32_t age, std::uint32_t gender) override;
    void showRackButtons(ts2::ui::Screen& screen) override;
    bool rackButton(ts2::ui::Screen& screen, std::uint32_t id) override;
    std::optional<ts2::tga::Pixels> figure(unsigned width, unsigned height, float turn) override;
    void forget() override { *this = {}; }

    Source source_;
    std::uint32_t area_ = 0;    // the place's button
    std::uint32_t outfit_ = 0;  // the outfit's button
    std::vector<Piece> offered_;
    std::map<std::uint32_t, std::string> worn_;  // the figure's jewelry families by bin
};

} // namespace app
