#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ts2::effects {

// The game's effects file (TSData/Res/Effects/effects.package, resource 0xEA5118B0). It holds 13
// lists of blocks, one per block type, then the visual effects built from them and the names the
// game starts them by.
constexpr std::uint32_t kEffectsType = 0xEA5118B0;

// The block types, numbered as visual effect components name them. The others (4, 5, 9 and 13)
// are read but their meaning is not known yet.
enum class BlockType : std::uint8_t {
    Particles = 1,
    MetaParticles = 2,
    Decal = 3,
    Sequence = 6,
    Sound = 7,
    Camera = 8,
    Model = 10,
    Screen = 11,
    Water = 12,
};
constexpr int kBlockTypes = 13;

// The highest effect level, which Graphic Effects at High gives (effectPriorityLevel in Graphics Rules).
inline constexpr std::uint16_t kHighestLevel = 3;

// A value over an effect's life: evenly spaced samples from its start to its end, or a "packed"
// curve of four values, the effect script's sin.
struct Curve {
    std::vector<float> values;
    bool packed = false;

    // The value at `t`. Samples blend linearly over 0 to 1 and give 0 past either end. A packed curve
    // gives v0 * sin((t - v2) * v1) + v3 at any `t`. 0 for an empty curve.
    float at(float t) const;
};

// Moves the camera while it plays. `curves` are the block's nine curves in file order, over its length:
// 0 and 1 the amount and frequency of a shake, 2 to 4 its turns about z, y and x in full turns (flag 0x10),
// 5 the yaw offset in degrees (0x40), 6 the field of view in full turns, 7 and 8 the near and far clip
// (all three with 0x20). An empty curve leaves the view's own value.
struct CameraBlock {
    static constexpr std::uint32_t kMoves = 0x2;        // the view goes where the block's effect is
    static constexpr std::uint32_t kOwnTurn = 0x4;      // turned by its own turn too, not just its parent's
    static constexpr std::uint32_t kHeadingOnly = 0x8;  // of that turn, only the one about the upright
    static constexpr std::uint32_t kTurns = 0x10;
    static constexpr std::uint32_t kLens = 0x20;
    static constexpr std::uint32_t kOrbits = 0x40;
    // What these are for is known only from the effect script's names, apart from kMovesView: the goal of the player's
    // view follows the effect.
    static constexpr std::uint32_t kSuspendsView = 0x80, kPicksView = 0x100, kSetsZoom = 0x200, kSetsTurn = 0x400;
    static constexpr std::uint32_t kMovesView = 0x800, kTurnsView = 0x1000, kKeepsView = 0x2000;
    static constexpr std::uint32_t kNoStop = 0x8000;  // goes on until it is stopped
    static constexpr std::uint32_t kHoldsView = 0x10000;  // keeps a picture of the view as it starts, for a screen block to show
    static constexpr std::uint32_t kHoldsLastView = 0x20000;  // keeps a picture of its last view as it stops
    std::uint32_t flags = 0;
    float length = 0;  // seconds
    std::array<Curve, 9> curves;
    enum class Shake : std::uint8_t { Random, Sine, Unknown };
    Shake shake = Shake::Random;
    float shakeAspect = 1;  // divides the shake across the screen and multiplies the one up and down
    std::string name;
};

// Plays visual effects one after another: each item plays the named effect for a time picked
// from its range, in seconds (an empty name waits).
struct SequenceBlock {
    static constexpr std::uint32_t kLoops = 0x1;           // starts over after its last item
    static constexpr std::uint32_t kStartsPrewarmed = 0x2;
    static constexpr std::uint32_t kLetFinish = 0x4;       // a replaced item is left to finish by itself, and the last ends hard
    static constexpr std::uint32_t kKeepPlaying = 0x8;     // the next item doesn't stop the one before

    struct Item {
        std::array<float, 2> range{};
        std::string effect;
    };
    std::vector<Item> items;
    std::uint32_t flags = 0;
};

