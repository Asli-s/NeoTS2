#pragma once

#include "content/build_scripts.hpp"
#include "formats/array3d.hpp"
#include "formats/fencepostlayer.hpp"
#include "formats/stringmap.hpp"
#include "formats/walllayer.hpp"
#include "formats/wallgraph.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace ts2::content {

// From corner (ax, ay) to corner (bx, by), in tiles on the wall graph's axes.
struct WallSegment {
    float ax = 0, ay = 0, bx = 0, by = 0;
    std::int32_t level = 0;
    WallSegment reversed() const { return {bx, by, ax, ay, level}; }
};

// A quarter of a tile, or two neighbouring quarters (a half cut by a diagonal): the tile and a mask of
// quarter bits, 1 the -x quarter, 2 the +y, 4 the +x and 8 the -y.
struct TileQuarter {
    std::int32_t x = 0, y = 0, level = 0;
    std::uint8_t mask = 0;
};

// Whether a corner's coordinate is one a lot can have. A broken file may hold others, which would break
// the sorted lookups and the conversions to tile numbers.
bool usableCoordinate(float v);

// The quarter on a section's left, the side its graph's leftRoom names (with y downward).
TileQuarter leftQuarter(const WallSegment& segment);

// The tile's diagonals cut it into the four quarters.
TileQuarter quarterAt(float x, float y, std::int32_t level);

// The lot's tile bounds, ends included.
struct WallBounds {
    std::int32_t minX = 0, minY = 0, minLevel = 0;
    std::int32_t maxX = 0, maxY = 0, maxLevel = 0;
};

// A room grid (lot grids 9, 10 and 11): four 16-bit room ids a tile, one for each quarter.
class RoomGrid {
public:
    RoomGrid(array3d::Array3D& grid, std::int32_t firstLevel, const WallBounds& bounds);
    // The room of the lowest quarter in the mask, 0xFFFF for none or off the grid.
    std::uint16_t roomAt(const TileQuarter& q) const;
    // Queues the quarter on a section's left for room `id`. A quarter's first queue wins.
    void queue(const WallSegment& segment, std::uint16_t id);
    // Gives every queued quarter its room and spreads it over the quarters around that held the old one.
    void flush();

private:
    using Key = std::tuple<std::int32_t, std::int32_t, std::int32_t, std::int8_t>;  // level, x, y, mask
    struct Queued {
        std::uint16_t id = 0;
        bool noSeed = false;  // set when a quarter beside it is queued, and then it doesn't spread
    };
    std::uint16_t* cell(std::int32_t level, std::int32_t x, std::int32_t y);
    void set(std::uint16_t id, const TileQuarter& q);
    void spread(std::uint16_t oldId, std::uint16_t id, const TileQuarter& from);
    bool inBounds(float x, float y) const;

    array3d::Array3D& grid_;
    std::int32_t firstLevel_ = 0;
    WallBounds bounds_;
    std::map<Key, Queued> queued_;
};

// A wall graph at run time, as quad-edges: corners, sections and the rooms on their sides. A corner's
// sections go round it by angle.
class WallLayer {
public:
    explicit WallLayer(const wallgraph::WallGraph& saved);
    ~WallLayer();
    void setLevels(std::int32_t levels) { header_.levels = levels; }
    WallLayer(const WallLayer&) = delete;
    WallLayer& operator=(const WallLayer&) = delete;

