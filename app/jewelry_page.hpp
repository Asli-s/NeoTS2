#pragma once

#include "formats/scenegraph.hpp"
#include "overlay_rows.hpp"
#include "scene/jewelry.hpp"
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

// The jewelry page of the mirror's Change Appearance dialog and of Create a Sim: jewelry that fits the
// Sim, by place on the body, for all outfits together or for each outfit by itself.
class JewelryPage {
public:
    static constexpr std::size_t kOutfitCount = 7, kPlaceCount = 5;
    // The outfit buttons' categories, top to bottom: everyday, formal, undies, sleep, swim, gym and
    // outerwear.
    static constexpr std::array<std::uint32_t, kOutfitCount> kOutfits = {0x1, 0x20, 0x40, 0x10, 0x8, 0x200, 0x1000};

    // The page's window. Create a Sim's has a row for the left and one for the right of earrings,
    // bracelets and rings.
    struct Layout {
        std::uint32_t page;
        bool paired;
        OverlayRowsBar bar;
    };
    static constexpr Layout kMirror{0x2CEDF329, false, {}};
    static constexpr Layout kCreateSim{0x6C6E1006, true, OverlayRows::kCreateSimBar};

    struct Piece {
        OverlayRows::Choice choice;
        ts2::scenegraph::Link key;
    };
    struct Source {
        // The pieces of any of `bins` offered for an outfit category, one a family.
        std::function<std::vector<Piece>(const std::vector<std::uint32_t>& bins, std::uint32_t category)> piecesOf;
        std::function<std::optional<ts2::tga::Pixels>(const OverlayRows::Choice& choice, const std::string& hairTone)> pictureOf;
        std::function<std::string(const ts2::scenegraph::Link&)> familyOf;  // empty when the catalog lacks the piece
        std::function<void(ts2::scene::JewelryLists& lists, std::uint32_t outfits, std::uint32_t bin,
                           const std::optional<ts2::scenegraph::Link>& piece)>
            wear;
        // Whether the catalog has clothes for the Sim in each of kOutfits. The buttons of the others
        // stay greyed.
        std::array<bool, kOutfitCount> hasOutfit{};
        // Whether there is any for the Sim, by place.
        std::array<bool, kPlaceCount> hasPlace{true, true, true, true, true};
    };

    void attach(ts2::ui::Screen& screen, int root, const Layout& layout = kMirror);
    void clear();
    void setSource(Source source, ts2::scene::JewelryLists worn);
    void setWorn(ts2::scene::JewelryLists worn);
    void show(ts2::ui::Screen& screen);
    // Earrings, necklaces, bracelets, rings and the rest, from 0.
    void openPlace(ts2::ui::Screen& screen, std::size_t place);
    std::size_t place() const { return area_; }
    // Back to everyday, as when the page is left.
    void openEveryday();
    static const std::vector<std::uint32_t>& binsOf(std::size_t place);
    // A released button. Nullopt when it isn't the page's, else whether the Sim view must be drawn anew.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // True when a page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) { return rows_.mouseEvent(screen, e, x, y); }
    void tick(ts2::ui::Screen& screen) { rows_.tick(screen); }

    const ts2::scene::JewelryLists& worn() const { return worn_; }
    bool changed() const { return changed_; }
    // The category whose jewelry the page shows, and which the Sim view wears.
    std::uint32_t outfit() const { return outfit_; }

private:
    void listPieces();
    bool pairShown() const;
    void showButtons(ts2::ui::Screen& screen);
    bool pick(ts2::ui::Screen& screen, int window, bool& took);

    int page_ = -1;
    bool paired_ = false;
    Source source_;
    ts2::scene::JewelryLists worn_;
    bool changed_ = false;
    bool allOutfits_ = true;
    std::uint32_t outfit_ = 1;
    std::size_t area_ = 0;
    OverlayRows rows_;
    std::map<std::string, Piece> listed_;  // by family
};

} // namespace app
