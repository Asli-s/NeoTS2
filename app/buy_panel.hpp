#pragma once

#include "catalog_grid.hpp"
#include "collection_page.hpp"
#include "sim/buy_sorts.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace app {

// The Buy mode panel (UI script 0x49060004). Its strip starts with the sort buttons, then the
// chosen sort's buttons, then the catalog of the items they pick. Function sort lists the nine
// categories (Comfort, Surfaces and so on). A category opens its subcategories and the catalog
// of all its items, and a subcategory narrows the catalog to its own. The room sort lists the rooms,
// and a room opens the nine categories of its items. Community lots and hotels have a sort by
// community use in its place, which works the same way. Buttons with nothing in them are greyed.
// The collections come after the sorts: a page of icons, and the catalog of the one chosen, which can
// hold floors and wall coverings too.
// The strip's middle stretches to the chosen buttons and the catalog follows them.
class BuyPanel {
public:
    // A catalog item, the object data that sorts it and its price (OBJD 0x12).
    struct Entry {
        std::uint32_t guid = 0;
        ts2::sim::BuySorts sorts;
        int price = 0;
    };

    // `root` is the loaded panel script's root window.
    void attach(ts2::ui::Screen& screen, int root);
    // The items the catalog can list, in the order it lists them, on a lot that sorts by community
    // use or by room. A lot of the first kind starts with the function sort.
    void setCatalog(std::vector<Entry> entries, bool byCommunity);
    bool hasCatalog() const { return !entries_.empty(); }
    void removeItems(const std::set<std::uint32_t>& guids);
    // A collection and the GUIDs of what it lists, in order. A floor or wall covering among them is
    // told by its GUID, which no object has.
    struct Collection {
        CollectionPage::Entry shown;
        std::vector<std::uint32_t> items;
    };
    // The collections for the lot, in order. The one open stays open unless another is asked for by its id.
    void setCollections(std::vector<Collection> collections, std::optional<std::uint64_t> open = std::nullopt);
    bool collectionsOpen() const { return sort_ == Sort::Collections; }
    std::optional<std::uint64_t> openCollection() const;
    enum class PageButton { New, Delete, Organize, Modify };
    std::optional<PageButton> takePageButton() { return std::exchange(pageButton_, std::nullopt); }
    CollectionPage& collectionPage() { return collectionPage_; }
    // Whether the catalog was laid out for other buttons or another collection, once.
    bool takeRelisted() { return std::exchange(relisted_, false); }
    // Shows the panel as Buy mode opens, with the sort and the buttons chosen last.
    void open();
    // Handles a click on one of the panel's own windows. Returns whether it was one.
    bool clicked(int window);
    bool takeListOpened() { return std::exchange(listOpened_, false); }
    // True once after a category's first subcategory opens, for the game's tip on paintings.
    bool takeFirstSubsortOpened() { return std::exchange(firstSubsortOpened_, false); }
    // Opens the category and subcategory listing item `guid` (its first function bit and subsort
    // bit), on the page it is on with its cell pressed, as the eyedropper's pick does. A lot that
    // sorts by community use opens the item's use instead, unless it buys at wholesale. False for
    // an item the panel doesn't list.
    bool showItem(std::uint32_t guid);
    CatalogGrid& grid() { return grid_; }
    // Whether the strip has the look of buying at wholesale.
    void setWholesale(bool wholesale);

private:
    enum class Sort { Function, Room, Community, Collections };

    bool clickedOwn(int window);
    void layout();
    // The windows of the sort shown: the buttons to choose from first, then those inside a choice.
    int showFunctionSort();
    int showGroupSort();
    bool clickedGroupSort(std::uint32_t id);
    void chooseSort(Sort sort, bool back);
    bool listed(const Entry& entry) const;
    bool anyInFunction(int function, int subsort) const;
    bool anyInGroup(int group, int function) const;
    bool categoryChosen() const;

    ts2::ui::Screen* screen_ = nullptr;
    int root_ = -1;
    int sorts_ = -1, categories_ = -1;  // the function sort's container and its category buttons
    std::vector<int> subPanels_;        // a category's subcategory buttons, in the function bits' order
    bool wholesale_ = false, byCommunity_ = false;
    Sort sort_ = Sort::Function;
    int function_ = -1;                 // the chosen category's function bit, -1 for none
    // The room and the community use chosen, and the function chosen in each. -1 for none.
    struct Group {
        int chosen = -1, function = -1;
    };
    Group room_, community_;
    // The subcategory chosen in each category (0: all), kept while Buy mode is left.
    std::vector<int> subsorts_;
    std::vector<Entry> entries_;
    std::vector<Collection> collections_;
    CollectionPage collectionPage_;
    void noteFirstSubsort();
    bool relisted_ = false, listOpened_ = false, firstSubsortOpened_ = false;
    std::optional<PageButton> pageButton_;
    CatalogGrid grid_;
};

} // namespace app
