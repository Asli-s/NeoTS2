#include "formats/effects.hpp"

#include "formats/binary_reader.hpp"
#include "formats/effects_names.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <stdexcept>

namespace ts2::effects {

namespace {

// Longer than any name or texture in the game's files. The game sets no limit of its own.
constexpr std::uint32_t kLongestString = 64 * 1024;

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : r_(data) {}

    std::uint8_t u8() { return r_.u8(); }
    std::uint16_t u16() { return r_.u16(); }
    std::uint32_t u32() { return r_.u32(); }
    std::int32_t i32() { return r_.i32(); }
    float f32() { return r_.f32(); }
    void floats(std::size_t n) { r_.skip(4 * n); }
    std::size_t remaining() const { return r_.remaining(); }

    std::size_t count(std::size_t minBytes) { return r_.u32Count(minBytes); }

    std::string string() {
        const std::uint32_t length = u32();
        if (length > kLongestString) {
            throw std::runtime_error("effects: string too long");
        }
        return r_.text(length);
    }

    // The top byte says the form: 0 a list of samples, 0x81 a packed curve of at most four
    // values, anything else an empty curve with nothing more stored.
    Curve curve() {
        const std::uint32_t header = u32();
        const std::uint32_t n = header & 0xFFFFFF;
        Curve c;
        if ((header & 0xFF000000) == 0) {
            c.values.resize(r_.checkedCount(n, 4));
        } else if ((header & 0xFF000000) == 0x81000000) {
            c.packed = true;
            c.values.resize(std::min<std::uint32_t>(n, 4));
        }
        for (float& v : c.values) {
            v = f32();
        }
        // A packed curve always has its four values, those not stored being 0.
        if (c.packed) {
            c.values.resize(4);
        }
        return c;
    }

    void vectors() { floats(3 * count(12)); }  // a list of 3-float vectors
    std::vector<std::array<float, 3>> vectorList() {
        std::vector<std::array<float, 3>> out(count(12));
        for (auto& v : out) {
            v = {f32(), f32(), f32()};
        }
        return out;
    }

    std::uint64_t flags64() {
        const std::uint64_t high = u32();
        return high << 32 | u32();
    }

private:
    BinaryReader r_;
};

std::uint16_t version(Reader& r, std::uint16_t lowest, std::uint16_t highest) {
    const std::uint16_t v = r.u16();
    if (v < lowest || v > highest) {
        // The game reads nothing more of such a block, which leaves the rest of the file unreadable.
        throw std::runtime_error("effects: block version " + std::to_string(v));
    }
    return v;
}

std::array<float, 3> vec3(Reader& r) { return {r.f32(), r.f32(), r.f32()}; }

// Every particle walks its path's points and adds up its waves, so a broken file's are cut to these. The game's have at
// most 500 points and 4 waves.
constexpr std::size_t kMostPathPoints = 4096, kMostWaves = 64;

std::vector<PathPoint> pathPoints(Reader& r) {
    std::vector<PathPoint> out(r.count(28));
    for (PathPoint& point : out) {
        point.position = vec3(r);
        point.velocity = vec3(r);
        point.time = r.f32();
    }
    out.resize(std::min(out.size(), kMostPathPoints));
    return out;
}

std::vector<Wave> waves(Reader& r) {
    std::vector<Wave> out(r.count(28));
    for (Wave& wave : out) {
        wave.frequency = r.f32();
        wave.phase = vec3(r);
        wave.amplitude = vec3(r);
    }
    out.resize(std::min(out.size(), kMostWaves));
    return out;
}

// A collider that stops nothing isn't kept. Effects have a few at most, and every particle is tested against each.
std::vector<Collider> colliders(Reader& r) {
    constexpr std::size_t kMostColliders = 64;
    std::vector<Collider> out;
    const std::size_t n = r.count(4);
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t flags = r.u32() & 3;
        const std::uint8_t v = (flags & 2) ? r.u8() : 0;
        const auto kind = colliderNamed(r.string());
        Collider c;
        c.point = vec3(r);
        c.edgeA = vec3(r);
        c.edgeB = vec3(r);
        c.bounce = r.f32();
        c.slide = r.f32();
        c.stop = v >= 1 ? r.f32() : 0;
        c.radius = r.f32();
        c.deathChance = r.f32();
        c.bounceEffect = r.string();
        c.deathEffect = r.string();
        if (!kind || out.size() >= kMostColliders) {
            continue;
        }
        c.kind = *kind;
        if (c.kind != Collider::Kind::Plane) {
            // The files leave junk in the plane's values here.
            c.point = c.edgeA = c.edgeB = {};
        }
        out.push_back(std::move(c));
    }
    return out;
}

