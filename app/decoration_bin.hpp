#pragma once

#include "catalog_grid.hpp"
#include "content/ui_data.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The neighborhood's decorations bin (UI script 0x4D517180), which the puck's decorations button
// opens: the Hand Tool and Eyedropper, Undo and Redo, the five catalog sorts and the catalog strip
// of the sort chosen, with the description popup a clicked item opens.
class DecorationBin {
public:
    // A decoration the bin lists, with its picture.
    struct Item {
        std::uint32_t guid = 0;
        int sort = 0;  // 0 flora, 1 stone, 2 landmark, 3 effects, 4 misc
        std::string name, description, model;
        ts2::tga::Pixels picture;  // empty until it has one
        std::uint32_t pictureGroup = 0, pictureInstance = 0;  // the entry's own UI image, 0 for none
        bool asked = false;  // its picture was asked to be drawn
        std::filesystem::path custom;  // the Downloads package it came from, empty for the game's own
    };
    // The decorations of the install and Downloads in the catalog's order, with their pictures from
    // the thumbnail caches. Effects take no picture from the caches. Reading takes a while, so it is
    // read off the main thread.
    static std::vector<Item> read(const std::filesystem::path& user, const std::filesystem::path& install);

    // Loads the bin's script hidden and returns its window. `items` are what read gave. An Effects
    // item takes the UI image its catalog entry names.
    int load(ts2::ui::Screen& screen, ts2::content::UiData& data, std::vector<Item> items);
    void remove();
    int window() const { return root_; }
    // Closes the description popup of the decoration clicked, if it is open.
    void closeDescription() { grid_.closeDescription(); }
    // Shows or hides the bin. Showing it picks the Hand Tool, as the game does.
    void show(bool show);
    bool shown() const;
    // Handles a click on the bin's windows or its description popup. Returns whether it was one.
    bool clicked(int window);
    // What a click on the bin asked for: a tool, a tile's decoration to place, or a step back or
    // forward in the history of placing.
    struct Choice {
        enum class Kind { Hand, Eyedropper, Place, Undo, Redo };
        Kind kind = Kind::Hand;
        std::uint32_t guid = 0;  // Place: the decoration
    };
    // The last click's choice, once. Empty when none happened since the last call.
    std::optional<Choice> takeChoice() { return std::exchange(choice_, std::nullopt); }
    // The E (`eyedropper`) or H key: picks that tool as its button does, while the bin is shown.
    // Returns whether it did.
    bool toolKey(bool eyedropper);
    // The Downloads package of the custom decoration whose delete button was just clicked, once. Empty
    // for none.
    std::filesystem::path takeDelete();
    // Takes a deleted package's decorations out of the bin, and picks the one now in the deleted
    // one's place, to place it. With none left in the list it picks the Hand Tool.
    void removeCustom(const std::filesystem::path& package);
    // Decoration `guid`'s name as the bin shows it, empty for one it doesn't list.
    std::string name(std::uint32_t guid) const;
    // Enables the Undo and Redo buttons, each when there is a step to take.
    void setHistory(bool undo, bool redo);
    // A shown item with no picture, which the game draws from its model, once each: its guid and
    // model. Empty when none waits.
    std::optional<std::pair<std::uint32_t, std::string>> pictureToDraw();
    // The picture drawn for item `guid`, none when it couldn't be drawn.
    void setDrawnPicture(std::uint32_t guid, std::optional<ts2::tga::Pixels> picture);
    void relist();
    void mouseAt(int x, int y);
    void mouseButton(int x, int y, bool down);
    void tick();

private:
    // Picks a sort (-1 for none, which hides the catalog strip) and presses its button.
    void chooseSort(int sort);
    void indexItems();
    // Presses the button of the tool picked, the Hand Tool or the Eyedropper.
    void pickTool(std::uint32_t button);
    void showDescription(std::uint32_t guid);
    // Item `guid`'s picture, null when it has none. A missing one is asked to be drawn.
    const ts2::tga::Pixels* picture(std::uint32_t guid);

    ts2::ui::Screen* screen_ = nullptr;
    ts2::content::UiData* data_ = nullptr;
    int root_ = -1;
    CatalogGrid grid_;
    std::vector<Item> items_;
    std::map<std::uint32_t, std::size_t> byGuid_;
    int sort_ = -1;
    std::optional<Choice> choice_;
    std::vector<std::uint32_t> toDraw_;
    std::uint32_t deleting_ = 0;  // the decoration whose delete button was clicked
};

} // namespace app
