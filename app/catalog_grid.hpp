#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "popup_fade.hpp"
#include "swatch_strip.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The catalog of the Buy and Build panels: a paged grid of item cells in a collapsed and an
// expanded half, widened to the screen's right edge, and the description popup a clicked cell
// opens. The panels pick the items and lay the catalog beside their buttons.
class CatalogGrid {
public:
    // An item's picture, null while there is none or it isn't read yet.
    using Picture = std::function<const ts2::tga::Pixels*(std::uint32_t guid)>;
    // A strip of colour choices in the description popup. Its large pictures are at the popup
    // picture's size.
    using Strip = SwatchStrip::Choices;
    // What the description popup shows of the chosen item.
    struct Description {
        std::string name, price, text, ratings;
        const ts2::tga::Pixels* picture = nullptr;
        std::vector<Strip> strips;  // at most two
        // Only objects, floors and walls show the folder button and the bar beside it. The wall tool's
        // entries, fences, fireplaces, staircases and platforms show neither.
        bool folderButton = false;
    };

    // `catalog` is the catalog's window in the panel's script.
    void attach(ts2::ui::Screen& screen, int catalog);
    int window() const { return catalog_; }
    // The items listed, in order. A new list starts on its first page. `list` names the category
    // they come from: each category opens collapsed until it is expanded, and then opens expanded
    // until it is collapsed again.
    void setItems(std::vector<std::uint32_t> items, std::uint64_t list);
    const std::vector<std::uint32_t>& items() const { return items_; }
    // Handles a click on the catalog's windows (cells, page and expand buttons). Returns whether it was one.
    bool clicked(int window);
    // `way` is 1 for the next page, -1 for the previous one.
    void pageKey(int way);
    // Sizes the catalog's half to as many columns as its items need over its rows, at least three when
    // collapsed and at most as many as fit before the screen's right edge. Called after setItems.
    void fit();
    // Joins the collapsed catalog to the art left of it: a plain strip takes the place of its
    // rounded left end, as for a Build mode category with no buttons of its own.
    void setJoined(bool joined);
    // Whether the catalog has the look of buying at wholesale. The next setItems and fit show it.
    void setWholesale(bool wholesale) { wholesale_ = wholesale; }
    // Puts the pictures on the cells shown that don't have theirs yet.
    void showPictures(const Picture& picture);
    struct CellLook {
        bool affordable = true;
        bool wholesale = false;
        bool resellable = true;
        bool fitsLot = true;
        std::string tip;
        bool operator==(const CellLook&) const = default;
    };
    // Call it before showPictures, which draws the grey pictures.
    void showLooks(const std::function<CellLook(std::uint32_t guid)>& look);
    // The item whose cell was just clicked, once, for its description popup.
    std::optional<std::uint32_t> takeChosen() { return std::exchange(chosenNow_, std::nullopt); }
    // Shows item `guid`'s cell pressed, as if it had been clicked, without its description popup.
    void choose(std::uint32_t guid);
    // Turns to the page item `guid` is on and shows its cell pressed, as choose does.
    void showItem(std::uint32_t guid);
    // Picks the first item after the first `skipped`, without its description popup. The pick is taken once.
    void pickFirst(std::size_t skipped = 0);
    std::optional<std::uint32_t> takeFirstPicked() { return std::exchange(firstPicked_, std::nullopt); }
    // The item takeChosen or takeFirstPicked would give, left there.
    std::optional<std::uint32_t> picked() const { return chosenNow_ ? chosenNow_ : firstPicked_; }
    void showDescription(const Description& description);
    // The picture of item `guid` changed: its cell takes the new one from the next showPictures.
    void pictureChanged(std::uint32_t guid);
    void showDescriptionPicture(const ts2::tga::Pixels* picture);
    // The item whose cell `window` is or holds, if any.
    std::optional<std::uint32_t> itemAt(int window) const;
    // New pictures for the colour strips of the description shown, its colours chosen kept.
    void showStripPictures(const std::vector<Strip>& strips);
    void closeDescription();
    // Whether the items are a collection's. Its catalog has buttons to put them in order and to take
    // one out, and tells how to fill it while it is empty.
    void setCollectionShown(bool shown);
    // Tells whether item `guid` can be deleted for good. The strip's Delete Custom Content button shows
    // while such an item is chosen, outside a collection.
    void setDeletable(std::function<bool(std::uint32_t guid)> deletable) { deletable_ = std::move(deletable); }
    // The item whose delete button was just clicked, once.
    std::optional<std::uint32_t> takeDelete() { return std::exchange(deleteClick_, std::nullopt); }
    // Item `guid`'s place in the list, and the page shown.
    std::size_t placeOf(std::uint32_t guid) const;
    int page() const { return page_; }
    // Picks the item now at `place`, or the last one, as pickFirst does, on `page` or the last page there is.
    void showPlace(std::size_t place, int page);
    // A button of the open collection, or of a description to add its item to one, with that item.
    enum class CollectionButton { Organize, Remove, Add };
    struct CollectionClick {
        CollectionButton button;
        std::uint32_t guid = 0;  // 0 for Organize
    };
    std::optional<CollectionClick> takeCollectionClick() { return std::exchange(collectionClick_, std::nullopt); }
    // Removes the description popup, a window of its own, and lets go of the catalog's windows.
    void remove();
    // The mouse is at screen (x, y): the description popup hides once the mouse is over neither it
    // nor the catalog. The chosen item stays chosen.
    void mouseAt(int x, int y);
    // The left button went down (or up) at screen (x, y), for the scroll bar under the pages.
    void mouseButton(int x, int y, bool down);
    // Called each frame: a press held on the scroll bar's track keeps paging, and the description
    // popup's fade moves on.
    void tick();
    // The colour chosen in each strip of the description shown.
    std::vector<std::size_t> chosenColours() const;
    // Whether a colour was just picked, once.
    bool takeColourPicked() { return std::exchange(colourPicked_, false); }
    // The same for the description picture, which shows every strip's colour.
    bool takePreviewPicked() { return std::exchange(previewPicked_, false); }

private:
    void showCollectionButtons();
    void showPage();
    void turnPage(int way);
    bool mouseOver(int window) const;
    // Turns to the page the scroll bar shows.
    void followBar();
    void placeDescription();
    void showStrips();
    bool clickedPopup(int window);