// A block's attractors. Those of type 0 are left out. An old file has one without a type, and `hasPoint` says whether it
// is of type 1.
std::vector<Attractor> attractors(Reader& r, bool listed, bool hasPoint) {
    // Effects have a few at most, and every particle is pulled by each.
    constexpr std::size_t kMostAttractors = 64;
    std::vector<Attractor> out;
    const auto read = [&](std::uint8_t type) {
        Attractor a;
        a.type = type;
        a.point = {r.f32(), r.f32(), r.f32()};
        a.strength = r.curve();
        a.range = r.f32();
        if (listed) {
            a.killRadius = r.f32();
        }
        if (a.type != 0 && out.size() < kMostAttractors) {
            out.push_back(std::move(a));
        }
    };
    if (!listed) {
        read(hasPoint ? 1 : 0);
        return out;
    }
    r.u16();
    const std::size_t n = r.count(23);
    for (std::size_t i = 0; i < n; ++i) {
        r.u16();
        read(r.u8());
    }
    return out;
}

ParticleBlock particles(Reader& r) {
    const std::uint16_t v = version(r, 1, 11);
    ParticleBlock b;
    b.flags = v >= 5 ? r.flags64() : r.u32();
    // The shared head: life, prewarm, two delay ranges, the direction box, the speed range, then
    // the spawn box.
    b.life = {r.f32(), r.f32()};
    b.prewarm = r.f32();
    b.delay = {r.f32(), r.f32()};
    b.gap = {r.f32(), r.f32()};
    b.directionLow = vec3(r);
    b.directionHigh = vec3(r);
    b.speed = {r.f32(), r.f32()};
    b.spawnLow = vec3(r);
    b.spawnHigh = vec3(r);
    if (v > 2) {
        b.ring = r.f32();
    }
    b.count = r.curve();
    b.interval = r.f32();
    b.burstLimit = r.u16();
    b.speedScale = r.f32();
    b.size = r.curve();
    b.sizeVary = r.f32();
    b.aspect = r.curve();
    b.aspectVary = r.f32();
    b.rotationAxis = vec3(r);
    b.secondAxis = vec3(r);
    b.rotationAxes = r.u8();
    // Before version 6 each multiplier is one value: above 0 it is (-x, x), otherwise (1, 1).
    if (v >= 6) {
        b.rotationScale = {r.f32(), r.f32()};
        b.secondScale = {r.f32(), r.f32()};
    } else {
        const auto range = [](float x) { return x > 0 ? std::array<float, 2>{-x, x} : std::array<float, 2>{1, 1}; };
        b.rotationScale = range(r.f32());
        b.secondScale = range(r.f32());
    }
    b.rotationOffset = r.f32();
    b.secondOffset = r.f32();
    b.rotation = r.curve();
    b.secondRotation = r.curve();
    if (v >= 5) {
        b.pivots = r.vectorList();
        b.pivotVary = vec3(r);
    }
    b.alpha = r.curve();
    b.alphaVary = r.f32();
    b.colours = r.vectorList();
    b.colourVary = vec3(r);
    b.texture = r.string();
    b.atlasColumns = r.u8();
    b.atlasRows = r.u8();
    b.alignment = r.u8();
    b.blend = r.u8();
    b.layer = r.f32();
    b.framesPerSecond = r.f32();
    b.firstFrame = r.u8();
    b.frameCycle = r.u8();
    b.gravity = vec3(r);
    b.windShare = r.f32();
    b.blast = r.f32();
    b.blastCentre = vec3(r);
    b.drag = r.f32();
    b.stretch = r.f32();
    b.screw = r.f32();
    b.waves = waves(r);
    b.screenEdge = {r.u8(), r.u8(), r.u8(), r.u8()};
    b.colliders = colliders(r);
    b.pin = pinNamed(r.string());
    if (v >= 11) {
        b.pinOffset = vec3(r);
    }
    for (float& setting : b.terrain) {
        setting = r.f32();
    }
    r.floats(3);
    b.walk.retime = {r.f32(), r.f32()};
    b.walk.speed = {r.f32(), r.f32()};
    b.walk.turn = r.f32();
    b.walk.leastTurn = r.f32();
    b.attractors = attractors(r, v >= 8, (b.flags & ParticleBlock::kOldAttractorPoint) != 0);
    if (v >= 7) {
        r.u32();
        b.path = pathPoints(r);
        const std::uint32_t extends = r.u32();
        b.extendsPathBefore = (extends & 1) != 0;
        b.extendsPathAfter = (extends & 2) != 0;
    }
    if (v >= 4) {
        b.deathEffect = r.string();
    }
    if (v >= 9) {
        r.f32();
    }
    if (v >= 11) {
        using Spiral = ParticleBlock::Spiral;
        const auto bySpeed = [&] {
            const std::uint8_t v = r.u8();
            return v == 1 ? Spiral::BySpeed::Times : v == 2 ? Spiral::BySpeed::Over : Spiral::BySpeed::No;
        };
        b.spiral.radius = r.curve();
        b.spiral.radiusBySpeed = bySpeed();
        b.spiral.radiusVary = r.f32();
        b.spiral.mostRadius = r.f32();
        b.spiral.turn = r.curve();
        b.spiral.turnBySpeed = bySpeed();
        b.spiral.turnVary = r.f32();
    }
    return b;
}

