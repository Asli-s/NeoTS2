#pragma once

#include "dialog_box.hpp"
#include "scene/age_data.hpp"
#include "shop_dialog.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace app {

// The game's Buy Clothing window (Dialog types 0x10 and 0x2E, UI script 0x8C159251), opened at a shop's
// clothing rack for one outfit category (see ShopDialog). The sewing machine's "Sew Clothing" (type 0x4D,
// script 0x0BB40009) is the same window without a cart: it offers whole outfits, and OK takes the one
// the figure has on. "Try On" (type 0x14, script 0x8C159255) has the rack alone, and OK takes what is
// picked for the Sim to put on.
class BuyClothesDialog : public ShopDialog {
public:
    struct Rack {
        ts2::scene::OutfitRack clothes;
        std::vector<Piece> starting;  // what the figure has on at first
    };
    struct Source {
        Goods goods;
        bool everyday = true;  // opens on tops, the other categories on whole outfits
        bool college = false;   // young adults are shopped for too
        bool sewing = false;
        bool tryOn = false;
        std::function<Rack(std::uint32_t age, std::uint32_t gender)> rack;
        // Whether every top and bottom of a cart has something to go with. Not asked when empty.
        std::function<bool(const std::vector<Piece>&)> makesOutfits;
        std::function<std::optional<ts2::tga::Pixels>(std::uint32_t age, std::uint32_t gender, const std::vector<Piece>& worn, unsigned width,
                                                      unsigned height, float turn)>
            simView;
    };

    // Shows the window over everything, in the middle of a `width` x `height` screen. False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source);

private:
    enum class Part : std::uint32_t { Top = 0x04, Body = 0x08, Bottom = 0x10 };
    const std::vector<Piece>& offered(Part part) const;
    void fillRack();
    void tryOn(Part part);

    const std::vector<Piece>& offered() const override { return offered(part_); }
    Layout rackLayout() const override;
    Layout cartLayout() const override;
    bool sells(std::uint32_t age) override;
    void pickStart() override;
    void picked() override;
    void shopFor(ts2::ui::Screen& screen, std::uint32_t age, std::uint32_t gender) override;
    void showRackButtons(ts2::ui::Screen& screen) override;
    bool rackButton(ts2::ui::Screen& screen, std::uint32_t id) override;
    std::optional<ts2::tga::Pixels> figure(unsigned width, unsigned height, float turn) override;
    bool canAccept() const override;
    bool accept(ts2::ui::Screen& screen) override;
    bool asking() const override { return ask_.isOpen(); }
    std::optional<bool> questionClicked(ts2::ui::Screen& screen, int window) override;
    void closeQuestion(ts2::ui::Screen& screen) override { ask_.close(screen); }
    void forget() override { *this = {}; }

    Source source_;
    Part part_ = Part::Top;
    Rack rack_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> hasClothes_;  // by age and gender
    std::map<Part, Piece> picks_;                                         // the last one picked of each part
    std::map<Part, Piece> worn_;
    DialogBox ask_;
};

} // namespace app
