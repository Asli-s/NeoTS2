#pragma once

#include "shop_dialog.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// The game's Buy Collar window (Dialog type 0x36, UI script 0xFEEDA009), opened at a rack of pet
// collars (see ShopDialog). Three buttons pick large dogs, small dogs or cats, and a big picture shows
// the collar marked in the open list in place of a figure.
class BuyCollarDialog : public ShopDialog {
public:
    struct Collar {
        Piece piece;
        std::uint32_t species = 0;  // flags of the pets it fits: 2 large dogs, 4 small dogs, 8 cats
    };
    struct Source {
        Goods goods;
        std::vector<Collar> collars;  // all the rack sells, in its order
        // A collar's picture at the big picture's size.
        std::function<std::optional<ts2::tga::Pixels>(const Piece&, unsigned side)> bigPicture;
    };

    // Shows the window over everything, in the middle of a `width` x `height` screen. False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source);

private:
    void fillRack();

    const Controls& controls() const override;
    const std::vector<Piece>& offered() const override { return offered_; }
    Layout rackLayout() const override;
    Layout cartLayout() const override { return rackLayout(); }
    std::uint32_t rackList() const override { return 0x100000A3; }
    bool sells(std::uint32_t) override { return true; }
    void pickStart() override {}
    void picked() override {}
    void shopFor(ts2::ui::Screen&, std::uint32_t, std::uint32_t) override {}
    void showRackButtons(ts2::ui::Screen& screen) override;
    bool rackButton(ts2::ui::Screen& screen, std::uint32_t id) override;
    std::optional<ts2::tga::Pixels> figure(unsigned, unsigned, float) override { return std::nullopt; }
    void forget() override { *this = {}; }

    Source source_;
    std::uint32_t species_ = 0;  // the species' button
    std::vector<Piece> offered_;
    std::optional<Piece> pictured_;  // the collar the big picture shows
};

} // namespace app