// Something particles bounce off: a parallelogram that moves with the effect, or the lot's own floors and walls.
struct Collider {
    enum class Kind : std::uint8_t { Plane, Walls, Floors, WallsAndFloors };
    Kind kind = Kind::Plane;
    std::array<float, 3> point{}, edgeA{}, edgeB{};  // a plane's corner and its two sides. It faces edgeA x edgeB
    float bounce = 0;       // the share of its speed into the surface a particle bounces back with
    float slide = 0;        // the share of its speed along the surface a particle keeps
    float stop = 0;         // each hit takes this much off the square of its speed
    float radius = 0;       // how far from its middle a particle touches, times its size
    float deathChance = 0;  // of dying at a hit
    std::string bounceEffect, deathEffect;
};

// A pull on each particle. Type 0 pulls only when told to by a script, which isn't done yet, and isn't kept. Type 1 pulls
// towards `point`, which moves with the effect. The others stay where they are: 2 pulls towards the line through `point`
// along `direction`, 3 towards the plane across it, 4 towards the sphere whose radius is the first part of `direction`.
// `strength` runs over the distance as a share of `range`. A particle closer than `killRadius` dies.
struct Attractor {
    std::uint8_t type = 0;
    std::array<float, 3> point{};
    Curve strength;
    float range = 1, killRadius = -1;
    std::array<float, 3> direction{1, 0, 0};  // only an effect script can give another one
};

// Waves that move where a particle is drawn, not the particle itself: each adds amplitude * sin(t * frequency +
// phase . (position - the effect's place)), so particles close together move in step.
struct Wave {
    float frequency = 0;  // radians per second
    std::array<float, 3> phase{}, amplitude{};
};

// Where a particle should be and how it should move at a time in its life, in seconds. For whole effects, time 0 on
// the last point stands for the end of its life.
struct PathPoint {
    std::array<float, 3> position{}, velocity{};
    float time = 0;
};

// A particle system. Every curve and the colour list run over a particle's life (age / life).
// What the fields not kept here do is not known yet, or not needed so far.
struct ParticleBlock {
    static constexpr std::uint64_t kCollides = 0x18;  // either bit: `colliders` are met
    static constexpr std::uint64_t kCollidesByName = 0x8;  // of those bits, the one a script sets
    static constexpr std::uint64_t kBursts = 0x1;     // emits `count` particles every `interval`
    static constexpr std::uint64_t kHoldCount = 0x2;  // keeps `count` particles alive, replacing the dead
    static constexpr std::uint64_t kModel = 0x400000;  // `texture` names a shape to draw instead of a sprite
    static constexpr std::uint64_t kMaterial = 0x200000;  // `texture` names a material for the sprite instead of a texture
    static constexpr std::uint64_t kAcceptsPicture = 0x1000000;  // a script can give it another texture, as balloons do
    static constexpr std::uint64_t kAcceptsComposite = 0x2000000;
    static constexpr std::uint64_t kLit = 0x800000;  // the effect script's -light
    static constexpr std::uint64_t kSustain = 0x4;     // holds its last cycle after `burstLimit`, instead of stopping
    static constexpr std::uint64_t kHeadStart = 0x20;  // starts half its stretched length ahead, so its tail is at the emitter
    static constexpr std::uint64_t kDirectionIsSpawn = 0x40;  // a particle flies away from where it started
    static constexpr std::uint64_t kBall = 0x100;      // starts in a ball filling the spawn box
    static constexpr std::uint64_t kScaleWithSize = 0x800;    // emission times the effect's scale
    static constexpr std::uint64_t kScaleWithArea = 0x1000;   // emission times its square
    static constexpr std::uint64_t kScaleWithVolume = 0x2000;  // emission times its cube
    static constexpr std::uint64_t kScaleParticles = 0x4000;  // new particles' size times the effect's scale
    static constexpr std::uint64_t kMeetsGround = 0x8000;     // it stays above the ground, sliding along it or bouncing off
    static constexpr std::uint64_t kLiesOnGround = 0x10000;   // with kMeetsGround, always
    static constexpr std::uint64_t kAvoidsGround = 0x20000;   // it steers away from ground ahead instead of meeting it
    static constexpr std::uint64_t kDiesOffTerrain = 0x40000;
    static constexpr std::uint64_t kRandomWalk = 0x100000;    // `walk` pushes all the particles about
    static constexpr std::uint64_t kAttractor = 0x4000000;    // `attractors` pull on the particles
    static constexpr std::uint64_t kOldAttractorPoint = 0x8000000;  // in an old file, its one attractor has a point
    static constexpr std::uint64_t kScaleExisting = 0x10000000;  // size messages also reach live particles
    static constexpr std::uint64_t kRestartsPassedOn = 0x20000000;  // particles a part passes on to this one are made anew
    static constexpr std::uint64_t kCycleKill = 0x40000000;   // each new cycle kills the live particles
    static constexpr std::uint64_t kDirectLayer = 0x80000000;  // `layer` is the material's layer as it stands
    static constexpr std::uint64_t kAspectAfterTurn = 0x100000000;  // the aspect narrows the turned sprite
    // Particles fly along `path`. A pulled one is still moved by forces and stopped by colliders, a rigid one isn't. From
    // the path's start means along the path itself, otherwise along the same line from where each particle started.
    static constexpr std::uint64_t kPulledAlongPath = 0x200000000;
    static constexpr std::uint64_t kRigidPath = 0x400000000;
    static constexpr std::uint64_t kFromPathStart = 0x800000000;
    // Its speed range is 0. A still shape that isn't turned to the camera then lines up along a second
    // random direction instead of its flight. Sprites aren't changed by it.
    static constexpr std::uint64_t kNoSpeed = 0x2000000000;