    bool contains(const WallSegment& segment) const;
    // The sections with an end at (x, y), each from that point, in their order round it.
    std::vector<WallSegment> segmentsAt(float x, float y, std::int32_t level) const;
    // The section the way round it was added, when it is in the layer.
    std::optional<WallSegment> storedOf(const WallSegment& segment) const;
    std::vector<WallSegment> segments() const;
    // The id of the section between the segment's corners, either way round, or -1.
    std::int32_t idOf(const WallSegment& segment) const;
    // Adds a section and, with a room grid, splits the room it closes. `roomOf` gives a section's left room.
    void add(const WallSegment& segment, RoomGrid* grid, const std::function<std::int32_t(const WallSegment&)>& roomOf);
    // Takes a section out and, with a room grid, joins the rooms on its sides. False when there is none.
    bool remove(const WallSegment& segment, RoomGrid* grid, const std::function<std::int32_t(const WallSegment&)>& roomOf);
    wallgraph::WallGraph saved() const;

private:
    struct Vertex;
    struct Face;
    struct Edge;
    struct Ref {
        Edge* edge = nullptr;
        int r = 0;  // 0 the section, 1 its left room, 2 the section reversed, 3 its right room
        bool operator==(const Ref&) const = default;
    };
    static Ref rot(Ref e) { return {e.edge, (e.r + 1) & 3}; }
    static Ref sym(Ref e) { return {e.edge, (e.r + 2) & 3}; }
    static Ref invRot(Ref e) { return {e.edge, (e.r + 3) & 3}; }
    static Ref& onext(Ref e);
    static Ref oprev(Ref e) { return rot(onext(rot(e))); }
    static Ref faceNext(Ref e) { return invRot(onext(rot(e))); }
    static Vertex* org(Ref e);
    static Vertex* dest(Ref e) { return org(sym(e)); }
    static Face*& face(Ref e);
    static void splice(Ref a, Ref b);
    static float angle(Ref e);
    static WallSegment segmentOf(Ref e);

    Vertex* findVertex(float x, float y, std::int32_t level) const;
    Vertex* findOrMake(float x, float y, std::int32_t level);
    std::optional<Ref> find(const WallSegment& segment) const;
    void link(Vertex* v, Ref e);
    void unlink(Vertex* v, Ref e);
    bool inOrbit(Ref start, Ref e) const;
    bool evenCrossings(Ref e) const;
    Face* faceById(std::int32_t id) const;
    Face* newFace();
    void addRooms(Ref e, RoomGrid* grid, const std::function<std::int32_t(const WallSegment&)>& roomOf);
    void joinRooms(Ref e, RoomGrid* grid, const std::function<std::int32_t(const WallSegment&)>& roomOf);
    void reassign(Face* f, const std::function<std::int32_t(const WallSegment&)>& roomOf);

    wallgraph::WallGraph header_;  // what the saved graph keeps besides its lists
    // In the saved order, which the game keeps sorted by level, then x, then y, and the rooms by id.
    std::vector<std::unique_ptr<Vertex>> vertices_;
    std::vector<std::unique_ptr<Edge>> edges_;       // in the order added
    std::vector<std::unique_ptr<Face>> faces_;
};

// The lot's walls as the game's wall manager keeps them: twelve wall graphs, three room grids, the
// wall coverings and the wall patterns.
class WallManager {
public:
    // Graphs and grids by instance. The coverings are wall layer 4, by the ids of wall graph 24, and the
    // patterns are pattern map 0xD.
    WallManager(std::map<std::uint32_t, wallgraph::WallGraph>& graphs, std::map<std::uint32_t, array3d::Array3D>& grids,
                std::vector<walllayer::Entry>& coverings, std::map<std::uint16_t, stringmap::Entry>& patterns,
                const WallBounds& bounds, const BuildScripts& scripts);
    ~WallManager();