MetaParticleBlock metaParticles(Reader& r) {
    const std::uint16_t v = version(r, 1, 4);
    MetaParticleBlock b;
    b.flags = r.flags64();
    b.life = {r.f32(), r.f32()};
    b.prewarm = r.f32();
    b.delay = {r.f32(), r.f32()};
    b.gap = {r.f32(), r.f32()};
    b.directionLow = vec3(r);
    b.directionHigh = vec3(r);
    b.speed = {r.f32(), r.f32()};
    b.spawnLow = vec3(r);
    b.spawnHigh = vec3(r);
    if (v > 1) {
        b.ring = r.f32();
    }
    b.count = r.curve();
    b.interval = r.f32();
    b.burstLimit = r.u32();
    b.size = r.curve();
    b.sizeVary = r.f32();
    r.curve();
    r.f32();
    b.rotation = r.curve();
    b.rotationVary = r.f32();
    r.f32();
    b.colours = r.vectorList();
    b.colourVary = vec3(r);
    b.alpha = r.curve();
    b.alphaVary = r.f32();
    b.effect = r.string();
    b.alignment = r.u8();
    b.gravity = vec3(r);
    b.windShare = r.f32();
    b.blast = r.f32();
    b.blastCentre = vec3(r);
    b.damping = r.f32();
    b.screw = r.f32();
    b.waves = waves(r);
    b.screenEdge = {r.u8(), r.u8(), r.u8(), r.u8()};
    b.colliders = colliders(r);
    for (float& setting : b.terrain) {
        setting = r.f32();
    }
    for (auto& w : b.wander) {
        w.retime = {r.f32(), r.f32()};
        w.speed = {r.f32(), r.f32()};
        w.turn = r.f32();
        w.leastTurn = r.f32();
        w.upward = r.f32();
    }
    r.floats(3);
    b.alignSmoothing = r.f32();
    // Two banking amounts, which the original reads but never turns anything by.
    r.floats(2);
    b.attractors = attractors(r, v >= 4, (b.flags & MetaParticleBlock::kOldAttractorPoint) != 0);
    if (v >= 3) {
        r.u32();
    }
    b.path = pathPoints(r);
    if (v >= 3) {
        r.u32();
    }
    b.pathSpeed = r.f32();
    return b;
}