    // Ways to line up a sprite or a shape (the effect script's align). The flight ones turn the named axis along the
    // particle's flight, the level ones only along its heading.
    enum Alignment : std::uint8_t {
        Camera = 0,
        Ground = 1,
        FlightX = 2,
        FlightY = 3,
        FlightZ = 4,
        Source = 5,
        ZPole = 6,
        LevelX = 7,
        LevelY = 8,
        LevelBackY = 9,
    };
    // Ways to draw a sprite (the effect script's draw).
    enum Draw : std::uint8_t {
        Decal = 0,
        DecalInvertDepth = 1,
        DecalIgnoreDepth = 2,
        DepthDecal = 3,
        Additive = 4,
        AdditiveInvertDepth = 5,
        AdditiveIgnoreDepth = 6,
        Modulate = 7,
    };

    // What new particles are moved to before `pinOffset` is added: the floor under them, or a landing spot of
    // rain picked on the lot's tops or its pools.
    enum class Pin : std::uint8_t { None, Floor, Tops, Pools };

    // A push that changes every so often. Each change waits a time from `retime`, picks a strength from
    // `speed` and turns two headings by a random share of `turn` plus `leastTurn`, in full turns.
    struct Walk {
        std::array<float, 2> retime{}, speed{};
        float turn = 0, leastTurn = 0;
    };

