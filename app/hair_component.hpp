#pragma once

#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "jewelry_page.hpp"
#include "scene/outfit_hair.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The hair component (window 0x2CED6A8D) of Create a Sim's face and hair page and the mirror's
// Change Appearance dialog. A hair is picked for every outfit that has one, or for one outfit alone.
class HairComponent {
public:
    using PictureOf = std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)>;
    // The hairs of a colour made for an outfit category. With `onlyTone`, hairs of no colour of their
    // own are left out, and with no tone too all but the grey ones are meant.
    using HairsOf = std::function<std::vector<ts2::scenegraph::Link>(const std::string& tone, bool onlyTone, std::uint32_t category)>;
    struct Source {
        HairsOf hairsOf;
        PictureOf pictureOf;
        std::function<std::string(const ts2::scenegraph::Link&)> toneOf;
        std::function<std::optional<ts2::scenegraph::Link>(const ts2::scenegraph::Link& hair, std::uint32_t category,
                                                           const std::string& tone, bool customTones)>
            outfitHair;
        std::function<bool(const ts2::scenegraph::Link&)> deletable;
        std::function<std::uint32_t(const ts2::scenegraph::Link&)> product;
        bool elder = false;
        // Whether the catalog has clothes for the Sim in each of JewelryPage::kOutfits. Without it every
        // hair goes to all outfits.
        std::optional<std::array<bool, JewelryPage::kOutfitCount>> hasOutfit;
    };

    // `bar` names the page bar's track and thumb pictures. Without them the bar stays hidden.
    void attach(ts2::ui::Screen& screen, int root, std::optional<std::array<std::uint32_t, 2>> bar = std::nullopt);
    // True when the page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);
    void clear();
    void setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, Source source);
    // Nullopt when the button isn't the component's, else whether the hair colour, the hairs or the
    // outfit shown changed.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);

    // The open outfit's hair, when `window` is the delete button.
    std::optional<ts2::scenegraph::Link> toDelete(const ts2::ui::Screen& screen, int window) const;

    void openEveryday(ts2::ui::Screen& screen);
    std::uint32_t outfit() const { return outfit_; }

    const std::string& hairTone() const { return workingTone_; }
    const ts2::scene::HairSlots& hairSlots() const { return slots_; }
    const std::vector<ts2::scenegraph::Link>& hairs() const { return hairs_; }
    std::size_t firstHair() const { return first_; }

private:
    void showPage(ts2::ui::Screen& screen);
    void pickColour(ts2::ui::Screen& screen, const std::string& tone);
    void pickCustom(ts2::ui::Screen& screen);
    std::uint32_t swatchOf(const ts2::ui::Screen& screen, const std::string& tone) const;
    void showSwatches(ts2::ui::Screen& screen);
    void checkSwatch(ts2::ui::Screen& screen, std::uint32_t swatch);
    void markChosen(ts2::ui::Screen& screen);
    void setWorkingTone(const std::string& tone);
    void pickHair(ts2::ui::Screen& screen, const ts2::scenegraph::Link& hair);
    void showOutfits(ts2::ui::Screen& screen);
    void openOutfit(ts2::ui::Screen& screen, std::uint32_t category);
    void listHairs();
    std::vector<ts2::scenegraph::Link> customHairs() const;
    std::optional<ts2::scenegraph::Link>& openSlot();
    const std::optional<ts2::scenegraph::Link>& openSlot() const;

    int component_ = -1;
    Source source_;
    std::vector<ts2::scenegraph::Link> hairs_;
    std::string tone_;
    std::vector<ts2::scenegraph::Link> customHairs_;
    std::size_t first_ = 0;
    std::size_t columns_ = 2, perPage_ = 8;
    GameScrollBar bar_;
    std::uint32_t itemScript_ = 0;
    std::vector<int> items_;
    std::string workingTone_;  // the Sim's hair colour as picked
    ts2::scene::HairSlots slots_;
    bool allOutfits_ = true;
    std::uint32_t outfit_ = JewelryPage::kOutfits[0];
    bool customShown_ = false;
    bool greyShown_ = false;
    std::map<std::array<std::uint32_t, 4>, std::optional<ts2::tga::Pixels>> pictures_;
};

} // namespace app