DecalBlock decal(Reader& r) {
    version(r, 1, 1);
    DecalBlock b;
    b.flags = r.u32() & (DecalBlock::kOnWater | DecalBlock::kRepeats | DecalBlock::kTerrainSized | DecalBlock::kStatic);
    b.texture = r.string();
    b.draw = static_cast<DecalBlock::Draw>(r.u8());
    b.lifeMode = static_cast<DecalBlock::Life>(r.u8());
    b.life = r.f32();
    b.rotation = r.curve();
    b.size = r.curve();
    b.alpha = r.curve();
    b.colours.resize(r.count(12));
    for (auto& c : b.colours) {
        c = {r.f32(), r.f32(), r.f32()};
    }
    b.aspect = r.curve();
    b.alphaVary = r.f32();
    b.sizeVary = r.f32();
    b.rotationVary = r.f32();
    b.repeat = r.f32();
    b.textureOffset = {r.f32(), r.f32()};
    return b;
}

SequenceBlock sequence(Reader& r) {
    version(r, 1, 1);
    SequenceBlock b;
    b.items.resize(r.count(12));
    for (auto& item : b.items) {
        item.range = {r.f32(), r.f32()};
        item.effect = r.string();
    }
    b.flags = r.u32() & 0xF;
    return b;
}

SoundBlock sound(Reader& r) {
    version(r, 1, 1);
    SoundBlock b;
    r.u32();  // flags: a hint for the voice limit, and that a volume follows
    b.track = r.u32();
    b.moveEvery = r.f32();
    b.length = r.f32();
    r.f32();  // the volume, which the game never uses
    return b;
}

CameraBlock camera(Reader& r) {
    version(r, 1, 1);
    CameraBlock b;
    b.flags = r.u32() & 0x3FFFF;
    b.length = r.f32();
    r.f32();
    b.curves[0] = r.curve();
    b.curves[1] = r.curve();
    b.shakeAspect = r.f32();
    const std::uint8_t shake = r.u8();
    b.shake = shake == 0 ? CameraBlock::Shake::Random : shake == 1 ? CameraBlock::Shake::Sine : CameraBlock::Shake::Unknown;
    for (std::size_t k = 2; k < b.curves.size(); ++k) {
        b.curves[k] = r.curve();
    }
    r.u8();
    r.u8();
    r.f32();
    b.name = r.string();
    return b;
}

ModelBlock model(Reader& r) {
    version(r, 1, 1);
    ModelBlock b;
    b.model = r.string();
    b.size = r.f32();
    b.colour = {r.f32(), r.f32(), r.f32()};
    b.alpha = r.f32();
    return b;
}

WaterBlock water(Reader& r) {
    version(r, 1, 1);
    WaterBlock b;
    b.flags = r.u32();
    if (b.flags & WaterBlock::kOwnSurface) {
        r.u8();
        r.u8();
        r.u16();
        r.floats(5);
    } else {
        b.size = r.f32();
        b.strength = r.f32();
        b.interval = r.f32();
    }
    return b;
}

ScreenBlock screen(Reader& r) {
    version(r, 1, 1);
    ScreenBlock b;
    b.mode = r.u8();
    b.flags = r.u32() & 3;
    b.colours.resize(r.count(12));
    for (auto& c : b.colours) {
        c = {r.f32(), r.f32(), r.f32()};
    }
    b.strength = r.curve();
    b.length = r.f32();
    b.delay = r.f32();
    b.texture = r.string();
    return b;
}

