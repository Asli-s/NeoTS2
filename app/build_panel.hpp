#pragma once

#include "catalog_grid.hpp"
#include "description_box.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The Build mode panel (UI script 0x49060003). Its top level lists the build categories (walls,
// doors and windows, flooring and so on). A category opens its own buttons, with a back button to
// the top level, and the catalog of the button chosen. Object catalogs list the items whose build
// type (OBJD 0x45) and build subsort (OBJD 0x4A) have the button's bits. Wall and floor catalogs
// list the coverings of the button's subsort. Auto Roof and the roof angle show a panel of their own
// instead of a catalog. Dormers and the rest of terrain aren't listed yet.
class BuildPanel {
public:
    // The wall tool category's Walls & Rooms button, which picks the wall tool.
    static constexpr std::uint32_t kWallsAndRoomsButton = 0x0000B120;
    // A catalog item and the object data fields that sort it.
    struct Entry {
        std::uint32_t guid = 0;
        std::uint16_t types = 0, subsort = 0;
    };
    // A wall or floor covering and its subsort's name.
    struct CoveringEntry {
        std::uint32_t guid = 0;
        bool wall = false;
        std::string subsort;
    };
    // What the catalog shown lists. AutoRoof and RoofAngle show their panel and no catalog. For
    // Greenhouse see setGreenhouse, and for Pools setPools.
    enum class Listing { Objects, Walls, Floors, Tools, HalfWalls, Fences, Greenhouse, Pools, Platforms, Awnings, Roofs, RoofPatterns, AutoRoof, RoofAngle, Elevation, Water, GroundPaints };

    // `root` is the loaded panel script's root window.
    void attach(ts2::ui::Screen& screen, int root);
    // The items the catalogs can list, in the order they list them.
    void setCatalog(std::vector<Entry> entries);
    bool hasCatalog() const { return !entries_.empty(); }
    void removeItems(const std::set<std::uint32_t>& guids);
    // The wall and floor coverings the catalogs can list, in the order they list them.
    void setCoverings(std::vector<CoveringEntry> coverings);
    bool hasCoverings() const { return !coverings_.empty(); }
    // The wall tool's catalog entries, by the ids the grid shows them under (never 0).
    void setTools(std::vector<std::uint32_t> tools);
    bool hasTools() const { return !tools_.empty(); }
    // The half walls' GUIDs, in the order 1/2 Walls lists them.
    void setHalfWalls(std::vector<std::uint32_t> guids);
    // The fences' GUIDs, in the order Fences lists them.
    void setFences(std::vector<std::uint32_t> guids);
    // What the garden center's greenhouse button lists after its objects: the GUIDs of the greenhouse
    // walls, then the greenhouse roofs by their ids in setRoofs.
    void setGreenhouse(std::vector<std::uint32_t> items);
    // What Pools lists before its objects: the kinds of pool to dig, by their ids in setPlatforms.
    void setPools(std::vector<std::uint32_t> items);
    // Whether Miscellaneous shows Fences, which uses the wall tool.
    bool fencesOpen() const;
    // The fireplaces' mantle GUIDs, in the order Fireplaces lists them.
    void setFireplaces(std::vector<std::uint32_t> mantles);
    bool hasFireplaces() const { return !fireplaces_.empty(); }
    // The staircases' top step GUIDs, in the order the Stairs category's staircase list shows them.
    void setStaircases(std::vector<std::uint32_t> topSteps);
    // The platform tool's kinds, by the ids the grid shows them under (never 0), in the order
    // Foundations & Decks lists them.
    void setPlatforms(std::vector<std::uint32_t> platforms);
    // The Roof tool's kinds, in the same way.
    void setRoofs(std::vector<std::uint32_t> roofs, std::vector<std::uint32_t> dormers);
    // The roof patterns' GUIDs, in the order Roof Patterns lists them.
    void setRoofPatterns(std::vector<std::uint32_t> guids);
    // Whether Roof Patterns, Auto Roof or the roof angle slider was opened since the last call.
    bool takeRoofOptionOpened() { return std::exchange(roofOptionOpened_, false); }
    // The Auto Roof button clicked, once: a scene::AutoRoof number, 0 for Remove Roofs, and whether the
    // roofs there are to stay.
    struct AutoRoofPick {
        std::uint32_t kind = 0;
        bool keep = false;
    };
    std::optional<AutoRoofPick> takeAutoRoof() { return std::exchange(autoRoofPicked_, std::nullopt); }
    // Terrain's Flatten Lot button clicked, once. It closes the open catalog until a button is picked again.
    bool takeFlattenLot() { return std::exchange(flattenPicked_, false); }
    // The angle the slider shows, in degrees.
    int roofAngle() const { return kLeastRoofAngle + angleBar_.value(); }
    // The angle's text box while the angle shows, for the mouse and the keyboard. After each key or typed
    // text call angleTyped: only digits stay, and Enter moves the slider to the number, or to the
    // nearest angle there is.
    DescriptionBox* angleBox();
    void angleTyped(bool enter);
    // The mouse on the catalog and the slider, at screen (x, y).
    void mouseAt(int x, int y);
    void mouseButton(int x, int y, bool down);
    void tick();
    // The awning tool's kinds, in the same way.
    void setAwnings(std::vector<std::uint32_t> awnings);
    // The terrain tools Elevation lists, by the ids the grid shows them under (never 0), in order.
    void setElevation(std::vector<std::uint32_t> tools);
    // The water tool that Terrain's Water lists, in the same way.
    void setWater(std::vector<std::uint32_t> tools);
    // The terrain paints that Grass lists.
    void setGroundPaints(std::vector<std::uint32_t> paints);
    Listing listing() const { return listing_; }
    // Shows the panel as Build mode opens.
    void open();
    // Opens Flooring or Wall Coverings on the sub-category listing covering `guid`, its cell pressed,
    // as the eyedropper's pick of a floor tile or wall does.
    void showCovering(std::uint32_t guid, bool wall);
    // Opens the category and sub-category listing object `guid` (the first button whose build type
    // and subsort bits it has), on its page with its cell pressed. False for an item not listed.
    bool showItem(std::uint32_t guid);
    // Opens Miscellaneous on Fences with fence or arch `guid` pressed, or the greenhouse list for a
    // greenhouse wall, and picks the wall tool, as the eyedropper's pick of a fence does.
    void showFence(std::uint32_t guid);
    // Opens Miscellaneous on Awnings with item `id` of setAwnings pressed, in the same way.
    void showAwning(std::uint32_t id);
    // Handles a click on one of the panel's own windows. Returns whether it was one.
    bool clicked(int window);
    CatalogGrid& grid() { return grid_; }
    // Whether the strip has the look of buying at wholesale.
    void setWholesale(bool wholesale);
    // Greys the categories and buttons that can't be used on the lot's type: `dorm` for dorms and
    // hotels, `apartment` for an apartment and `building` for an apartment building.
    void setLimits(bool dorm, bool apartment, bool building);
    bool wallCategoryOpen() const { return category_ == kWallCategory; }
    bool gardenCategoryOpen() const { return category_ == kGardenCategory; }
    bool floorCategoryOpen() const { return category_ == kFloorCategory; }
    bool wallCoveringCategoryOpen() const { return category_ == kWallCoveringCategory; }
    bool staircaseListOpen() const;
    bool stairsCategoryOpen() const { return category_ == kStairsCategory; }
    bool takeRailingsPicked() { return std::exchange(railingsPicked_, false); }
    void setRailingTool(bool on);
    // Whether opening the wall tool's category, or clicking Walls & Rooms, 1/2 Walls or Fences, picked
    // the wall tool since the last call.
    bool takeWallPicked() { return std::exchange(wallPicked_, false); }
    // The terrain brush size a click on Terrain's small, medium or large button picked (0 to 2), once.
    std::optional<int> takeBrushSize() { return std::exchange(brushSizePicked_, std::nullopt); }
    // Shows brush size `size` pressed.
    void setBrushSize(int size);
    // Shows the button of the catalog shown (Walls & Rooms, 1/2 Walls or Fences) pressed while the wall
    // tool is in use.
    void setWallTool(bool on);

private:
    static constexpr int kWallCategory = 0;
    static constexpr int kFloorCategory = 3;
    static constexpr int kWallCoveringCategory = 4;
    static constexpr int kGardenCategory = 7;
    static constexpr int kMiscCategory = 9;
    static constexpr std::uint32_t kFireplacesButton = 0x0000BA30;
    static constexpr int kStairsCategory = 5;
    static constexpr int kTerrainCategory = 6;
    static constexpr std::uint32_t kStaircasesButton = 0x0000B640;
    static constexpr std::uint32_t kRailingsButton = 0x0000B620;  // a window id, leakcheck: ok