    std::uint64_t flags = 0;
    std::array<float, 2> life{};  // seconds, picked from the range
    float prewarm = 0;            // seconds played before it is first shown
    std::array<float, 2> delay{}, gap{};  // seconds, each used when its first value isn't negative
    std::array<float, 3> directionLow{}, directionHigh{};
    std::array<float, 2> speed{};
    std::array<float, 3> spawnLow{}, spawnHigh{};  // the box particles start in
    float ring = -1;      // 0 or more: the box holds a torus of this thickness
    Curve count;          // particles per burst or kept alive, or per second over a cycle of `interval`
    float interval = 0;   // seconds in a cycle
    std::uint16_t burstLimit = 0;  // cycles, 0: endless
    float speedScale = 0;  // above 0: emission also grows with how fast the effect moves
    Curve size;           // a sprite's height in world units, a shape's scale
    float sizeVary = 0;   // each of these varies a particle by a random factor in [1 - vary, 1 + vary]
    Curve aspect;         // narrows a sprite's width (its size is its height)
    float aspectVary = 0;
    std::array<float, 3> rotationAxis{0, 0, 1};
    std::array<float, 2> rotationScale{1, 1};  // multiplies the rotation curve
    float rotationOffset = 0;
    Curve rotation;       // full turns for sprites, radians for shapes, about `rotationAxis`
    // A shape turns about this many axes, the second one after the first. Sprites only have the first.
    std::uint8_t rotationAxes = 1;
    std::array<float, 3> secondAxis{0, 0, 1};
    std::array<float, 2> secondScale{1, 1};
    float secondOffset = 0;
    Curve secondRotation;
    std::vector<std::array<float, 3>> pivots;  // where the sprite turns, over its life, from its middle in shares of its size
    std::array<float, 3> pivotVary{};
    Curve alpha;
    float alphaVary = 0;
    std::vector<std::array<float, 3>> colours;
    std::array<float, 3> colourVary{};
    std::string texture;  // or a shape's name, with kModel
    std::uint8_t atlasColumns = 1, atlasRows = 1;
    std::uint8_t alignment = 0;  // see Alignment
    std::uint8_t blend = 0;      // see Draw
    float layer = 0;
    float framesPerSecond = 0;   // with an atlas
    std::uint8_t firstFrame = 0, frameCycle = 0;  // frameCycle 0: frames never wrap
    std::array<float, 3> gravity{};
    float windShare = 0;
    float blast = 0;  // pushes away from `blastCentre`
    std::array<float, 3> blastCentre{};
    float drag = 0;   // the share of its speed a particle loses each second
    float stretch = 0;  // above 0: a sprite stretches along its flight past this speed
    std::array<std::uint8_t, 4> screenEdge{};  // the effect script's screenBloom bytes
    Walk walk;
    std::vector<Attractor> attractors;
    float screw = 0;  // turns where a particle is drawn about the effect's upright axis, in radians per unit of height above it
    std::vector<Wave> waves;  // t is the seconds the effect has played
    // Draws a sprite beside its flight and circling it, over its life. Such a sprite has no screw.
    struct Spiral {
        // How a value goes with the particle's speed.
        enum class BySpeed : std::uint8_t { No, Times, Over };
        Curve radius;           // world units
        BySpeed radiusBySpeed = BySpeed::No;
        float radiusVary = 0;
        float mostRadius = 0;
        Curve turn;             // full turns
        BySpeed turnBySpeed = BySpeed::No;
        float turnVary = 0;
    };
    Spiral spiral;
    std::vector<PathPoint> path;
    bool extendsPathBefore = false, extendsPathAfter = false;  // it goes on straight past that end of the path
    std::string deathEffect;  // played where a particle dies
    std::vector<Collider> colliders;
    std::array<float, 7> terrain{};  // how particles meet the terrain, in scene::TerrainMeeting's order
    Pin pin = Pin::None;
    std::array<float, 3> pinOffset{};
};

// A particle system whose particles each play a visual effect, by name.
struct MetaParticleBlock {
    static constexpr std::uint64_t kBursts = 0x1;     // makes `count` particles every `interval`
    static constexpr std::uint64_t kHeadStart = 0x10;  // starts half its size ahead along its flight
    static constexpr std::uint64_t kBall = 0x800;      // starts in a ball filling the spawn box
    static constexpr std::uint64_t kCollides = 0x20;   // `colliders` are met
    static constexpr std::uint64_t kMeetsGround = 0x40;
    static constexpr std::uint64_t kLiesOnGround = 0x80;
    static constexpr std::uint64_t kAvoidsGround = 0x100;
    static constexpr std::uint64_t kDiesOffTerrain = 0x200;
    static constexpr std::uint64_t kPinnedToTerrain = 0x400;
    static constexpr std::uint64_t kStartsOnTerrain = 0x1000;
    static constexpr std::uint64_t kStartsOnWindySide = 0x2000;
    static constexpr std::uint64_t kStartPinnedToTerrain = 0x4000;
    static constexpr std::uint64_t kStartPinnedToWater = 0x8000;
    static constexpr std::uint64_t kStartHeights = 0x10000;  // only where the ground lies between two heights in `terrain`
    static constexpr std::uint64_t kHoldCount = 0x2;  // keeps `count` particles alive, replacing the dead
    static constexpr std::uint64_t kSustain = 0x4;    // holds its last cycle after `burstLimit`, instead of stopping
    static constexpr std::uint64_t kScaleWithSize = 0x80000;     // emission times the effect's scale
    static constexpr std::uint64_t kScaleWithArea = 0x100000;    // emission times its square
    static constexpr std::uint64_t kScaleWithVolume = 0x200000;  // emission times its cube
    static constexpr std::uint64_t kScaleParticles = 0x400000;   // new particles' size times the effect's scale
    static constexpr std::uint64_t kWanderAll = 0x800000;        // `wander` pushes all the particles alike
    static constexpr std::uint64_t kWanderEach = 0x1000000;      // `wander` pushes each particle by itself
    static constexpr std::uint64_t kWanderAtOnce = 0x2000000;    // wandering takes its strength at the start without its first wait
    static constexpr std::uint64_t kAttractor = 0x8000000;       // `attractors` pull on the particles
    static constexpr std::uint64_t kOldAttractorPoint = 0x10000000;  // in an old file, its one attractor has a point
    static constexpr std::uint64_t kPulledAlongPath = 0x20000000;  // particles are drawn along `path`, and forces still move them
    static constexpr std::uint64_t kFollowsPath = 0x40000000;    // particles fly along `path` instead of by speed and forces
    static constexpr std::uint64_t kRestartsPassedOn = 0x100000000;  // particles a part passes on to this one are made anew