// Reads one block of an unnamed or unused type, keeping nothing.
void skipBlock(Reader& r, int type) {
    version(r, 1, 1);
    switch (type) {
    case 4:
        r.floats(3);
        r.u8();
        r.floats(6);
        break;
    case 5:
        r.floats(13);
        break;
    case 9:
        r.floats(4);
        break;
    case 13:
        r.u32();
        r.vectors();
        r.curve();
        r.curve();
        r.f32();
        break;
    default:
        break;
    }
}

Component component(Reader& r, std::uint16_t effectVersion) {
    Component c;
    c.name = r.string();
    c.type = r.u8();
    c.flags = r.u32();
    r.u8();
    c.scale = r.f32();
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            c.orientation[row * 3 + column] = r.f32();
        }
    }
    c.offset = {r.f32(), r.f32(), r.f32()};
    c.lowestDetail = r.u8();
    c.detailEnd = r.u8();
    c.rateByDetail = {r.f32(), r.f32()};
    c.sizeByDetail = {r.f32(), r.f32()};
    c.alphaByDetail = {r.f32(), r.f32()};
    if (effectVersion >= 3) {
        c.state = r.u32();
        c.stateMask = r.u32();
    } else {
        c.state = r.u16();
        c.stateMask = r.u16();
    }
    c.group = r.u16();
    c.weight = r.u16();
    c.timeScale = r.f32();
    c.index = r.i32();
    return c;
}

VisualEffect visualEffect(Reader& r, std::uint16_t effectVersion) {
    VisualEffect e;
    e.flags = r.u32() & 0x1FFFF;
    e.level = r.u16();
    e.stateBits = effectVersion >= 3 ? r.u32() : r.u16();
    r.floats(4);
    e.components.resize(r.count(104));
    for (auto& c : e.components) {
        c = component(r, effectVersion);
    }
    return e;
}

} // namespace

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

ParticleBlock::Pin pinNamed(std::string_view name) {
    using Pin = ParticleBlock::Pin;
    const std::string low = lower(name);
    return low == "pintofloor" ? Pin::Floor : low == "pintotops" ? Pin::Tops : low == "pintopools" ? Pin::Pools : Pin::None;
}

std::optional<Collider::Kind> colliderNamed(std::string_view name) {
    using Kind = Collider::Kind;
    const std::string low = lower(name);
    if (low == "plane") {
        return Kind::Plane;
    }
    if (low == "walls" || low == "floors" || low == "wallsandfloors") {
        return low == "walls" ? Kind::Walls : low == "floors" ? Kind::Floors : Kind::WallsAndFloors;
    }
    return std::nullopt;
}

float Curve::at(float t) const {
    if (values.empty()) {
        return 0;
    }
    if (packed) {
        return values[0] * std::sin((t - values[2]) * values[1]) + values[3];
    }
    if (!(t >= 0 && t <= 1)) {
        return 0;
    }
    if (values.size() == 1) {
        return values[0];
    }
    const float x = t * static_cast<float>(values.size() - 1);
    const auto i = static_cast<std::size_t>(x);
    const float f = x - static_cast<float>(i);
    return f > 0 && i + 1 < values.size() ? values[i] + (values[i + 1] - values[i]) * f : values[i];
}

const VisualEffect* File::find(std::string_view name, std::uint16_t level) const {
    const auto it = names.find(lower(name));
    if (it == names.end()) {
        return nullptr;
    }
    const VisualEffect* best = nullptr;
    for (const std::uint32_t index : it->second) {
        if (index < effects.size() && effects[index].level <= level && effects[index].level > (best ? best->level : 0)) {
            best = &effects[index];
        }
    }
    return best;
}

float CrossFade::at(double seconds) const {
    return length > 0 ? std::clamp(strength.at(static_cast<float>((seconds - static_cast<double>(delay)) / static_cast<double>(length))), 0.0f, 1.0f) : 0.0f;
}