    // The half shown: 0 collapsed and 1 expanded, 2 and 3 the same at wholesale.
    static constexpr int kHalfCount = 4;
    int shownHalf() const { return (expanded_ ? 1 : 0) + (wholesale_ ? 2 : 0); }

    ts2::ui::Screen* screen_ = nullptr;
    int catalog_ = -1;
    int halves_[kHalfCount] = {-1, -1, -1, -1};
    std::vector<int> slots_[kHalfCount];  // the cells made in each half's area
    // Each half's size as its script gives it, and the windows that move or stretch as it widens.
    struct Part {
        int window = -1, x = 0, width = 0;
        bool stretches = false;
    };
    struct Half {
        int area = -1, width = 0, areaWidth = 0;
        std::vector<Part> parts;
    };
    Half geometry_[kHalfCount];
    // What each cell of the half shown shows: the item and whether its picture is on it.
    struct Shown {
        std::uint32_t guid = 0;
        bool picture = false, grey = false;
        std::optional<CellLook> look;
        std::optional<std::pair<std::uint32_t, int>> background;
    };
    std::vector<Shown> shown_;
    int mouseX_ = -1, mouseY_ = -1;
    bool expanded_ = false, wholesale_ = false;
    std::uint64_t list_ = 0;
    std::set<std::uint64_t> expandedLists_;
    int page_ = 0;
    // Each half's scroll bar, whose value is the page shown.
    GameScrollBar bars_[kHalfCount];
    std::vector<std::uint32_t> items_;
    int popup_ = -1;  // the description popup (UI script 0x49063003)
    PopupFade popupFade_;
    SwatchStrip strips_[2];
    std::size_t stripCount_ = 0;  // the strips the description shown has
    bool folderButton_ = false;   // see Description::folderButton
    // The popup's height in its script, the least it is shown at, and the space under the folder
    // button when no strips are shown, both read as the popup loads.
    int popupLeastHeight_ = 0, buttonMargin_ = 0;
    // The bottom strip's margin from the popup's right end and how far it reaches past the catalog
    // on each side, read from the popup's script.
    int bottomMargin_ = 0, bottomOverhang_ = 0;
    bool colourPicked_ = false;
    bool collectionShown_ = false;  // see setCollectionShown
    std::optional<CollectionClick> collectionClick_;
    std::function<bool(std::uint32_t)> deletable_;
    std::optional<std::uint32_t> deleteClick_;
    // The item the delete button was last set for, and whether it shows.
    std::optional<std::uint32_t> deleteChecked_;
    bool deleteShown_ = false;
    void showDeleteButton();
    bool previewPicked_ = false;
    std::optional<std::uint32_t> chosen_, chosenNow_, firstPicked_;
};

} // namespace app