    // A pull that wanders a particle about: every `retime` seconds (picked from the range) it
    // picks a new strength from `speed` and turns its heading by up to `turn` of a full turn,
    // at least `leastTurn`. `upward` (0 to 1) tilts the pull from flat to straight up.
    struct Wander {
        std::array<float, 2> retime{}, speed{};
        float turn = 0, leastTurn = 0, upward = 0;
    };
    std::uint64_t flags = 0;
    std::array<float, 2> life{};  // seconds, picked from the range
    float prewarm = 0;            // seconds played before it is first shown
    std::array<float, 2> delay{}, gap{};  // seconds, each used when its first value isn't negative
    std::array<float, 3> directionLow{}, directionHigh{};
    std::array<float, 2> speed{};
    float damping = 0;            // the share of its speed a particle loses each second
    std::array<float, 3> spawnLow{}, spawnHigh{};  // the box particles start in
    float ring = -1;      // 0 or more: the box holds a torus of this thickness
    Curve count;          // particles per burst or kept alive, or per second over a cycle of `interval`
    float interval = 0;   // seconds in a cycle
    std::uint32_t burstLimit = 0;  // cycles, 0: endless
    Curve size;  // scales the effects its particles play
    float sizeVary = 0;   // each of these varies a particle by a random factor in [1 - vary, 1 + vary]
    Curve rotation;       // full turns about the vertical
    float rotationVary = 0;  // above 0: the rotation times a random number in [-vary, vary]
    std::vector<std::array<float, 3>> colours;
    std::array<float, 3> colourVary{};
    Curve alpha;
    float alphaVary = 0;
    std::uint8_t alignment = 0;  // the effect script's align
    // Above 0, a particle aligned along its flight turns about the vertical only, easing toward its
    // heading by 1 / (15 * alignSmoothing) of the way each update.
    float alignSmoothing = 0;
    std::array<float, 3> gravity{};
    float windShare = 0;
    float blast = 0;  // pushes away from `blastCentre`
    std::array<float, 3> blastCentre{};
    float screw = 0;  // as a particle system's
    std::vector<Wave> waves;  // t is the block's interval times the seconds it has played
    std::array<std::uint8_t, 4> screenEdge{};  // the effect script's screenBloom bytes
    std::array<float, 10> terrain{};  // how particles meet the terrain, see meta_particles.cpp
    std::array<Wander, 2> wander;
    std::vector<Collider> colliders;
    std::string effect;
    std::vector<Attractor> attractors;
    std::vector<PathPoint> path;
    // Not 0: a pulled particle further from the next point than this speed covers in the time left waits for itself, its
    // age going back to the point before.
    float pathSpeed = 0;
};