bool crossFadeStarts(std::string_view name, float msLeft) {
    constexpr float kTooLateMs = 35;
    const std::string known = lower(name);
    return !(msLeft < kTooLateMs) || (known != "crossfadesnapshort" && known != "crossfadesnapstandard" && known != "crossfadesnaplong");
}

std::optional<CrossFade> File::crossFade(std::string_view name) const {
    const VisualEffect* effect = find(name);
    if (effect == nullptr) {
        return std::nullopt;
    }
    bool holds = false;
    std::optional<CrossFade> fade;
    for (const Component& c : effect->components) {
        if (c.index < 0) {
            continue;
        }
        const auto index = static_cast<std::size_t>(c.index);
        if (c.type == static_cast<std::uint8_t>(BlockType::Camera) && index < cameras.size()) {
            holds = holds || (cameras[index].flags & CameraBlock::kHoldsView) != 0;
        } else if (auto found = crossFade(*effect, c)) {
            fade = std::move(found);
        }
    }
    return holds ? fade : std::nullopt;
}

std::optional<CrossFade> File::crossFade(const VisualEffect& effect, const Component& part) const {
    if (part.type != static_cast<std::uint8_t>(BlockType::Screen) || part.index < 0 || static_cast<std::size_t>(part.index) >= screens.size() ||
        screens[static_cast<std::size_t>(part.index)].mode != ScreenBlock::kHeldView || !(part.timeScale > 0)) {
        return std::nullopt;
    }
    // The game's last 4 seconds at most. A broken file's could cover the view for good.
    constexpr float kLongest = 60;
    const ScreenBlock& screen = screens[static_cast<std::size_t>(part.index)];
    const float length = screen.length / part.timeScale, delay = screen.delay / part.timeScale;
    if (!(length > 0 && length <= kLongest && delay >= 0 && delay <= kLongest)) {
        return std::nullopt;
    }
    return CrossFade{screen.strength, length, delay, (effect.flags & VisualEffect::kRealTime) != 0};
}

std::optional<std::array<float, 4>> ScreenBlock::at(double seconds) const {
    double t = 0;
    if (length > 0) {
        t = (seconds - static_cast<double>(delay)) / static_cast<double>(length);
        if (t > 1 && (flags & kLoops) != 0) {
            t = std::fmod(t, 1.0);
        } else if (t > 1 && (flags & kStays) != 0) {
            t = 1;
        }
    }
    if (!(t >= 0 && t <= 1)) {
        return std::nullopt;
    }
    std::array<float, 4> out{1, 1, 1, std::clamp(strength.at(static_cast<float>(t)), 0.0f, 1.0f)};
    for (std::size_t c = 0; c < 3 && !colours.empty(); ++c) {
        const double x = t * static_cast<double>(colours.size() - 1);
        const auto i = std::min(static_cast<std::size_t>(x), colours.size() - 1);
        const auto next = std::min(i + 1, colours.size() - 1);
        out[c] = std::clamp(std::lerp(colours[i][c], colours[next][c], static_cast<float>(x - static_cast<double>(i))), 0.0f, 1.0f);
    }
    return out;
}

std::vector<ScreenBlock> File::screenCovers(std::string_view name) const {
    constexpr std::size_t kMost = 16;  // the game's have 4 at most
    std::vector<ScreenBlock> covers;
    const VisualEffect* effect = find(name);
    if (effect == nullptr) {
        return covers;
    }
    for (const Component& c : effect->components) {
        if (c.type != static_cast<std::uint8_t>(BlockType::Screen) || c.index < 0 || static_cast<std::size_t>(c.index) >= screens.size() || !(c.timeScale > 0)) {
            continue;
        }
        ScreenBlock cover = screens[static_cast<std::size_t>(c.index)];
        if (cover.mode < ScreenBlock::kHeldView && covers.size() < kMost) {
            cover.length /= c.timeScale;
            cover.delay /= c.timeScale;
            covers.push_back(std::move(cover));
        }
    }
    return covers;
}

