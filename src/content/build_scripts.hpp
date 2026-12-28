#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "content/awnings.hpp"
#include "content/install.hpp"

namespace ts2::content {

// A wall style from walls.txt: the kind of partition a wall segment is (the wall layer's type).
struct WallStyle {
    bool thick = true;      // wallThickness standard (none: a flat plane, like a deck's skirt)
    bool rendered = true;   // notRendered: never drawn
    bool belowFloor = false;  // verticalSpan floorToFloorBasedCeiling: up to the floor's thickness above
    bool toRoof = false;      // verticalSpan floorToRoof: up to the roof (the attic walls under gable ends)
    // verticalSpan floorToFloor, the default. A stage wall (stageWall) is a span of its own.
    bool floorToFloor = true;
    bool cutAway = true;      // mayCutAway: cut down by the cutaway and walls-down views
    bool mayChangeSurface = true;  // mayChangeSurface: the wall paint tool may cover its sides
    bool blocksLight = true;  // blocksLight: stops lamp and window light spreading past it
    bool bearsLoad = true;    // bearsLoad: holds up floors and objects on the storey above
    bool blocksPlacement = true;  // blocksPlacement: divides rooms
    // requiresFlatBottom and requiresFlatTop: the ground under it, and the corners a storey up, are
    // levelled as it is built and stay so while it stands.
    bool flatBottom = true, flatTop = true;
    bool mayAttachObjects = true;    // mayAttachObjects: pictures, lamps and the like may hang on it
    bool mayPlaceDiagonally = true;  // mayPlaceDiagonally
    bool submersible = true;         // submersible: may stand with every side in pond water
    bool supportUnderneath = true;   // requiresSupportUnderneath
    bool blocksLocomotion = true;    // blocksLocomotion
    // deleteTool and deleteTools: the tools that may take it out, as bits. The wall tool is the partition tool, and
    // foundation, deck and pool sides go only with their platform (levelRoom).
    static constexpr std::uint8_t kDeletePartition = 1, kDeleteRoof = 2, kDeleteLevelRoom = 4, kDeleteModularStairs = 8;
    std::uint8_t deleteTools = 0x0F;
    // verticalSpan, as the game numbers it.
    enum class Span { Fixed, FloorToFloor, FloorToRoof, FloorToStairs, FloorToFloorBasedCeiling };
    Span span = Span::FloorToFloor;
    // Stage sides (stageWall) and invisible light blockers (invisibleLightBlocking) are kinds of their own.
    enum class Kind { Plain, InvisibleLightBlocking, Stage };
    Kind kind = Kind::Plain;
    std::string defaultPattern;
    // The wall tool's catalog entries for this style, one per clone (the tool's sub-modes). Each has
    // its thumbnail's UI image, its index in the catalog texts and its building tip (counted from 1,
    // 0 for none). None for a style with notInCatalog.
    struct CatalogClone {
        std::uint32_t thumbnailGroup = 0, thumbnailInstance = 0;
        int textIndex = -1;
        int tip = 0;
    };
    std::vector<CatalogClone> clones;
};

// A roof pattern from roofPatterns.txt: the textures of its top, underside, edge strip and trim strip.
struct RoofPatternTextures {
    std::string top, under, edges, trim;
    int textIndex = -1;     // its catalog text in the script's table, -1 for none
    bool inCatalog = true;  // false with notInCatalog
};

// The build catalog's text scripts (TSData/Res/Catalog/Scripts): which material each floor and
// wall pattern shows, the wall styles and the roof patterns. Pattern names are lowercase.
struct BuildScripts {
    std::map<std::string, std::string> floorPatterns;  // pattern name: material
    std::map<std::string, std::string> wallPatterns;
    // What walking a tile of a floor pattern costs a route (routingCost), by pattern name. The street
    // costs 4 and its crosswalks 1, as every pattern that isn't here does.
    std::map<std::string, float> floorRoutingCosts;
    // What each floor pattern sounds like underfoot (surfaceType), such as "cment" or "wdeck", by pattern name.
    std::map<std::string, std::string> floorSurfaces;
    // What each terrain paint sounds like underfoot (terrainTypeSoundSuffix), such as "grass", by paint name.
    std::map<std::string, std::string> groundSounds;
    // What each tile or wall side with a pattern takes from its room's score (crapScore), by
    // pattern name, for those that take any: a bare plywood foundation 1, a blank wall 0.1.
    std::map<std::string, float> floorCrapScores, wallCrapScores;
    // The patterns marked "default" (the base game's wall "blank" and plywood floor). A lot naming a
    // pattern the game doesn't have, such as removed custom content, shows the default one.
    std::string defaultFloorPattern, defaultWallPattern;
    std::map<std::uint32_t, WallStyle> wallStyles;
    // Where the wall styles' catalog texts are (catalogTextResource): the text file's name and its
    // string table. Each catalog clone's text index N has its price at string 3N, its name at 3N + 1
    // and its description at 3N + 2.
    std::string wallTextFile;
    std::uint32_t wallTextTable = 0;
    // Roof patterns by the id lots save. The base game's script holds pattern 0, the default manor
    // roof, which has no catalog entry.
    std::map<std::uint32_t, RoofPatternTextures> roofPatterns;
    // The roof pattern marked "default" (the manor roof). A roof whose pattern the game doesn't have,
    // such as removed custom content, shows it.
    std::optional<std::uint32_t> defaultRoofPattern;
    // The string table of the roof patterns' catalog texts.
    std::string roofPatternTextFile;
    std::uint32_t roofPatternTextTable = 0;
    // The Roof tool's kinds (roofs.txt), by id. Each has its catalog text index in roofTextFile's table
    // roofTextTable, its building tip (counted from 1, 0 for none), its picture's UI image, the slope it
    // is built with (none: the lot's, 0.5 at 45 degrees) and the floor of a mansard's flat top.
    struct RoofKind {
        int textIndex = -1;
        int tip = 0;
        std::uint32_t thumbnailGroup = 0, thumbnailInstance = 0;
        std::optional<float> slope;
        std::string floorPattern;
        std::string model;  // a dormer's shape, shown at the mouse until it is placed
    };
    std::map<std::uint32_t, RoofKind> roofKinds;
    // Their ids in catalog order: as the scripts first name them, older products first.
    std::vector<std::uint32_t> roofKindOrder;
    std::string roofTextFile;
    std::uint32_t roofTextTable = 0;
    // The wall layer types of fence arches (fencearches.txt), which the game keeps out of its layer
    // of walls and fences.
    std::set<std::uint32_t> fenceArches;
    // Each fence arch's models, in the order the arches first appear: the middle of a section, the
    // ends hung on the east and west sides of a post, and the post. Its catalog text index (-1 for
    // none) and whether the catalog may list it, its texts in archTextFile's table archTextTable.
    struct FenceArch {
        std::uint32_t id = 0;
        std::string center, east, west, post;
        int textIndex = -1;
        bool inCatalog = true;
    };
    std::vector<FenceArch> arches;
    std::string archTextFile;
    std::uint32_t archTextTable = 0;
    const FenceArch* arch(std::uint32_t id) const;
    // Each awning of awnings.txt by its id: its models, in the order of AwningModel.
    std::map<std::int32_t, std::array<std::string, kAwningModels>> awnings;
    // How the Awnings catalog lists each, in the file's order. Their texts are in awningTextFile's table
    // awningTextTable, a price at string 3N as for walls, and the building tip counts from 1 (0 for none).
    struct AwningKind {
        std::int32_t id = 0;
        int textIndex = -1;
        int tip = 0;
        bool inCatalog = true;
    };
    std::vector<AwningKind> awningKinds;
    std::string awningTextFile;
    std::uint32_t awningTextTable = 0;
    // The fences of fences.txt, in the order they first appear: each one's id, its catalog text index
    // (-1 for none), whether the Fences catalog may list it (no notInCatalog) and its models (railModel,
    // diagRailModel, postModel). Their texts are in fenceTextFile's table fenceTextTable, a price at
    // string 3N as for walls.
    struct ScriptFence {
        std::uint32_t id = 0;
        int textIndex = -1;
        bool inCatalog = true;
        std::string rail, diagonalRail, post;
    };
    std::vector<ScriptFence> fences;
    std::string fenceTextFile;
    std::uint32_t fenceTextTable = 0;
    // The floor pattern on top of each deck, foundation, pool and stage product (deckfoundations.txt),
    // by the product's id, which the lot's platform region grid holds under it. Lowercase.
    std::map<std::int32_t, std::string> platformFloors;
    // Each of those products: what it is, the wall style of its sides and the catalog text index of
    // its square kind (its first clone), whose string 3N in the platform text table is its price.
    struct Platform {
        enum class Kind { Foundation, Deck, Pool, Stage };
        Kind kind = Kind::Foundation;
        std::uint32_t wallStyle = 0;
        int textIndex = -1;
        // supportLayout as bits: 1 -floodfill, 2 -edgefill, 4 -corners. A deck with any stands on
        // support columns, supportObject on the ground storey and supportObjectUpperLevel above it.
        static constexpr std::uint8_t kFloodFill = 1, kEdgeFill = 2, kCorners = 4;
        std::uint8_t supportLayout = 0;
        std::uint32_t supportObject = 0, supportObjectUpper = 0;
    };
    std::map<std::int32_t, Platform> platforms;
    std::string platformTextFile;
    std::uint32_t platformTextTable = 0;
    // A fireplace from fireplaces.txt: the object names of its pieces, the mantle or hearth a Sim
    // uses, the chimney above it on each storey, the chimney top over the roof (and its footprint
    // under a roof) and the piece on a foundation storey. Its catalog text index N has its price at
    // string 3N, its name at 3N + 1 and its description at 3N + 2 of its own text table, and its
    // building tip (counted from 1, 0 for none) ends the description.
    struct Fireplace {
        std::string mantle, chimney, top, topFootprint, foundation;
        std::string textFile;
        std::uint32_t textTable = 0;
        int textIndex = -1;
        int tip = 0;
    };
    // By the fireplace's id.
    std::map<std::int32_t, Fireplace> fireplaces;
    // A staircase from modularstairs.txt: the selector GUIDs of its pieces, and its catalog text and
    // building tip as a fireplace's. A staircase marked notInCatalog isn't listed.
    struct Staircase {
        std::uint32_t landing = 0, placeholder = 0, step = 0, topStep = 0, bottomStep = 0;
        std::string textFile;
        std::uint32_t textTable = 0;
        int textIndex = -1;
        int tip = 0;
        bool inCatalog = true;
    };
    // By the staircase's id. The first product to give an id keeps it, as the game's catalog does.
    std::map<std::int32_t, Staircase> staircases;
    // One kind of a deck, foundation, pool or stage product in the platform tool's catalog: variant 0
    // the square kind, 1 the diagonal one. Its key, which the game's cached catalog picture is filed
    // under, counts the kinds in load order. Its catalog text index N has its price at string 3N of
    // the platform text table, its name at 3N + 1 and its description at 3N + 2 (-1 for none), and
    // its building tip (counted from 1, 0 for none) ends the description. The kinds share the text of
    // a product that has only one, as a pool does.
    struct PlatformEntry {
        std::int32_t key = 0, product = 0;
        Platform::Kind kind = Platform::Kind::Foundation;
        int variant = 0;
        int textIndex = -1;
        int tip = 0;
    };
    // By key. A product gets its kinds where its id first appears, and product 5 (a pool) has only
    // the square kind.
    std::vector<PlatformEntry> platformCatalog;
    // A Build mode tool listed in a catalog, from userToolProxies.txt: its catalog picture, and its
    // catalog text and building tip as a fireplace's. The level terrain tool is 0xAAE62C5B.
    struct ToolProxy {
        std::uint32_t thumbnailGroup = 0, thumbnailInstance = 0;
        std::string textFile;
        std::uint32_t textTable = 0;
        int textIndex = -1;
        int tip = 0;
    };
    // By the tool's id. A later product's entry replaces an earlier one.
    std::map<std::uint32_t, ToolProxy> toolProxies;
    // A terrain sculpt brush from terrainSculptBrushes.txt: what it does at each corner, its profile
    // image (IMG resource instance), how much each pixel of it moves a corner, and its catalog picture,
    // text and tip as a tool proxy's. No script lists the water tool, which has the operation Pond.
    struct SculptBrush {
        enum class Operation { Raise, Lower, Smooth, Pond };
        std::string name;
        Operation operation = Operation::Raise;
        std::uint32_t profile = 0;
        float strength = 0;
        std::uint32_t thumbnailGroup = 0, thumbnailInstance = 0;
        std::string textFile;
        std::uint32_t textTable = 0;
        int textIndex = -1;
        int tip = 0;
        bool inCatalog = true;
    };
    // In the order the brushes first appear. A later product's brush of the same name replaces it.
    std::vector<SculptBrush> sculptBrushes;