// A texture laid on the ground (or the water). Every curve and the colour list run over its life.
// The effect script's "light" (0x02) and "ring" (0x20) flags are never used by the original.
struct DecalBlock {
    static constexpr std::uint32_t kOnWater = 0x04;
    static constexpr std::uint32_t kRepeats = 0x08;      // repeats its texture `repeat` times
    static constexpr std::uint32_t kTerrainSized = 0x10;
    static constexpr std::uint32_t kStatic = 0x40;       // only its alpha changes over its life
    // How it is drawn over what is below: the game's OverlayDecal, OverlayAdditive, OverlayModulate,
    // OverlayDecalInverseDepth and OverlayDrawNoOverlap materials.
    enum class Draw : std::uint8_t { Decal, Added, Multiplied, Behind, NoOverlap };
    enum class Life : std::uint8_t { Loops, Once, Holds };
    std::uint32_t flags = 0;
    std::string texture;
    Draw draw = Draw::Decal;
    Life lifeMode = Life::Loops;
    float life = 0;             // seconds
    Curve rotation;             // full turns
    Curve size;                 // world units
    Curve alpha;
    std::vector<std::array<float, 3>> colours;
    Curve aspect;
    float alphaVary = 0, sizeVary = 0;  // each a random factor in [1 - vary, 1 + vary]
    float rotationVary = 0;             // the rotation times a random number in [-vary, vary], 1 without one
    float repeat = 1;                   // texture repeats, with flag 0x08
    std::array<float, 2> textureOffset{};
};

// A full-screen layer (mode 0 additive, 1 blend, 2 tint, 3 brighten, 4 camera view, 5 skybox).
// Lays its picture, or its colour without one, over the whole view.
struct ScreenBlock {
    static constexpr std::uint8_t kAdded = 0, kBlended = 1, kTinted = 2, kBrightened = 3;
    static constexpr std::uint8_t kHeldView = 4;  // shows the picture a camera block held
    static constexpr std::uint32_t kLoops = 1, kStays = 2;
    std::uint8_t mode = 0;
    std::uint32_t flags = 0;
    std::vector<std::array<float, 3>> colours;
    Curve strength;
    float length = 0, delay = 0;
    std::string texture;

    std::optional<std::array<float, 4>> at(double seconds) const;
};

// A splash in the water at the effect's place: a hot tub's or a pool's surface ripples from it.
struct WaterBlock {
    static constexpr std::uint32_t kOwnSurface = 0x1;  // makes a small water surface of its own instead, with no splash (not read further)
    std::uint32_t flags = 0;
    float size = 0;      // how many rings of points it pushes, a quarter of a tile apart
    float strength = 0;  // how high it lifts the water
    float interval = 0;  // seconds between splashes, 0 for a single one
};

// Plays a sound at the effect's place from its start until it is stopped.
struct SoundBlock {
    std::uint32_t track = 0;  // the low half of the track's key
    float moveEvery = 0.5f;   // seconds between moves of the sound to where the effect is, 0 to leave it where it started
    float length = 0;         // seconds until it is cut, 0 to play until stopped
};

// Shows a model from its start until it is stopped, where its effect places it. Its colour and
// alpha are times the effect's colour and alpha, and the model is drawn tinted and see-through by
// them unless all four are 1. How `size` scales a model is not known yet.
struct ModelBlock {
    std::string model;  // the model's resource name, "_cres" included
    float size = 1;
    std::array<float, 3> colour{1, 1, 1};
    float alpha = 1;
};

// One part of a visual effect: a block, by its type and its place in that type's list, placed by
// `orientation` (3x3, rows, which the file keeps by columns), `offset` and `scale`. It plays only while
// the game's state matches `state` under `stateMask`.
struct Component {
    static constexpr std::uint32_t kIgnoreLength = 0x1;  // the effect can finish while this part still plays
    // Particle systems with kStage in a row are the stages of one: at the end of its life a particle goes on to the next.
    static constexpr std::uint32_t kStage = 0x2;
    static constexpr std::uint32_t kLastStage = 0x4;     // with kStage, no part follows this one
    static constexpr std::uint32_t kStateList = 0x8;     // one of a run of blocks that one part switches between
    static constexpr std::uint32_t kEndsStateList = 0x10;
    static constexpr std::uint32_t kIgnoreParams = 0x20;  // the effect's alpha and colour don't reach this part

    std::string name;  // the visual effect to play for type 0, otherwise an authoring label
    std::uint8_t type = 0;
    std::uint32_t flags = 0;
    std::int32_t index = 0;
    float scale = 1;
    std::array<float, 9> orientation{};
    std::array<float, 3> offset{};
    // Plays at levels of detail from lowestDetail up to, not including, detailEnd (the script's lodRange).
    std::uint8_t lowestDetail = 1, detailEnd = 5;
    // Each runs across that range of levels of detail, and multiplies the part's particles.
    std::array<float, 2> rateByDetail{1, 1}, sizeByDetail{1, 1}, alphaByDetail{1, 1};
    std::uint32_t state = 0, stateMask = 0;
    // Components of one group (a run of the same id, 0 for none) play one of them, picked at random by
    // their weights: a roll below 0x10000 against their running total.
    std::uint16_t group = 0, weight = 0;
    float timeScale = 1;  // the part's time runs this much faster
};