    static constexpr int kLeastRoofAngle = 15, kMostRoofAngle = 75;

    void layout();
    bool categoryAllowed(std::size_t category) const;
    bool buttonAllowed(std::uint32_t button) const;
    bool autoRoofClicked(int window);
    void pickOpening();
    void attachRoofAngle();
    void showRoofAngle();

    ts2::ui::Screen* screen_ = nullptr;
    int root_ = -1;
    int sorts_ = -1, categories_ = -1;
    std::vector<int> subPanels_;  // each category's buttons, in the category buttons' order
    bool wholesale_ = false;
    std::array<bool, 3> limits_{};  // see setLimits
    int category_ = -1;           // the category open, -1 for the top level
    // The catalog button chosen in each category (0: none), kept while Build mode is left.
    std::vector<std::uint32_t> chosen_;
    bool flattenPicked_ = false;
    bool railingsPicked_ = false;
    bool catalogClosed_ = false;  // Flatten Lot closed the category's catalog
    std::vector<Entry> entries_;
    std::vector<CoveringEntry> coverings_;
    std::vector<std::uint32_t> tools_;  // see setTools
    std::vector<std::uint32_t> halfWalls_;
    std::vector<std::uint32_t> fences_;
    std::vector<std::uint32_t> greenhouse_;  // see setGreenhouse
    std::vector<std::uint32_t> pools_;       // see setPools
    std::vector<std::uint32_t> fireplaces_;
    std::vector<std::uint32_t> staircases_;
    std::vector<std::uint32_t> platforms_;  // see setPlatforms
    std::vector<std::uint32_t> roofs_, dormers_;  // see setRoofs
    std::vector<std::uint32_t> roofPatterns_;
    std::vector<std::uint32_t> awnings_;    // see setAwnings
    std::vector<std::uint32_t> elevation_;  // see setElevation
    std::vector<std::uint32_t> water_;      // see setWater
    std::vector<std::uint32_t> groundPaints_;  // see setGroundPaints
    int autoRoofPanel_ = -1;                // the Auto Roof buttons' panel
    std::optional<AutoRoofPick> autoRoofPicked_;
    int anglePanel_ = -1;                   // the roof angle's slider panel
    GameScrollBar angleBar_;                // its value counts up from the least angle
    int angleShown_ = 0;
    DescriptionBox angleBox_;
    bool roofOptionOpened_ = false;  // see takeRoofOptionOpened
    Listing listing_ = Listing::Objects;
    bool wallPicked_ = false;  // see takeWallPicked
    std::optional<int> brushSizePicked_;  // see takeBrushSize
    CatalogGrid grid_;
};

} // namespace app