    // Whether a wall segment of this wall layer type is a full room wall: a drawn wall style spanning
    // floor to floor. Fences (types that are GUIDs) and unknown styles are not.
    bool isRoomWall(std::uint32_t type) const {
        const auto it = wallStyles.find(type);
        return it != wallStyles.end() && it->second.rendered && it->second.floorToFloor;
    }

    // Adds one product's scripts. Its entries replace those of earlier products.
    void addPatterns(std::string_view text, bool walls);
    void addWallStyles(std::string_view text);
    void addRoofPatterns(std::string_view text);
    void addRoofKinds(std::string_view text);
    void addFenceArches(std::string_view text);
    void addAwnings(std::string_view text);
    void addFences(std::string_view text);
    void addPlatforms(std::string_view text);
    void addFireplaces(std::string_view text);
    void addStaircases(std::string_view text);
    // Adds one product's deckfoundations.txt kinds to platformCatalog.
    void addPlatformCatalog(std::string_view text);
    void addToolProxies(std::string_view text);
    void addSculptBrushes(std::string_view text);
    void addGroundPaints(std::string_view text);
};

// The scripts of every product, in load order.
BuildScripts loadBuildScripts(const std::vector<Product>& products);

// The GUIDs of the build catalog's greenhouse walls: the fences (XFNC resources in each product's
// Catalog/Patterns packages and in the player's Downloads) whose isgreenhouse is set. A fence that
// can't be read is left out.
std::set<std::uint32_t> loadGreenhouseFences(const std::vector<Product>& products);
// The GUIDs of the catalog's fences a Sim may walk over (XFNC maywalkover). They are the only
// room walls that don't block walking.
std::set<std::uint32_t> loadWalkOverFences(const std::vector<Product>& products);
// The GUIDs of the build catalog's fences whose property `property` (isgreenhouse, bearsload) is set.
std::set<std::uint32_t> loadFencesWith(const std::vector<Product>& products, const std::string& property);

} // namespace ts2::content