    // `style` is a wall style, a fence or half wall's GUID or a fence arch's id, and the patterns are
    // names, empty for none. A fence takes no patterns and an arch stands in its own graph (19) with
    // its own layer (see setArches). False with no lot tile on either side, or for stage sides and
    // light blockers, which have their own calls.
    bool add(std::uint32_t style, const std::string& left, const std::string& right, const WallSegment& segment);
    // Either way round.
    bool has(const WallSegment& segment) const;
    // The walls with an end at (x, y), each from that point, in the order the game walks round it.
    struct WallAt {
        WallSegment segment;
        std::uint32_t style = 0;
    };
    std::vector<WallAt> wallsAt(float x, float y, std::int32_t level) const;
    // Every wall, fence and half wall of the lot, in the order they were built.
    std::vector<WallAt> allWalls() const;
    std::optional<std::uint32_t> styleOn(const WallSegment& segment) const;
    // The diagonal that halves the tile for the floor tool: 1 from (x, y) to (x + 1, y + 1), 2 the
    // other, 0 none. Fence arches and wall styles 300 and 301 don't count. With both, 2 wins.
    int partingDiagonal(std::int32_t x, std::int32_t y, std::int32_t level) const;
    // Fence arches, which stand in a layer of their own: whether one stands on the segment, either way
    // round, and those with an end at (x, y).
    bool archOn(const WallSegment& segment) const;
    // Whether a wall that divides rooms (wall graph 5) stands on the segment, either way round.
    bool dividesOn(const WallSegment& segment) const;
    // Whether a half wall stands on the segment, either way round: in the plain half walls' graph (25),
    // or in the graph (31) of those with both ends beside a stage.
    bool halfWallOn(const WallSegment& segment, bool besideStage) const;
    std::vector<WallSegment> archesAt(float x, float y, std::int32_t level) const;
    // The section the way round it was added, its style and its pattern names, enough to undo taking it out.
    struct Kept {
        WallSegment segment;
        std::uint32_t style = 0;
        std::string left, right;
    };
    std::optional<Kept> keptOn(const WallSegment& segment) const;
    // The pattern on the section's side that leftQuarter(segment) names, empty for none. None with no
    // section there. Setting it returns false with no section there.
    std::optional<std::string> sidePattern(const WallSegment& segment) const;
    bool setSidePattern(const WallSegment& segment, const std::string& name);
    // Either way round. False when there is none. A section whose style isn't installed comes out of
    // every layer that holds it.
    bool remove(const WallSegment& segment);
    // Light blockers (wall style 300) are invisible walls that only stop light, as round an elevator's
    // shaft. They stand in their own graph (26) and may share a section with another wall. False with a
    // side off the lot or one already there, and when there is none to take out.
    bool addLightBlocker(const WallSegment& segment);
    bool removeLightBlocker(const WallSegment& segment);
    // The fence arches' layer (wall layer 0x12, by the ids of wall graph 19), which arches need first.
    void setArches(std::vector<walllayer::Entry>* coverings) { archCoverings_ = coverings; }
    // A stage's sides (wall style 301) stand in their own graph (28) and in the rooms' (5), with their
    // own coverings and pattern map, which this needs first. Adding one with patterns for its two sides
    // is false with a side off the lot or one already there. Taking one out has no checks, keeps the
    // rooms' section where a drawn wall or half wall still stands on it, and returns its patterns as
    // `left` and `right` were given.
    void setStageSides(std::vector<walllayer::Entry>* coverings, std::map<std::uint16_t, stringmap::Entry>* patterns) {
        stageCoverings_ = coverings;
        stagePatterns_ = patterns;
    }
    bool stageSideOn(const WallSegment& segment) const;
    bool addStageSide(const WallSegment& segment, const std::string& left, const std::string& right);
    std::optional<Kept> removeStageSide(const WallSegment& segment);
    std::optional<std::string> stageSidePattern(const WallSegment& segment) const;
    bool setStageSidePattern(const WallSegment& segment, const std::string& name);
    // Writes the layers back to the saved graphs.
    void save();
    // The lot got storeys up to this level (see openStoreysTo).
    void setHighestLevel(std::int32_t level);
    // postSpacing (posttilespacing) puts a post at every so many corners along a run, 0 for none between
    // its ends. A fence with no post model has 0.
    struct Fence {
        bool halfWall = false;
        int postSpacing = 0;
        float height = 0;  // the tallest fence at a corner gives its post
        bool bearsLoad = false;  // XFNC bearsload, which also keeps the ground under it level
        bool greenhouse = false;  // XFNC isgreenhouse: the only fences that hold up the storey above
    };
    // Nullopt for a style that is not a fence or half wall.
    void setFences(std::function<std::optional<Fence>(std::uint32_t style)> fenceOf) { fenceOf_ = std::move(fenceOf); }
    bool isHalfWall(std::uint32_t style) const;
    // Whether the build scripts have the style, or the manager knows it itself. Fences are not among them.
    static bool knownStyle(const BuildScripts& scripts, std::uint32_t style);
    std::optional<Fence> fence(std::uint32_t style) const { return fenceOf_ ? fenceOf_(style) : std::nullopt; }
    // Kept sorted by level, then x, then y, as the game keeps them.
    void setPosts(std::vector<fencepostlayer::Post>* posts) { posts_ = posts; }
    // Whether a corner needs a post: one fence or half wall section ends there, three or more meet, two
    // meet at an angle, the fences there with a post spacing are of more than one kind, an arch stands
    // there, or a post stands there already and a fence there has a post spacing.
    bool needsPost(float x, float y, std::int32_t level) const;
    // The posts a change put up, and those it changed or took down as they were before.
    struct PostChanges {
        std::vector<fencepostlayer::Post> added, replaced;
    };
    // Posts for a run of `count` fence or arch sections from (ax, ay) to (bx, by): at its ends, at
    // corners that need one and at every post spacing'th corner, every corner for an arch. Only corners
    // `built` accepts get one, and a post already there is refreshed.
    PostChanges addRunPosts(std::uint32_t style, float ax, float ay, float bx, float by, std::int32_t level, int count,
                            const std::function<bool(float x, float y)>& built);
    // A fence corner's post changes to postStyleAt when that is another fence's. Returns the post as it
    // was, when it changed. Stages at the corner are not done yet.
    std::optional<fencepostlayer::Post> refreshPost(float x, float y, std::int32_t level);
    // False when there was nothing to change.
    bool addPost(const fencepostlayer::Post& post);
    bool removePost(float x, float y, std::int32_t level);
    std::optional<fencepostlayer::Post> postAt(float x, float y, std::int32_t level) const;
    // With an arch at the corner, the first arch's style. Else the first of the tallest fences round the
    // corner, none with no fence.
    std::optional<std::uint32_t> postStyleAt(float x, float y, std::int32_t level) const;

private:
    struct Layers;
    std::uint32_t styleOf(const WallSegment& segment) const;
    // Which layers a section of `style` goes in, as a wall style's settings: none for a style this
    // can't add or take out.
    std::optional<WallStyle> layersOf(std::uint32_t style) const;
    bool addArch(std::uint32_t style, const WallSegment& segment);
    bool removeArch(const WallSegment& segment);
    std::int32_t roomByPoint(const WallSegment& segment, int kind) const;
    bool cornerOnStage(float x, float y, std::int32_t level) const;
    std::size_t halfWallLayer(const WallSegment& segment) const;
    void addPattern(const std::string& name);
    std::uint16_t patternId(const std::string& name) const;
    void releasePattern(std::uint16_t id);
    static void addPatternTo(std::map<std::uint16_t, stringmap::Entry>& patterns, const std::string& name);
    static std::uint16_t patternIdIn(const std::map<std::uint16_t, stringmap::Entry>& patterns, const std::string& name);
    static void releasePatternIn(std::map<std::uint16_t, stringmap::Entry>& patterns, std::uint16_t id);
    static bool paintSide(std::vector<walllayer::Entry>& coverings, std::map<std::uint16_t, stringmap::Entry>& patterns, std::int32_t id, bool left,
                          const std::string& name);

    std::map<std::uint32_t, wallgraph::WallGraph>& graphs_;
    std::vector<walllayer::Entry>& coverings_;
    std::map<std::uint16_t, stringmap::Entry>& patterns_;
    WallBounds bounds_;
    const BuildScripts& scripts_;
    std::unique_ptr<Layers> layers_;
    const array3d::Array3D* regions_ = nullptr;  // the platform region grid (instance 0x14), null without one
    std::int32_t firstLevel_ = 0;
    std::function<std::optional<Fence>(std::uint32_t)> fenceOf_;
    std::vector<fencepostlayer::Post>* posts_ = nullptr;
    std::vector<walllayer::Entry>* stageCoverings_ = nullptr;  // wall layer 0x1D, by the ids of wall graph 28
    std::vector<walllayer::Entry>* archCoverings_ = nullptr;   // wall layer 0x12, by the ids of wall graph 19
    std::map<std::uint16_t, stringmap::Entry>* stagePatterns_ = nullptr;  // pattern map 0x1E
};

} // namespace ts2::content
