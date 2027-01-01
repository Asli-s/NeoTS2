#include "formats/effects_names.hpp"
#include "formats/effects_script_blocks.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>

namespace ts2::effects::script {

namespace {

using Words = std::span<const std::string>;

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kTooShort = 1e-6f;
enum Terrain : std::size_t { kBounce, kRepelA, kRepelB, kScout, kVertical, kKillHeight, kDeath, kDeathByWater, kLowest, kHighest };

Vec3 plus(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 times(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
Vec3 minus(const Vec3& a, const Vec3& b) { return plus(a, times(b, -1)); }
float lengthOf(const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

Vec3 unit(const Vec3& v) {
    const float length = lengthOf(v);
    if (!(length > kTooShort)) {
        throw LineError("a direction is 0");
    }
    return times(v, 1 / length);
}

Vec3 unitOrSame(const Vec3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > kTooShort ? times(v, 1 / lengthOf(v)) : v; }

template <class T>
void addLimited(std::vector<T>& list, T item, std::size_t most, const char* what) {
    if (list.size() >= most) {
        throw LineError(std::string("too many ") + what);
    }
    list.push_back(std::move(item));
}

// Limits that guard against broken files. Every particle goes through each pull, collider and wave, and the
// game's own effects have a few of those at most.
constexpr std::size_t kMostPulls = 16, kMostScriptColliders = 16, kMostScriptWaves = 16, kMostScriptPoints = 512, kMostColours = 256;

// A share of 0 to 1 as a byte. Values outside it wrap around as in the original.
std::uint8_t shareByte(float value) {
    constexpr float kMost = 1e6f;
    const auto r = static_cast<std::int32_t>(std::nearbyint(std::clamp(value, -kMost, kMost) * 256));
    return static_cast<std::uint8_t>((r - (r >> 8)) & 0xFF);
}

template <class Block>
void life(Block& block, Line& line) {
    const Words values = line.values(1, kAnyNumber);
    block.life = around(values);
    const Words preroll = line.option("preroll", 1, 1);
    block.prewarm = preroll.empty() ? number(values[0]) : number(preroll[0]);
}

template <class Block>
void setColours(Block& block, Line& line, float by) {
    const Words values = line.values(1, kMostColours);
    block.colours.clear();
    for (const std::string& value : values) {
        block.colours.push_back(times(colour(value), by));
    }
    if (const Words vary = line.option("vary", 1, 1); !vary.empty()) {
        block.colourVary = vec3(vary[0]);
        if (!std::all_of(block.colourVary.begin(), block.colourVary.end(), [](float v) { return v >= 0 && v <= 1; })) {
            throw LineError("-vary is out of range");
        }
    }
}

void varied(Curve& curveOut, float& vary, Line& line, float by = 1) {
    curveOut = curve(line);
    if (by != 1) {
        scale(curveOut, by);
    }
    if (const Words values = line.option("vary", 1, 1); !values.empty()) {
        vary = number(values[0], 0, 1);
    }
}

// The words both kinds of particles share. `colour255` and `alpha255` are in 255ths, but their -vary isn't.
template <class Block>
bool sharedLook(Block& block, Line& line) {
    const std::string& word = line.command();
    if (word == "life") {
        life(block, line);
    } else if (word == "color" || word == "colour") {
        setColours(block, line, 1);
    } else if (word == "color255" || word == "colour255") {
        setColours(block, line, 1.0f / 255);
    } else if (word == "alpha") {
        varied(block.alpha, block.alphaVary, line);
    } else if (word == "alpha255") {
        varied(block.alpha, block.alphaVary, line, 1.0f / 255);
    } else if (word == "size") {
        varied(block.size, block.sizeVary, line);
    } else {
        return false;
    }
    return true;
}

template <class Block>
void emitMotion(Block& block, Line& line) {
    (void)line.values(0, 0);
    if (const Words speed = line.option("speed", 1, kAnyNumber); !speed.empty()) {
        block.speed = around(speed);
    }
    if (const Words dir = line.option("dir", 1, 2); !dir.empty()) {
        const Vec3 way = unitOrSame(vec3(dir[0]));
        Vec3 spread{};
        if (dir.size() > 1) {
            // Told apart by blanks, so "(1,1,0.2)" without any is not a list to the game and fails.
            const std::size_t words = wordCount(dir[1]);
            if (words == 1) {
                spread.fill(number(dir[1]));
            } else if (words == 3) {
                spread = vec3(dir[1]);
            } else {
                throw LineError("-dir needs one number or three as its spread");
            }
        }
        block.directionLow = minus(way, spread);
        block.directionHigh = plus(way, spread);
    }
    if (line.flag("base")) {
        block.flags |= Block::kHeadStart;
    }
}

// Sets the box particles start in. The first shape in this order counts. Returns false when the line has none.
template <class Block>
bool sourceShape(Block& block, Line& line) {
    Words v;
    Vec3 half{};
    if (line.flag("point")) {
    } else if (line.has("square", 1, 1, v)) {
        half = {number(v[0]), number(v[0]), 0};
    } else if (line.has("quad", 1, 1, v)) {
        const auto sides = vec2(v[0]);
        half = {sides[0], sides[1], 0};
    } else if (line.has("cube", 1, 1, v)) {
        half.fill(number(v[0]));
    } else if (line.has("box", 1, 1, v)) {
        half = vec3(v[0]);
    } else if (line.has("circle", 1, 1, v)) {
        half = {number(v[0]), number(v[0]), 0};
        block.flags |= Block::kBall;
    } else if (line.has("sphere", 1, 1, v)) {
        half.fill(number(v[0]));
        block.flags |= Block::kBall;
    } else if (line.has("ellipse", 1, 1, v) || line.has("ellipsoid", 1, 1, v)) {
        half = vec3(v[0]);
        block.flags |= Block::kBall;
    } else if (line.has("ring", 2, 2, v)) {
        half = {number(v[0]), number(v[0]), 0};
        block.ring = number(v[1], 0, 1);
    } else if (line.has("torus", 2, 2, v)) {
        half = vec3(v[0]);
        block.ring = number(v[1], 0, 1);
    } else {
        return false;
    }
    block.spawnLow = times(half, -1);
    block.spawnHigh = half;
    return true;
}

template <class Block>
void moveSource(Block& block, Line& line) {
    if (const Words offset = line.option("offset", 1, 1); !offset.empty()) {
        const Vec3 by = vec3(offset[0]);
        block.spawnLow = plus(block.spawnLow, by);
        block.spawnHigh = plus(block.spawnHigh, by);
    }
}

template <class Block>
void pullsAndBlast(Block& block, Line& line, float& drag) {
    if (const Words bomb = line.option("bomb", 1, 2); !bomb.empty()) {
        block.blast = number(bomb[0]);
        block.blastCentre = bomb.size() > 1 ? vec3(bomb[1]) : Vec3{};
    }
    if (const Words values = line.option("drag", 1, 1); !values.empty()) {
        drag = number(values[0]);
    }
    if (const Words pull = line.option("attractor", 3, kAnyNumber); !pull.empty()) {
        Attractor a;
        a.type = 1;
        a.point = vec3(pull[0]);
        a.range = number(pull[1]);
        a.strength = samples(pull.subspan(2));
        addLimited(block.attractors, std::move(a), kMostPulls, "attractors");
        block.flags |= Block::kAttractor;
    }
}

template <class Block>
void attractor(Block& block, Line& line) {
    const Words values = line.values(2, kAnyNumber);
    Attractor a;
    a.range = number(values[0]);
    a.strength = samples(values.subspan(1));
    Words v;
    if (line.has("local", 1, 1, v) || line.has("point", 1, 1, v)) {
        a.type = 1;
        a.point = vec3(v[0]);
    } else if (line.has("line", 2, 2, v)) {
        a.type = 2;
        a.point = vec3(v[0]);
        a.direction = unit(vec3(v[1]));
    } else if (line.has("plane", 3, 3, v)) {
        a.type = 3;
        a.point = vec3(v[0]);
        const Vec3 x = vec3(v[1]), y = vec3(v[2]);
        a.direction = unit({x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]});
    } else if (line.has("sphere", 2, 2, v)) {
        a.type = 4;
        a.point = vec3(v[0]);
        a.direction = {number(v[1]), 0, 0};
    }
    if (line.has("death", 0, 1, v)) {
        a.killRadius = v.empty() ? 0.1f : number(v[0]);
    }
    block.flags |= Block::kAttractor;
    // One without a shape pulls only when told to, which isn't done yet.
    if (a.type != 0) {
        addLimited(block.attractors, std::move(a), kMostPulls, "attractors");
    }
}

template <class Block>
void repelOption(Block& block, Line& line) {
    if (const Words repel = line.option("terrainRepel", 2, 5); !repel.empty()) {
        for (std::size_t i = 0; i < repel.size(); ++i) {
            block.terrain[kRepelA + i] = number(repel[i]);
        }
        block.flags |= Block::kAvoidsGround;
    }
}

template <class Block>
void terrainRepel(Block& block, Line& line) {
    const Words values = line.values(2, 2);
    block.terrain[kRepelA] = number(values[0]);
    block.terrain[kRepelB] = number(values[1]);
    const auto set = [&](const char* name, std::size_t place) {
        if (const Words v = line.option(name, 1, 1); !v.empty()) {
            block.terrain[place] = number(v[0]);
        }
    };
    set("scout", kScout);
    set("vertical", kVertical);
    set("killHeight", kKillHeight);
    block.flags |= Block::kAvoidsGround;
}

void wiggles(std::vector<Wave>& waves, Line& line) {
    if (const Words v = line.option("wiggle", 4, 4); !v.empty()) {
        const float angle = number(v[3], 0, 1) * kTurn, reach = number(v[2]);
        addLimited(waves, {number(v[1]), {0, 0, number(v[0])}, {std::cos(angle) * reach, -std::sin(angle) * reach, 0}}, kMostScriptWaves, "wiggles");
    }
    if (const Words v = line.option("wiggleDir", 2, 3); !v.empty()) {
        addLimited(waves, {number(v[0]), v.size() > 2 ? vec3(v[2]) : Vec3{}, vec3(v[1])}, kMostScriptWaves, "wiggles");
    }
}

void blooms(std::array<std::uint8_t, 4>& edge, Line& line, float acrossBy) {
    if (const Words v = line.option("bloomAlpha", 2, 2); !v.empty()) {
        edge[1] = shareByte(number(v[0]));
        edge[0] = shareByte(number(v[1]) * acrossBy);
    }
    if (const Words v = line.option("bloomSize", 2, 2); !v.empty()) {
        edge[3] = shareByte(number(v[0]));
        edge[2] = shareByte(number(v[1]) * acrossBy);
    }
}

// A side of a -rect, turned about z, then y, then z again by these parts of a full turn.
Vec3 turnedSide(Vec3 v, float first, float second, float third) {
    const auto aboutZ = [&](float turn) {
        const float c = std::cos(turn * kTurn), s = std::sin(turn * kTurn);
        v = {v[0] * c - v[1] * s, v[0] * s + v[1] * c, v[2]};
    };
    aboutZ(first);
    const float c = std::cos(second * kTurn), s = std::sin(second * kTurn);
    v = {v[0] * c + v[2] * s, v[1], v[2] * c - v[0] * s};
    aboutZ(third);
    return v;
}

// Adds what particles bounce off. A plane without a place is left out, as the original never gives it one.
void collider(std::vector<Collider>& colliders, Line& line, std::string_view name, float radius, Words corners) {
    if (line.flag("reset")) {
        colliders.clear();
    }
    Collider c;
    c.bounce = c.slide = 1;
    c.radius = radius;
    bool placed = false;
    Words v;
    if (line.has("bounce", 1, 2, v)) {
        c.bounce = number(v[0]);
        c.slide = v.size() > 1 ? number(v[1]) : c.slide;
    }
    const auto set = [&](const char* option, float& value) {
        if (line.has(option, 1, 1, v)) {
            value = number(v[0]);
        }
    };
    set("slide", c.slide);
    set("absorb", c.stop);
    set("radius", c.radius);
    set("death", c.deathChance);
    if (line.has("collideEffect", 1, 1, v)) {
        c.bounceEffect = v[0];
    }
    if (line.has("deathEffect", 1, 1, v)) {
        c.deathEffect = v[0];
    }
    (void)line.flag("debug");
    if (line.has("basis", 3, 3, v)) {
        c.point = vec3(v[0]);
        c.edgeA = vec3(v[1]);
        c.edgeB = vec3(v[2]);
        placed = true;
    }
    if (line.has("rect", 3, 6, v)) {
        const auto turn = [&](std::size_t i) { return v.size() > i ? number(v[i]) : 0.0f; };
        const float z = turn(3), y = turn(4), first = turn(5);
        c.edgeA = turnedSide({number(v[1]), 0, 0}, first, y, z);
        c.edgeB = turnedSide({0, number(v[2]), 0}, first, y, z);
        c.point = minus(vec3(v[0]), times(plus(c.edgeA, c.edgeB), 0.5f));
        placed = true;
    }
    if (!corners.empty()) {
        c.point = vec3(corners[0]);
        c.edgeA = vec3(corners[1]);
        c.edgeB = vec3(corners[2]);
        placed = true;
    }
    const auto kind = colliderNamed(name);
    if (!kind || (*kind == Collider::Kind::Plane && !placed)) {
        return;
    }
    c.kind = *kind;
    if (c.kind != Collider::Kind::Plane) {
        c.point = c.edgeA = c.edgeB = {};
    }
    addLimited(colliders, std::move(c), kMostScriptColliders, "colliders");
}

std::uint16_t cycles(std::string_view word) {
    return static_cast<std::uint16_t>(std::clamp<std::int32_t>(whole(word), 0, std::numeric_limits<std::uint16_t>::max()));
}

template <class Block>
void delays(Block& block, Line& line) {
    if (const Words v = line.option("delay", 1, 2); !v.empty()) {
        block.delay = pair(v);
    }
    if (const Words v = line.option("trigger", 1, 2); !v.empty()) {
        block.gap = pair(v);
    }
}

std::vector<PathPoint> points(PathLines path) {
    const std::size_t n = path.places.size();
    const auto fits = [&](std::size_t size) { return size <= 1 || size == n; };
    if (n < 2 || !fits(path.velocities.size()) || !fits(path.speeds.size()) || !fits(path.times.size())) {
        throw LineError("the path's lines don't match up");
    }
    if (path.times.empty() && path.speeds.empty()) {
        throw LineError("the path needs a time or a speed");
    }
    std::vector<float> lengths(n, 0);
    for (std::size_t i = 1; i < n; ++i) {
        lengths[i] = lengths[i - 1] + lengthOf(minus(path.places[i], path.places[i - 1]));
    }
    const float whole = lengths.back();
    if (path.times.empty() && path.speeds.size() > 1) {
        path.times.assign(n, 0);
        for (std::size_t i = 1; i < n; ++i) {
            const float mean = (path.speeds[i - 1] + path.speeds[i]) / 2;
            path.times[i] = path.times[i - 1] + (mean > 0 ? (lengths[i] - lengths[i - 1]) / mean : 0);
        }
    } else if (path.times.empty()) {
        path.times = {whole / path.speeds[0]};
    }
    if (path.times.size() == 1) {
        const float time = path.times[0];
        path.times.assign(n, 0);
        for (std::size_t i = 1; i < n; ++i) {
            path.times[i] = time * lengths[i] / whole;
        }
    }
    if (path.speeds.empty() && path.velocities.empty()) {
        path.speeds = {path.times.back() > 0 ? whole / path.times.back() : 0};
    }
    std::vector<PathPoint> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i].position = path.places[i];
        out[i].time = path.times[i];
        if (!path.velocities.empty()) {
            out[i].velocity = path.velocities[path.velocities.size() > 1 ? i : 0];
        } else if (const Vec3 way = minus(path.places[std::min(i + 1, n - 1)], path.places[i == 0 ? 0 : i - 1]); lengthOf(way) > kTooShort) {
            out[i].velocity = times(way, path.speeds[path.speeds.size() > 1 ? i : 0] / lengthOf(way));
        }
        if (!std::isfinite(out[i].time) || !std::isfinite(lengthOf(out[i].velocity))) {
            throw LineError("the path has no length or no speed");
        }
    }
    return out;
}

void rate(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    const std::string& word = line.command();
    constexpr float kUsualCount = 30;
    if (word == "rate") {
        block.count = curve(line, kUsualCount);
    } else {
        const Words values = line.values(0, kAnyNumber);
        block.count = constant(values.empty() ? kUsualCount : number(values[0]));
        block.flags |= word == "inject" ? Block::kBursts : Block::kHoldCount;
    }
    Words v;
    if (line.has("loop", 1, 2, v)) {
        block.interval = number(v[0]);
        block.burstLimit = v.size() > 1 ? cycles(v[1]) : std::uint16_t{0};
    } else if (line.has("single", 0, 1, v)) {
        block.interval = v.empty() ? 1 : number(v[0]);
        block.burstLimit = 1;
    } else if (line.has("sustain", 1, 2, v)) {
        block.interval = number(v[0]);
        block.burstLimit = v.size() > 1 ? cycles(v[1]) : std::uint16_t{1};
        block.flags |= Block::kSustain;
    }
    block.flags |= line.flag("sizeScale") ? Block::kScaleWithSize : 0;
    block.flags |= line.flag("areaScale") ? Block::kScaleWithArea : 0;
    block.flags |= line.flag("volumeScale") ? Block::kScaleWithVolume : 0;
    block.flags |= line.flag("cycleKill") ? Block::kCycleKill : 0;
    if (line.has("speedScale", 1, 1, v)) {
        block.speedScale = number(v[0]);
    }
    delays(block, line);
}

void emit(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    emitMotion(block, line);
    block.flags |= line.flag("radial") ? Block::kDirectionIsSpawn : 0;
    block.flags |= line.flag("scaleExisting") ? Block::kScaleExisting : 0;
    if (std::abs(block.speed[0]) < kTooShort && std::abs(block.speed[1]) < kTooShort) {
        block.flags |= Block::kNoSpeed;
    }
}

void source(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    (void)line.values(0, 0);
    block.flags &= ~Block::kBall;
    if (!sourceShape(block, line)) {
        throw LineError("source needs a shape");
    }
    moveSource(block, line);
    Words v;
    if (line.has("constrain", 1, 1, v)) {
        block.pin = pinNamed(v[0]);
    }
    if (line.has("constrainOffset", 1, 1, v)) {
        block.pinOffset = vec3(v[0]);
    }
    block.flags |= line.flag("scaleParticles") ? Block::kScaleParticles : 0;
    block.flags |= line.flag("resetIncoming") ? Block::kRestartsPassedOn : 0;
    // No use of these limits in the game is known.
    for (const char* height : {"aboveHeight", "belowHeight"}) {
        if (line.has(height, 1, 1, v)) {
            (void)number(v[0]);
        }
    }
    if (line.has("heightRange", 2, 2, v)) {
        (void)pair(v);
    }
}

void rotate(ParticleBlock& block, Line& line) {
    if (block.rotationAxes > 1) {
        throw LineError("a particle has two rotations at most");
    }
    const bool second = block.rotationAxes == 1;
    (second ? block.secondRotation : block.rotation) = curve(line);
    auto& range = second ? block.secondScale : block.rotationScale;
    Words v;
    if (line.has("vary", 1, 1, v)) {
        const float vary = number(v[0], 0, 1);
        range = vary > 0 ? std::array<float, 2>{-vary, vary} : std::array<float, 2>{1, 1};
    }
    if (line.has("multVaryRange", 2, 2, v)) {
        range = pair(v);
    }
    if (line.has("offset", 1, 1, v)) {
        (second ? block.secondOffset : block.rotationOffset) = number(v[0]);
    }
    if (line.has("axis", 1, 1, v)) {
        if (!(block.flags & ParticleBlock::kModel)) {
            throw LineError("only a shape can rotate about an -axis");
        }
        (second ? block.secondAxis : block.rotationAxis) = vec3(v[0]);
        ++block.rotationAxes;
    }
    if (line.has("pivot", 1, kMostColours, v)) {
        block.pivots.clear();
        for (const std::string& value : v) {
            block.pivots.push_back(vec3(value));
        }
    }
    if (line.has("pivotVary", 1, 1, v)) {
        block.pivotVary = vec3(v[0]);
    }
}

void screwOption(ParticleBlock& block, Line& line) {
    if (const Words v = line.option("screw", 1, 1); !v.empty()) {
        block.screw = number(v[0]) * 0.02f;
    }
}

void spiral(ParticleBlock::Spiral& out, Line& line) {
    using BySpeed = ParticleBlock::Spiral::BySpeed;
    static constexpr Choice kBySpeed[] = {{"absolute", 0}, {"proportional", 1}, {"invProportional", 2}};
    Words v;
    const auto bySpeed = [&](const char* name, BySpeed& value) {
        if (line.has(name, 1, 1, v)) {
            value = static_cast<BySpeed>(choice(v[0], kBySpeed));
        }
    };
    if (line.has("screwRadius", 1, kAnyNumber, v)) {
        out.radius = samples(v);
    }
    bySpeed("screwRadiusToSpeed", out.radiusBySpeed);
    if (line.has("screwRadiusVary", 1, 1, v)) {
        out.radiusVary = number(v[0], 0, 1);
    }
    if (line.has("screwRadiusMax", 1, 1, v)) {
        const float most = number(v[0]);
        out.mostRadius = most < 0 ? 100 : most;
    }
    if (line.has("screwAngle", 1, kAnyNumber, v)) {
        out.turn = samples(v);
    }
    bySpeed("screwAngleToSpeed", out.turnBySpeed);
    if (line.has("screwAngleVary", 1, 1, v)) {
        out.turnVary = number(v[0], 0, 1);
    }
}

void force(ParticleBlock& block, Line& line) {
    (void)line.values(0, 0);
    if (line.flag("reset")) {
        block.gravity = {};
    }
    Words v;
    if (line.has("gravity", 1, 1, v)) {
        block.gravity[2] -= number(v[0]);
    }
    if (line.has("wind", 1, 2, v)) {
        block.gravity = plus(block.gravity, times(vec3(v[0]), v.size() > 1 ? number(v[1]) : 1));
    }
    if (line.has("globalWind", 1, 1, v)) {
        block.windShare = number(v[0]);
    }
    screwOption(block, line);
    spiral(block.spiral, line);
    pullsAndBlast(block, line, block.drag);
    if (line.has("presetAttractor", 2, kAnyNumber, v)) {
        (void)samples(v);
        block.flags |= ParticleBlock::kAttractor;
    }
    repelOption(block, line);
}

void warp(ParticleBlock& block, Line& line) {
    (void)line.values(0, 0);
    screwOption(block, line);
    spiral(block.spiral, line);
    wiggles(block.waves, line);
    constexpr float kAcross = 1.0f / 16;
    if (const Words v = line.option("screenBloom", 2, 2); !v.empty()) {
        block.screenEdge[1] = block.screenEdge[3] = shareByte(number(v[0]));
        block.screenEdge[0] = block.screenEdge[2] = shareByte(number(v[1]) * kAcross);
    }
    blooms(block.screenEdge, line, kAcross);
}

void randomWalk(ParticleBlock& block, Line& line) {
    (void)line.values(0, 0);
    block.flags |= ParticleBlock::kRandomWalk;
    Words v;
    if (line.has("delay", 1, 2, v)) {
        block.walk.retime = around(v);
    }
    if (line.has("strength", 1, 2, v)) {
        block.walk.speed = around(v);
    }
    if (line.has("turn", 1, 2, v)) {
        block.walk.turn = number(v[0], 0, 1);
        block.walk.leastTurn = v.size() > 1 ? number(v[1], 0, 1) : 0;
    }
}

void frames(ParticleBlock& block, Line& line) {
    (void)line.values(0, 0);
    Words v;
    if (line.has("speed", 1, 1, v)) {
        block.framesPerSecond = number(v[0]);
    }
    if (line.has("count", 1, 1, v)) {
        block.frameCycle = static_cast<std::uint8_t>(whole(v[0]));
    }
    if (line.has("start", 1, 1, v)) {
        block.firstFrame = static_cast<std::uint8_t>(whole(v[0]));
    }
}

std::uint8_t tiles(std::string_view word) {
    const std::int32_t count = whole(word);
    if (count < 1 || count > 128 || (count & (count - 1)) != 0) {
        throw LineError("-tile needs 1, 2, 4, 8 or so on up to 128");
    }
    return static_cast<std::uint8_t>(count);
}

void texture(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    if (block.flags & (Block::kModel | Block::kMaterial)) {
        throw LineError("a shape or a material has no texture of its own");
    }
    const Words name = line.values(block.texture.empty() ? 1 : 0, 1);
    if (!name.empty()) {
        block.texture = name[0];
    }
    block.flags &= ~(Block::kAcceptsPicture | Block::kAcceptsComposite);
    Words v;
    if (line.has("tile", 1, 2, v)) {
        block.atlasColumns = tiles(v[0]);
        block.atlasRows = v.size() > 1 ? tiles(v[1]) : std::uint8_t{1};
    }
    if (line.has("draw", 1, 1, v)) {
        static constexpr Choice kDraws[] = {{"decal", Block::Decal},
                                            {"decalInvertDepth", Block::DecalInvertDepth},
                                            {"decalIgnoreDepth", Block::DecalIgnoreDepth},
                                            {"depthDecal", Block::DepthDecal},
                                            {"depthDecalMasked", Block::DepthDecal},
                                            {"additive", Block::Additive},
                                            {"additiveInvertDepth", Block::AdditiveInvertDepth},
                                            {"additiveIgnoreDepth", Block::AdditiveIgnoreDepth},
                                            {"modulate", Block::Modulate}};
        block.blend = choice(v[0], kDraws);
    }
    if (line.has("layer", 1, 1, v)) {
        block.layer = static_cast<float>(whole(v[0]));
    }
    if (line.has("directLayer", 1, 1, v)) {
        block.layer = static_cast<float>(whole(v[0]));
        block.flags |= Block::kDirectLayer;
    }
    block.flags |= line.flag("acceptOverride") ? Block::kAcceptsPicture : 0;
    block.flags |= line.flag("acceptComposite") ? Block::kAcceptsComposite : 0;
    block.flags |= line.flag("light") ? Block::kLit : 0;
}

void shapeOrMaterial(ParticleBlock& block, Line& line, bool shape) {
    using Block = ParticleBlock;
    if (block.flags & (shape ? Block::kMaterial : Block::kModel)) {
        throw LineError("a particle can't have both a shape and a material");
    }
    block.texture = line.onlyValue();
    block.flags |= shape ? Block::kModel : Block::kMaterial;
    block.flags |= line.flag("light") ? Block::kLit : 0;
}

void terrainCollide(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    (void)line.values(0, 0);
    block.flags |= Block::kMeetsGround;
    Words v;
    if (line.has("bounce", 1, 1, v)) {
        block.terrain[kBounce] = number(v[0]);
    }
    block.flags |= line.flag("sticky") ? Block::kLiesOnGround : 0;
    block.flags |= line.flag("killOutsideTerrain") ? Block::kDiesOffTerrain : 0;
    if (line.has("death", 1, 1, v)) {
        block.terrain[kDeath] = number(v[0], 0, 1);
    }
    // No use of these in the game is known.
    (void)line.flag("pinToTerrain");
    if (line.has("deathByWater", 1, 1, v)) {
        (void)number(v[0], 0, 1);
    }
    if (line.has("limitHeight", 1, 1, v)) {
        (void)number(v[0]);
    }
}

void metaRate(MetaParticleBlock& block, Line& line) {
    using Block = MetaParticleBlock;
    const std::string& word = line.command();
    if (word == "rate") {
        constexpr float kUsualCount = 30;
        block.count = curve(line, kUsualCount);
    } else {
        block.count = constant(number(line.onlyValue()));
        block.flags |= word == "inject" ? Block::kBursts : Block::kHoldCount;
    }
    Words v;
    if (word == "maintain") {
        if (line.has("delay", 1, 2, v)) {
            block.delay = pair(v);
        }
        return;
    }
    if (line.has("loop", 1, 2, v)) {
        block.interval = number(v[0]);
        block.burstLimit = v.size() > 1 ? cycles(v[1]) : block.burstLimit;
    }
    if (line.has("single", 0, 1, v)) {
        block.interval = v.empty() ? 0.001f : number(v[0]);
        block.burstLimit = 1;
    }
    block.flags |= line.flag("sustain") ? Block::kSustain : 0;
    block.flags |= line.flag("sizeScale") ? Block::kScaleWithSize : 0;
    block.flags |= line.flag("areaScale") ? Block::kScaleWithArea : 0;
    block.flags |= line.flag("volumeScale") ? Block::kScaleWithVolume : 0;
    delays(block, line);
}

void metaSource(MetaParticleBlock& block, Line& line) {
    using Block = MetaParticleBlock;
    (void)line.values(0, 0);
    block.flags &= ~Block::kBall;
    Words v;
    if (!sourceShape(block, line)) {
        const bool terrain = line.has("terrain", 0, 2, v), windy = !terrain && line.has("terrainWindySide", 0, 2, v);
        if (!terrain && !windy) {
            throw LineError("source needs a shape");
        }
        const auto heights = v.empty() ? std::array<float, 2>{} : pair(v);
        block.spawnLow = {0, 0, heights[0]};
        block.spawnHigh = {0, 0, heights[1]};
        block.flags |= Block::kStartsOnTerrain | (windy ? Block::kStartsOnWindySide : 0);
    }
    moveSource(block, line);
    block.flags |= line.flag("scaleParticles") ? Block::kScaleParticles : 0;
    block.flags |= line.flag("pinToTerrain") ? Block::kStartPinnedToTerrain : 0;
    block.flags |= line.flag("pinToWater") ? Block::kStartPinnedToWater : 0;
    const auto limit = [&](std::size_t place, float value) {
        block.terrain[place] = value;
        block.flags |= Block::kStartHeights;
    };
    if (line.flag("terrainOnly")) {
        limit(kLowest, 0);
    }
    if (line.flag("waterOnly")) {
        limit(kHighest, 0);
    }
    if (line.has("belowHeight", 1, 1, v)) {
        limit(kHighest, number(v[0]));
    }
    if (line.has("aboveHeight", 1, 1, v)) {
        limit(kLowest, number(v[0]));
    }
    if (line.has("heightRange", 2, 2, v)) {
        limit(kLowest, number(v[0]));
        limit(kHighest, number(v[1]));
    }
    block.flags |= line.flag("killOutsideTerrain") ? Block::kDiesOffTerrain : 0;
    block.flags |= line.flag("resetIncoming") ? Block::kRestartsPassedOn : 0;
}

// Adds a point to the path from a place and a speed or velocity. The direction of a relative place is taken before the
// place is moved, as in the original.
void tractor(MetaParticles& meta, Words v, bool relative) {
    MetaParticleBlock& block = meta.block;
    PathPoint point;
    point.position = vec3(v[0]);
    if (wordCount(v[1]) == 1) {
        const Vec3 before = block.path.empty() ? times(plus(block.spawnLow, block.spawnHigh), 0.5f) : block.path.back().position;
        const Vec3 way = minus(point.position, before);
        const float length = lengthOf(way);
        point.velocity = length > 0 ? times(way, number(v[1]) / meta.tractorScale / length) : way;
    } else {
        point.velocity = times(vec3(v[1]), 1 / meta.tractorScale);
    }
    if (relative && !block.path.empty()) {
        point.position = plus(point.position, block.path.back().position);
    }
    if (v.size() > 2) {
        meta.tractorTime += number(v[2]) * meta.tractorScale;
        point.time = meta.tractorTime;
    }
    addLimited(block.path, point, kMostScriptPoints, "points");
    block.flags |= MetaParticleBlock::kPulledAlongPath;
}

void metaForce(MetaParticles& meta, Line& line) {
    using Block = MetaParticleBlock;
    Block& block = meta.block;
    (void)line.values(0, 0);
    if (line.flag("reset")) {
        block.gravity = {};
        block.path.clear();
    }
    Words v;
    if (line.has("gravity", 1, 1, v)) {
        block.gravity[2] -= number(v[0]);
    }
    if (line.has("wind", 1, 2, v)) {
        block.gravity = plus(block.gravity, times(unitOrSame(vec3(v[0])), v.size() > 1 ? number(v[1]) : 1));
    }
    if (line.has("globalWind", 1, 1, v)) {
        block.windShare = number(v[0]);
    }
    pullsAndBlast(block, line, block.damping);
    if (line.has("tractorRel", 2, 3, v)) {
        tractor(meta, v, true);
    } else if (line.has("tractor", 2, 3, v)) {
        tractor(meta, v, false);
    }
    if (line.has("tractorResetSpeed", 1, 1, v)) {
        block.pathSpeed = number(v[0]);
    }
    if (line.has("tractorTimeScale", 1, 1, v)) {
        const float by = number(v[0]);
        if (by == 0) {
            throw LineError("-tractorTimeScale can't be 0");
        }
        meta.tractorScale = by;
        meta.tractorTime *= by;
        block.life = {block.life[0] * by, block.life[1] * by};
        for (PathPoint& point : block.path) {
            point.time *= by;
            point.velocity = times(point.velocity, 1 / by);
        }
    }
    block.flags |= line.flag("path") ? Block::kFollowsPath : 0;
    repelOption(block, line);
}

void metaTerrainCollide(MetaParticleBlock& block, Line& line) {
    using Block = MetaParticleBlock;
    (void)line.values(0, 0);
    block.flags |= Block::kMeetsGround;
    Words v;
    if (line.has("bounce", 1, 1, v)) {
        block.terrain[kBounce] = number(v[0]);
    }
    block.flags |= line.flag("pinToTerrain") ? Block::kPinnedToTerrain : 0;
    block.flags |= line.flag("sticky") ? Block::kLiesOnGround : 0;
    block.flags |= line.flag("killOutsideTerrain") ? Block::kDiesOffTerrain : 0;
    if (line.has("death", 1, 1, v)) {
        block.terrain[kDeath] = number(v[0], 0, 1);
    }
    if (line.has("deathByWater", 1, 1, v)) {
        block.terrain[kDeathByWater] = number(v[0], 0, 1);
    }
    // Keeping the particles under a height isn't done yet.
    if (line.has("limitHeight", 1, 1, v)) {
        (void)number(v[0]);
    }
}

void metaWalk(MetaParticles& meta, Line& line) {
    using Block = MetaParticleBlock;
    (void)line.values(0, 0);
    // BUGFIX: the original writes a third one over other settings.
    if (meta.walks >= meta.block.wander.size()) {
        throw LineError("there can be two randomWalk lines at most");
    }
    Block::Wander& walk = meta.block.wander[meta.walks++];
    meta.block.flags |= line.flag("sync") ? Block::kWanderAll : Block::kWanderEach;
    Words v;
    if (line.has("delay", 1, 2, v)) {
        walk.retime = around(v);
    }
    if (line.has("strength", 1, 2, v)) {
        walk.speed = around(v);
    }
    if (line.has("turn", 1, 2, v)) {
        walk.turn = number(v[0], 0, 1);
        walk.leastTurn = v.size() > 1 ? number(v[1], 0, 1) : 0;
    }
    const bool mixed = line.has("mix", 1, 1, v);
    if (mixed) {
        walk.upward = number(v[0], 0, 1);
    }
    // The direction it prefers isn't used yet. BUGFIX: the original crashes on it without -mix.
    if (line.flag("preferDir") && !mixed) {
        throw LineError("-preferDir needs -mix");
    }
    meta.block.flags |= line.flag("wait") ? Block::kWanderAtOnce : 0;
}

void metaAlign(MetaParticleBlock& block, Line& line) {
    static constexpr Choice kWays[] = {{"default", 0}, {"camera", 0}, {"ground", 1}, {"dirX", 2}, {"dirY", 3}, {"dirZ", 4}};
    block.alignment = choice(line.onlyValue(), kWays);
    Words v;
    if (line.has("damp", 1, 1, v)) {
        block.alignSmoothing = number(v[0]);
    }
    if (line.has("bank", 2, 2, v) || line.has("windBank", 2, 2, v)) {
        (void)pair(v);
    }
}

} // namespace

bool pathWord(PathLines& path, Line& line) {
    const std::string& word = line.command();
    const auto add = [&](auto& list, auto value) { addLimited(list, value, kMostScriptPoints, "points"); };
    if (word == "p" || word == "position") {
        add(path.places, vec3(line.onlyValue()));
    } else if (word == "dp" || word == "deltaPosition") {
        add(path.places, plus(path.places.empty() ? Vec3{} : path.places.back(), vec3(line.onlyValue())));
    } else if (word == "v" || word == "velocity") {
        add(path.velocities, vec3(line.onlyValue()));
    } else if (word == "s" || word == "speed") {
        add(path.speeds, number(line.onlyValue()));
    } else if (word == "t" || word == "time") {
        const float time = number(line.onlyValue());
        if (!path.times.empty() && time < path.times.back()) {
            throw LineError("a path's times can't go back");
        }
        add(path.times, time);
    } else if (word == "dt" || word == "deltaTime") {
        const float step = number(line.onlyValue());
        if (!(step > 0)) {
            throw LineError("a path's next time must be later");
        }
        if (path.times.empty()) {
            add(path.times, 0.0f);
        }
        add(path.times, path.times.back() + step);
    } else {
        return false;
    }
    if (!path.velocities.empty() && !path.speeds.empty()) {
        throw LineError("a path can't have both speeds and velocities");
    }
    return true;
}

ParticleBlock defaultParticles() {
    ParticleBlock b;
    b.life = {-1, -1};
    b.delay = b.gap = {-1, -1};
    b.directionLow = b.directionHigh = {0, 0, 1};
    b.spawnLow = {-1, -1, -1};
    b.spawnHigh = {1, 1, 1};
    b.count = constant(30);
    b.interval = 1;
    b.size = b.aspect = b.alpha = constant(1);
    b.rotation = b.secondRotation = constant(0);
    b.rotationAxis = b.secondAxis = {};
    b.rotationAxes = 0;
    b.pivots = {{}};
    b.colours = {{1, 1, 1}};
    b.framesPerSecond = 1;
    b.screenEdge = {0, 255, 0, 255};
    b.terrain = {1, 0, 0, 0, 0, -1e9f, 0};
    b.walk = {{5, 5}, {50, 50}, 0.1f, 0.2f};
    b.spiral.radius = b.spiral.turn = constant(0);
    b.spiral.mostRadius = 100;
    return b;
}

bool particleWord(ParticleBlock& block, Line& line) {
    if (sharedLook(block, line)) {
        return true;
    }
    const std::string& word = line.command();
    if (word == "aspect") {
        varied(block.aspect, block.aspectVary, line);
        block.flags |= ParticleBlock::kAspectAfterTurn;
    } else if (word == "rate" || word == "inject" || word == "maintain") {
        rate(block, line);
    } else if (word == "emit") {
        emit(block, line);
    } else if (word == "source") {
        source(block, line);
    } else if (word == "rotate") {
        rotate(block, line);
    } else if (word == "force") {
        force(block, line);
    } else if (word == "attractor") {
        attractor(block, line);
    } else if (word == "warp") {
        warp(block, line);
    } else if (word == "randomWalk") {
        randomWalk(block, line);
    } else if (word == "stretch") {
        block.stretch = number(line.onlyValue());
    } else if (word == "align") {
        static constexpr Choice kWays[] = {{"camera", 0}, {"ground", 1}, {"dirX", 2}, {"dirY", 3}, {"dirZ", 4}, {"source", 5}, {"zPole", 6}, {"horDirX", 7}, {"horDirY", 8}, {"horDirZ", 9}};
        block.alignment = choice(line.onlyValue(), kWays);
    } else if (word == "frames") {
        frames(block, line);
    } else if (word == "texture") {
        texture(block, line);
    } else if (word == "shape" || word == "material" || word == "billboardMaterial") {
        shapeOrMaterial(block, line, word == "shape");
    } else if (word == "deathEffect") {
        block.deathEffect = line.onlyValue();
    } else if (word == "collide") {
        collider(block.colliders, line, line.onlyValue(), 0, {});
        block.flags |= ParticleBlock::kCollidesByName;
    } else if (word == "collider-plane") {
        collider(block.colliders, line, "plane", 1, line.values(3, 3));
    } else if (word == "terrainCollide") {
        terrainCollide(block, line);
    } else if (word == "terrainRepel") {
        terrainRepel(block, line);
    } else {
        return false;
    }
    return true;
}

PathLines openPath(ParticleBlock& block, Line& line) {
    using Block = ParticleBlock;
    (void)line.values(0, 0);
    block.flags |= line.flag("tractor") ? Block::kPulledAlongPath : Block::kRigidPath;
    block.flags = line.flag("noSnap") ? block.flags & ~Block::kFromPathStart : block.flags | Block::kFromPathStart;
    block.extendsPathBefore = line.flag("preExtend");
    block.extendsPathAfter = line.flag("postExtend");
    return {};
}

void closePath(ParticleBlock& block, const PathLines& path) { block.path = points(path); }

void finish(ParticleBlock& block) {
    using Block = ParticleBlock;
    constexpr float kUsualLife = 2;
    if (block.life[1] < 0) {
        const float last = block.path.empty() ? 0 : block.path.back().time;
        block.life.fill(last > 0 ? last : kUsualLife);
    }
    constexpr std::uint64_t kMovedByOthers = Block::kAttractor | Block::kAvoidsGround | Block::kMeetsGround | Block::kCollides;
    if (!block.path.empty() && (block.flags & Block::kPulledAlongPath) && !(block.flags & kMovedByOthers) && block.drag == 0) {
        block.flags = (block.flags & ~Block::kPulledAlongPath) | Block::kRigidPath;
    }
}

MetaParticleBlock defaultMetaParticles() {
    MetaParticleBlock b;
    b.life = {-1, -1};
    b.delay = b.gap = {-1, -1};
    b.directionLow = b.directionHigh = {0, 0, 1};
    b.spawnLow = {-1, -1, -1};
    b.spawnHigh = {1, 1, 1};
    b.count = constant(30);
    b.interval = 1;
    b.size = b.alpha = constant(1);
    b.rotation = constant(0);
    b.colours = {{1, 1, 1}};
    b.screenEdge = {0, 255, 0, 255};
    b.terrain = {1, 0, 0, 0, 0, -1e9f, 0, 1, -10000, 10000};
    b.wander.fill({{5, 5}, {}, 0.25f, 0, 0});
    return b;
}

bool metaParticleWord(MetaParticles& meta, Line& line) {
    MetaParticleBlock& block = meta.block;
    if (sharedLook(block, line)) {
        return true;
    }
    const std::string& word = line.command();
    if (word == "aspect") {
        // The effects its particles play have no aspect.
        Curve aspect;
        float vary = 0;
        varied(aspect, vary, line);
    } else if (word == "rate" || word == "inject" || word == "maintain") {
        metaRate(block, line);
    } else if (word == "emit") {
        emitMotion(block, line);
    } else if (word == "source") {
        metaSource(block, line);
    } else if (word == "rotate") {
        varied(block.rotation, block.rotationVary, line);
        if (const Words v = line.option("offset", 1, 1); !v.empty()) {
            (void)number(v[0]);
        }
    } else if (word == "effect") {
        block.effect = line.onlyValue();
    } else if (word == "align") {
        metaAlign(block, line);
    } else if (word == "force") {
        metaForce(meta, line);
    } else if (word == "attractor") {
        attractor(block, line);
    } else if (word == "warp") {
        (void)line.values(0, 0);
        if (const Words v = line.option("screw", 1, 1); !v.empty()) {
            block.screw = number(v[0]);
        }
        wiggles(block.waves, line);
        blooms(block.screenEdge, line, 1);
    } else if (word == "randomWalk") {
        metaWalk(meta, line);
    } else if (word == "collide" && !line.values(0, 1).empty()) {
        collider(block.colliders, line, line.onlyValue(), 0, {});
        block.flags |= MetaParticleBlock::kCollides;
    } else if (word == "collide" || word == "terrainCollide") {
        metaTerrainCollide(block, line);
    } else if (word == "terrainRepel") {
        terrainRepel(block, line);
    } else {
        return false;
    }
    return true;
}

PathLines openPath(MetaParticles&, Line& line) {
    (void)line.values(0, 0);
    PathLines path;
    path.tractor = line.flag("tractor");
    return path;
}

void closePath(MetaParticles& meta, const PathLines& path) {
    meta.block.path = points(path);
    meta.block.flags |= MetaParticleBlock::kPulledAlongPath | (path.tractor ? 0 : MetaParticleBlock::kFollowsPath);
}

void finish(MetaParticles& meta) {
    constexpr float kUsualLife = 2;
    if (meta.block.life[1] < 0) {
        meta.block.life.fill(kUsualLife);
    }
}

} // namespace ts2::effects::script