bool File::knows(std::string_view name) const {
    return names.contains(lower(name));
}

void merge(File& into, File&& later) {
    const auto oldEffects = static_cast<std::uint32_t>(into.effects.size());
    for (VisualEffect& effect : later.effects) {
        for (Component& c : effect.components) {
            // Type 0 names another effect. A negative index points at nothing and must stay so.
            if (c.index >= 0 && c.type >= 1 && c.type <= kBlockTypes) {
                const std::int64_t moved = std::int64_t{c.index} + into.blockCounts[static_cast<std::size_t>(c.type - 1)];
                c.index = moved <= INT32_MAX ? static_cast<std::int32_t>(moved) : -1;
            }
        }
    }
    auto append = [](auto& to, auto& from) { to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end())); };
    for (std::size_t i = 0; i < into.blockCounts.size(); ++i) {
        into.blockCounts[i] += later.blockCounts[i];
    }
    append(into.cameras, later.cameras);
    append(into.sequences, later.sequences);
    append(into.particles, later.particles);
    append(into.metaParticles, later.metaParticles);
    append(into.decals, later.decals);
    append(into.models, later.models);
    append(into.screens, later.screens);
    append(into.waters, later.waters);
    append(into.sounds, later.sounds);
    append(into.effects, later.effects);
    for (auto& [name, indices] : later.names) {
        auto& records = into.names[name];
        for (const std::uint32_t index : indices) {
            if (index >= into.effects.size() - oldEffects) {
                continue;
            }
            const std::uint32_t moved = index + oldEffects;
            const auto same = std::find_if(records.begin(), records.end(), [&](std::uint32_t old) {
                return old < oldEffects && into.effects[old].level == into.effects[moved].level;
            });
            if (same != records.end()) {
                *same = moved;
            } else {
                records.push_back(moved);
            }
        }
    }
}

File parse(std::span<const std::uint8_t> data) {
    Reader r(data);
    if (r.u16() != 0) {
        throw std::runtime_error("effects: unknown file version");
    }
    File f;
    for (int type = 1; type <= kBlockTypes; ++type) {
        // Every block takes at least its two version bytes.
        const std::size_t n = r.count(2);
        f.blockCounts[static_cast<std::size_t>(type - 1)] = static_cast<std::uint32_t>(n);
        for (std::size_t i = 0; i < n; ++i) {
            switch (type) {
            case 1:
                f.particles.push_back(particles(r));
                break;
            case 2:
                f.metaParticles.push_back(metaParticles(r));
                break;
            case 3:
                f.decals.push_back(decal(r));
                break;
            case 6:
                f.sequences.push_back(sequence(r));
                break;
            case 7:
                f.sounds.push_back(sound(r));
                break;
            case 8:
                f.cameras.push_back(camera(r));
                break;
            case 10:
                f.models.push_back(model(r));
                break;
            case 11:
                f.screens.push_back(screen(r));
                break;
            case 12:
                f.waters.push_back(water(r));
                break;
            default:
                skipBlock(r, type);
                break;
            }
        }
    }
    const std::uint16_t effectVersion = r.u16();
    f.effects.resize(r.count(28));
    for (auto& e : f.effects) {
        e = visualEffect(r, effectVersion);
    }
    for (;;) {
        std::string name = r.string();
        const std::uint32_t index = r.u32();
        if (name == "end" && index == 0xFFFFFFFF) {
            break;
        }
        f.names[lower(name)].push_back(index);
    }
    // Two more lists follow in every file the game reads, both empty in the shipped files.
    if (r.remaining() > 0) {
        const std::size_t n = r.count(12);
        for (std::size_t i = 0; i < n; ++i) {
            r.string();
            r.u32();
            r.u32();
        }
        r.u16();
        const std::size_t m = r.count(8);
        for (std::size_t i = 0; i < m; ++i) {
            r.u32();
            r.string();
        }
    }
    return f;
}

} // namespace ts2::effects