struct VisualEffect {
    // The effect script's keywords.
    static constexpr std::uint32_t kViewRelative = 0x1;
    static constexpr std::uint32_t kCameraFacing = 0x2;
    static constexpr std::uint32_t kCameraAttached = 0x4;
    static constexpr std::uint32_t kNoAutoStop = 0x8;   // plays until told to stop, even with nothing left
    static constexpr std::uint32_t kHardStop = 0x10;    // every stop is a hard stop
    static constexpr std::uint32_t kRigid = 0x20;       // living particles move with the effect
    static constexpr std::uint32_t kIgnoreParams = 0x40;  // takes no alpha or colour from outside
    static constexpr std::uint32_t kApplyCursor = 0x80;
    static constexpr std::uint32_t kIgnoreScale = 0x100;
    static constexpr std::uint32_t kIgnoreOrientation = 0x200;
    static constexpr std::uint32_t kOrientZPole = 0x400;  // keeps only its turn about the vertical
    static constexpr std::uint32_t kGameTime = 0x800;
    static constexpr std::uint32_t kRealTime = 0x1000;    // plays on while the game is paused
    static constexpr std::uint32_t kDetach = 0x2000;      // stays where it was first placed after starting
    static constexpr std::uint32_t kNotifies = 0x4000;  // sends a message, not done yet
    static constexpr std::uint32_t kClampScreenSize = 0x8000;
    static constexpr std::uint32_t kNoSmoothClamp = 0x10000;

    std::uint32_t flags = 0;
    std::uint16_t level = 0;  // the lowest Graphic Effects level that may play this record
    std::uint32_t stateBits = 0;  // every state bit its components test
    std::vector<Component> components;
};

// The old view is held and shows over the new one by the strength's curve.
struct CrossFade {
    Curve strength;
    float length = 0, delay = 0;  // seconds
    bool realTime = false;        // goes on while the game is paused

    float at(double seconds) const;
    bool over(double seconds) const { return seconds > static_cast<double>(delay) + static_cast<double>(length); }
};

// Three of the fades are left out right at the end, so the view cuts back to the player's.
bool crossFadeStarts(std::string_view name, float msLeft);

struct File {
    std::array<std::uint32_t, kBlockTypes> blockCounts{};  // every type's count, by type - 1
    std::vector<CameraBlock> cameras;
    std::vector<SequenceBlock> sequences;
    std::vector<ParticleBlock> particles;
    std::vector<MetaParticleBlock> metaParticles;
    std::vector<DecalBlock> decals;
    std::vector<ModelBlock> models;
    std::vector<ScreenBlock> screens;
    std::vector<SoundBlock> sounds;
    std::vector<WaterBlock> waters;
    std::vector<VisualEffect> effects;
    // Lower-case name -> effect indices. A name can have one record per level.
    std::unordered_map<std::string, std::vector<std::uint32_t>> names;

    // The visual effect with this name (the game ignores case) to play at `level`: the record with the
    // highest level not above it, and never one of level 0. Null when there is none.
    const VisualEffect* find(std::string_view name, std::uint16_t level = kHighestLevel) const;

    // The cross fade the effect of this name makes. Nullopt for other effects.
    std::optional<CrossFade> crossFade(std::string_view name) const;
    std::optional<CrossFade> crossFade(const VisualEffect& effect, const Component& part) const;

    std::vector<ScreenBlock> screenCovers(std::string_view name) const;

    // True when the file has this name at any level.
    bool knows(std::string_view name) const;
};

// Reads a whole effects file. Throws on a block version the game would not read, on counts the
// data can't hold and on strings longer than 64 KiB.
File parse(std::span<const std::uint8_t> data);

// Adds a file read later to `into`, as the game joins its products' files. A later record replaces an
// earlier one of the same name and level. Other levels of that name stay.
void merge(File& into, File&& later);

} // namespace ts2::effects
