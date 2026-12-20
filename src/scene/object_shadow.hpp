#pragma once
// Which shadow the game gives a lot object with its Shadows option at High. Each object asks for a
// kind when its model is set up, the room it stands in decides between the indoor and outdoor
// choice, and the kind decides whether the model's ground and wall shadow groups (groundshadow,
// wallshadow and the four directional wall shadows) are drawn.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ts2::scene::objectshadow {

enum class Kind : std::uint8_t {
    Model,  // no shadow of its own: the model's shadow groups are drawn as the model has them
    Quad,   // the model's shadow groups
    Sun,    // a picture of the model drawn from the sun, laid on the ground under it
    Live,   // a picture redrawn every frame, as Sims get (not drawn by the engine yet)
    None,   // nothing, and the model's shadow groups are hidden
};

// What the game reads from an object to choose its shadow.
struct Facts {
    int type = 0;               // OBJD field 9, the object type
    bool drawable = false;      // its model has something to draw and isn't "nullModel"
    bool hasShadowGroups = false;
    std::int16_t data8 = 0;     // object data 8, flags
    std::int16_t data13 = 0;    // object data 0x0D, wall placement flags
    std::int16_t data68 = 0;    // object data 0x44, the shadow wanted
    std::int16_t data42 = 0;    // object data 0x2A, placement flags
};

// Whether a model's mesh group is one of the six shadow groups.
bool isShadowGroup(const std::string& group);

// The shadow groups laid on walls, a bit each. The plain one shows whenever the walls aren't all
// down. The four named for a side show only with the walls up, where a wall stands behind them.
enum WallShadow : std::uint8_t { kPlainWallShadow = 1, kNorthWallShadow = 2, kSouthWallShadow = 4, kEastWallShadow = 8, kWestWallShadow = 16 };
constexpr std::uint8_t kSidedWallShadows = kNorthWallShadow | kSouthWallShadow | kEastWallShadow | kWestWallShadow;

// The bit of a model's mesh group, 0 for a group that isn't a wall shadow.
std::uint8_t wallShadowOf(const std::string& group);

// Whether a wall stands along the whole of a wall shadow. `low` and `high` are the corners of the
// box around it, in the lot's tiles, and `wallOn` tells whether a wall stands on the tile edge
// between two points. Each side of the box goes to its nearest grid line.
bool wallBehind(const std::array<float, 2>& low, const std::array<float, 2>& high, const std::function<bool(int x0, int y0, int x1, int y1)>& wallOn);

// The kind the object asks for. Sun is only a request: resolved() turns it into what is drawn.
Kind requested(const Facts& facts);

// The kind drawn for an object standing `outdoors` (in room 0).
Kind resolved(Kind requested, bool outdoors, const Facts& facts);

// The Shadows option's parts that decide object and Sim shadows (Graphics Rules' objectShadows, simShadows and guob).
struct Options {
    bool sims = true;     // Sims' projected shadows
    bool objects = true;  // objects' sun pictures
    bool groups = true;   // models' shadow groups
};

// The kind drawn with these options for an object whose kind at High is `kind`. Without sun pictures
// an object asking for one gets its shadow groups by the usual outdoor rule, and without shadow
// groups it gets nothing.
Kind inForce(Kind kind, const Facts& facts, const Options& options);

// Whether the model's shadow groups are drawn.
inline bool showsShadowGroups(Kind kind) {
    return kind == Kind::Model || kind == Kind::Quad;
}

// A model drawn from the sun at one facing. Every object of that model and facing shares it.
struct Picture {
    int mesh = -1;   // the scene mesh of the model at rest
    int facing = 0;  // eighths of a turn counterclockwise
    // The model's own space, turned to its facing, to the picture's clip space: x and y -1..1 across
    // the picture (y up), z 0..1 along the sun's way. Row-major, for column vectors.
    std::array<float, 16> camera{};
    int size = 0;  // texels, square: 32, 64 or 128
    // The box around the model turned to its facing, in its own space.
    std::array<float, 3> low{}, high{};

    bool operator==(const Picture&) const = default;
};

// An object laying its picture on the floor and ground around it.
struct Place {
    std::size_t picture = 0;
    std::array<float, 16> camera{};   // world to the picture's clip space
    std::array<float, 4> rect{};      // where it may fall: min x, max x, min y, max y
    int level = 0;                    // the storey it falls on, as the lot's height grid counts them
    std::size_t instance = 0;         // the scene instance casting it
};

// The floor quarters the pictures may fall on. The game lays them only on outdoor floors (room 0),
// so a porch takes an object's shadow and the room behind its wall doesn't. The terrain takes them
// wherever they fall.
struct OutdoorFloors {
    int width = 0, height = 0;       // the lot's tiles along its own x and y
    int firstLevel = 0, levels = 0;  // the levels held, as Place::level counts them (0 levels: no rooms known)
    // A byte per tile, by level, then y, then x: bit k set when quarter k (see quarterOf) is outdoors.
    std::vector<std::uint8_t> quarters;
    // The scene's frame to the lot's own, three rows of a rigid transform.
    std::array<float, 12> toLot{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
};

// The quarter of a tile a point at (fx, fy) inside it (0..1 each) lies in: the triangle from the
// tile's centre to its x-low edge 0, y-low 1, x-high 2, y-high 3.
int quarterOf(float fx, float fy);

struct Layout {
    std::vector<Picture> pictures;
    std::vector<Place> places;
    OutdoorFloors floors;
    // What it was laid with: the sun line in the lot's own frame, and where the scene shows the lot
    // (three rows of a rigid transform).
    std::array<float, 3> toSun{};
    std::array<float, 12> lotPlace{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
};

} // namespace ts2::scene::objectshadow
