#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// A page of collections, of the icons to give one, or of a collection's goods: rows of cells with the
// page buttons at the sides and a scroll bar under them. Buy mode's panel has one (window 0xE00), and
// so have the windows that make, organize and choose collections. An icon's tip is its collection's
// name. Its frame tells the collections for homes, for community lots and for both apart.
class CollectionPage {
public:
    // The cells a page always keeps room for, from the script's kCollapsed constants, and what is in them.
    struct Look {
        int columns = 3, rows = 2;
        bool goods = false;                    // the catalog's cells in place of icons
        std::uint32_t barTrack = 0xE9261550;   // the scroll bar's picture
    };
    struct Entry {
        std::uint64_t id = 0;    // tells it from the others
        std::uint32_t kind = 0;  // see ts2::scene::kHomeCollection
        std::string name;
        std::optional<ts2::tga::Pixels> icon;
        bool enabled = true;     // whether it can be chosen
    };

    void attach(ts2::ui::Screen& screen, int window, const Look& look);
    // What is shown, in order. One chosen before stays chosen if it is still there.
    void setEntries(std::vector<Entry> entries);
    const std::vector<Entry>& entries() const { return entries_; }
    // The place of the entry chosen, if any.
    std::optional<std::size_t> chosen() const;
    // Chooses an entry and turns to its page, or lets go of the one chosen.
    void choose(std::optional<std::size_t> place);
    // Handles a click on one of the page's windows. Returns whether an entry was clicked.
    bool clicked(int window);
    void mouseAt(int x, int y);
    void mouseButton(int x, int y, bool down);
    void tick();
    // Gives the cells of goods shown the pictures that are ready. `picture` is asked by place and
    // answers null for one that isn't.
    void showPictures(const std::function<const ts2::tga::Pixels*(std::size_t place)>& picture);

private:
    void layCells();
    void showPage();
    void showCell(std::size_t cell, std::size_t place);
    void followBar();
    int pages() const;

    ts2::ui::Screen* screen_ = nullptr;
    int window_ = -1;
    Look look_;
    std::vector<int> cells_;
    std::vector<bool> pictured_;  // the cells that have their goods' picture
    GameScrollBar bar_;
    std::vector<Entry> entries_;
    std::optional<std::uint64_t> chosen_;
    int page_ = 0;
};

} // namespace app
