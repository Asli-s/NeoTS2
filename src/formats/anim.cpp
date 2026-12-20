#include "formats/anim.hpp"

#include "formats/binary_reader.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace ts2::anim {

namespace {

// Where a pointer was in the game's memory image.
constexpr std::uint32_t kPointer = 0x11BA05F0;

void pointer(BinaryReader& r) {
    if (r.u32() != kPointer) {
        throw std::runtime_error("animation: layout not as expected");
    }
}

// Stops before allocating `count` records of at least `bytes` each when the data left can't hold them.
void expectRecords(const BinaryReader& r, std::size_t count, std::size_t bytes) {
    if (count > r.remaining() / bytes) {
        throw std::runtime_error("animation: more records than data");
    }
}

std::string text(BinaryReader& r, std::size_t length) {
    const auto bytes = r.bytes(length);
    std::string s(bytes.begin(), bytes.end());
    return s.substr(0, s.find('\0'));
}

// A stored slope: sign, a 5-bit exponent and a 10-bit mantissa, times 2^-31.
float slope(std::uint16_t bits) {
    const float v = std::ldexp(static_cast<float>(bits & 0x3FF), static_cast<int>((bits >> 10) & 0x1F) - 31);
    return (bits & 0x8000) != 0 ? -v : v;
}

struct Component {
    std::uint16_t count = 0;
    std::uint8_t bits = 0;
};

// One component's keys. Bits 0-1: one value per frame (0), keys with one slope (1) or with an in
// and an out slope (2). Bits 2-4: values as 16-bit integers (formats 0, 1 and 3, each its own
// scale) or floats (4). Packed keys hold 15 bits of time and 17 of value in 32 bits.
Curve readCurve(BinaryReader& r, const Component& c) {
    const int curve = c.bits & 3, format = (c.bits >> 2) & 7;
    float frameScale = 0, packedScale = 0;
    switch (format) {
    case 0: frameScale = 1.0f / 128, packedScale = 1.0f / 128; break;
    case 1: frameScale = 1.0f / 1024, packedScale = 1.0f / 2048; break;
    case 3: frameScale = 1.0f / 4096, packedScale = 1.0f / 8192; break;
    case 4: break;
    default: throw std::runtime_error("animation: unknown key format");
    }
    if (curve == 3) {
        throw std::runtime_error("animation: unknown curve");
    }
    expectRecords(r, c.count, 2);
    std::vector<Key> keys(c.count);
    std::vector<std::uint16_t> inBits(c.count), outBits(c.count);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        Key& k = keys[i];
        if (curve == 0) {
            // One value per frame, 30 frames a second.
            k.time = std::round(static_cast<float>(i) * (100.0f / 3.0f) + 1.0f / 6.0f);
            k.value = format == 4 ? std::bit_cast<float>(r.u32()) : static_cast<float>(r.i16()) * frameScale;
            continue;
        }
        if (format == 4) {
            k.time = r.u16();
            k.value = std::bit_cast<float>(r.u32());
        } else {
            const auto packed = static_cast<std::int32_t>(r.u32());
            k.time = static_cast<float>(packed & 0x7FFF);
            k.value = static_cast<float>(packed >> 15) * packedScale;
        }
        inBits[i] = r.u16();
        outBits[i] = curve == 2 ? r.u16() : inBits[i];
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        Key& k = keys[i];
        if (curve == 0) {
            k.in = i > 0 ? k.value - keys[i - 1].value : 0;
            k.out = i + 1 < keys.size() ? keys[i + 1].value - k.value : 0;
        } else {
            k.in = i > 0 ? slope(inBits[i]) * (k.time - keys[i - 1].time) : 0;
            k.out = i + 1 < keys.size() ? slope(outBits[i]) * (keys[i + 1].time - k.time) : 0;
        }
    }
    return Curve{std::move(keys)};
}

// A float from the file, or `fallback` when it isn't a finite number.
float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

} // namespace

float Curve::sample(float ms) const {
    if (keys.empty()) {
        return 0;
    }
    if (ms <= keys.front().time || keys.size() == 1) {
        return keys.front().value;
    }
    if (ms >= keys.back().time) {
        return keys.back().value;
    }
    const auto next = std::upper_bound(keys.begin(), keys.end(), ms, [](float t, const Key& k) { return t < k.time; });
    const Key& a = *(next - 1);
    const Key& b = *next;
    const float s = (ms - a.time) / std::max(b.time - a.time, 1e-6f), s2 = s * s, s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * a.value + (s3 - 2 * s2 + s) * a.out + (-2 * s3 + 3 * s2) * b.value + (s3 - s2) * b.in;
}

namespace {

// The clip's own version (cAnimResourceConst's), which its memory image repeats when it doesn't
// name one. 0 when it can't be read.
std::uint32_t resourceVersion(std::string_view all) {
    constexpr std::string_view kBlock = "cAnimResourceConst";
    const auto at = all.find(kBlock);
    const std::size_t version = at == std::string_view::npos ? all.size() : at + kBlock.size() + 4;
    if (version + 4 > all.size()) {
        return 0;
    }
    const auto* b = reinterpret_cast<const std::uint8_t*>(all.data() + version);
    return b[0] | b[1] << 8 | b[2] << 16 | static_cast<std::uint32_t>(b[3]) << 24;
}

// A clip's category as the game loads it. Clips older than version 7 (the human walks) keep it 16
// times larger and in an older numbering, so their walk loops' 176 becomes 100 like newer clips'.
std::uint16_t loadedCategory(std::uint32_t stored, std::uint32_t version) {
    if (version >= 7) {
        return static_cast<std::uint16_t>(stored);
    }
    std::uint32_t category = stored >> 4;
    if (category >= 0x1E) {
        category += 0xAA;
    } else if (category >= 0x0B) {
        category += 0x59;
    }
    return static_cast<std::uint16_t>(category & 0xFFF);
}

} // namespace

const Channel* Animation::otherChannel(std::string_view target, std::string_view channel) const {
    for (const MorphTarget& t : otherTargets) {
        if (t.group == target) {
            const auto at = std::find_if(t.channels.begin(), t.channels.end(), [&](const Channel& c) { return c.name == channel; });
            if (at != t.channels.end()) {
                return &*at;
            }
        }
    }
    return nullptr;
}

Animation parse(std::span<const std::uint8_t> data) {
    // The resource block names it (cSGResource: id, version, then the name with a one-byte
    // length). The memory image follows, after its size.
    const std::string_view all(reinterpret_cast<const char*>(data.data()), data.size());
    const auto block = all.find("cSGResource");
    if (block == std::string_view::npos) {
        throw std::runtime_error("animation: no name");
    }
    BinaryReader r(data);
    r.bytes(block + 11 + 8);
    Animation a;
    a.name = text(r, r.u8());
    r.u32();  // the image's size
    a.duration = r.u16();  // in ms, and a clip can last longer than its keys (a 30 s blink with one key)
    const std::uint16_t targets = r.u16();
    const std::uint16_t eventCount = r.u16();
    const std::uint8_t userDataLength = r.u8();
    const std::uint8_t imageVersion = r.u8();
    const std::uint32_t header = r.u32();
    const std::uint32_t skeletonLength = header >> 24;
    a.category = loadedCategory(header >> 12 & 0xFFF, imageVersion != 0 ? imageVersion : resourceVersion(all));
    for (int i = 0; i < 4; ++i) {
        pointer(r);
    }
    // Nine floats: the frame turn (radians), travel, loop phase, the planner's match value, one not
    // known yet, speed, the root turn (radians), the body stretch and the root height.
    a.frameTurn = finiteOr(r.f32(), 0);
    if (std::abs(a.frameTurn) > 8.0f) {
        a.frameTurn = 0;  // a broken file, as real ones are whole quarter turns
    }
    a.travel = finiteOr(r.f32(), 0);
    a.loopPhase = finiteOr(r.f32(), 0);
    a.match = finiteOr(r.f32(), 0);
    r.f32();
    a.speed = finiteOr(r.f32(), 0);
    a.rootTurn = finiteOr(r.f32(), 0);
    a.bodyStretch = r.f32();
    if (!std::isfinite(a.bodyStretch) || a.bodyStretch <= 0) {
        a.bodyStretch = 1;
    }
    a.rootHeight = finiteOr(r.f32(), 0);
    a.skeleton = text(r, skeletonLength + 1u);
    text(r, userDataLength + 1u);
    r.bytes((skeletonLength + userDataLength + 2u) % 4);

    // Targets (skeletons), then all their channels, the channels' names, their components and the
    // components' keys, each list in turn.
    struct Target {
        std::uint16_t channels = 0, nameLength = 0;
        std::uint8_t chains = 0;
    };
    expectRecords(r, targets, 28);
    std::vector<Target> ts(targets);
    for (auto& t : ts) {
        pointer(r);
        pointer(r);
        a.targetTypes.push_back(r.u16());
        t.channels = r.u16();
        t.chains = r.u8();
        r.u8();
        t.nameLength = r.u16();
        pointer(r);
        pointer(r);
        pointer(r);
    }
    std::size_t total = 0;
    std::vector<std::string> targetNames;
    for (const auto& t : ts) {
        targetNames.push_back(text(r, t.nameLength + 1u));
        total += t.nameLength + 1u;
    }
    r.bytes(total % 4);
    std::vector<std::vector<Channel>> channels(ts.size());
    for (std::size_t t = 0; t < ts.size(); ++t) {
        expectRecords(r, ts[t].channels, 24);
        channels[t].resize(ts[t].channels);
        for (auto& c : channels[t]) {
            pointer(r);
            pointer(r);
            r.u32();  // name hash
            pointer(r);
            c.flags = r.u32();
            pointer(r);
        }
    }
    total = 0;
    for (auto& list : channels) {
        for (auto& c : list) {
            for (std::uint8_t ch = r.u8(); ch != 0; ch = r.u8()) {
                c.name += static_cast<char>(ch);
                ++total;
            }
            ++total;
        }
    }
    r.bytes(total % 4);
    std::vector<std::vector<std::vector<Component>>> components(ts.size());
    for (std::size_t t = 0; t < ts.size(); ++t) {
        for (const auto& c : channels[t]) {
            auto& list = components[t].emplace_back(c.flags >> 29);
            for (auto& comp : list) {
                comp.count = r.u16();
                comp.bits = r.u8();
                r.u8();
                pointer(r);
            }
        }
    }
    for (std::size_t t = 0; t < ts.size(); ++t) {
        for (std::size_t c = 0; c < channels[t].size(); ++c) {
            for (const auto& comp : components[t][c]) {
                channels[t][c].components.push_back(readCurve(r, comp));
            }
        }
    }
    // Then the targets' IK chains, and each chain's targets in turn.
    std::vector<std::vector<IkChain>> chains(ts.size());
    for (std::size_t t = 0; t < ts.size(); ++t) {
        for (std::uint8_t i = 0; i < ts[t].chains; ++i) {
            IkChain& c = chains[t].emplace_back();
            pointer(r);
            pointer(r);
            r.u16();
            const std::uint16_t targetCount = r.u16();
            expectRecords(r, targetCount, 43);
            c.targets.resize(targetCount);
            auto name = [&r] {
                const std::uint32_t v = r.u32();
                r.u8();
                return v;
            };
            c.name = name();
            c.mirror = name();
            c.strategy = r.u32();
            c.begin = name();
            c.beginMirror = name();
            c.end = name();
            c.endMirror = name();
            c.pole = name();
            c.poleFrame = name();
            c.poleFrameMirror = name();
            c.extra = name();
            pointer(r);
        }
    }
    for (auto& list : chains) {
        for (auto& c : list) {
            for (auto& target : c.targets) {
                pointer(r);
                pointer(r);
                r.u16();
                r.u16();
                target.kind = r.u8();
                std::uint32_t v[6];
                for (auto& x : v) {
                    x = r.u32();
                    r.u8();
                }
                target.frame = v[0];
                target.frameMirror = v[1];
                target.node = v[2];
                target.rotationNode = v[3];
                target.position = v[4];
                target.weight = v[5];
            }
        }
    }
    // Morph and eye targets can come first: a living chair's sit clips have only a morph target.
    const auto drivesShape = [&](std::size_t t) { return a.targetTypes[t] == kMorphTargetType || a.targetTypes[t] == kEyeTargetType; };
    for (std::size_t t = 0; t < channels.size(); ++t) {
        if (drivesShape(t)) {
            a.morphTargets.push_back({a.targetTypes[t], targetNames[t], std::move(channels[t])});
        } else if (t > 0) {
            a.otherTargets.push_back({a.targetTypes[t], targetNames[t], std::move(channels[t])});
        }
    }
    if (!channels.empty() && !drivesShape(0)) {
        a.channels = std::move(channels[0]);
        a.chains = std::move(chains[0]);
    }
    // Then the events (14 bytes each), then their texts. A clip whose events don't fit keeps none:
    // they are a late extra, and its motion is already read.
    if (eventCount > 0 && eventCount <= r.remaining() / 14) {
        std::vector<std::uint16_t> lengths(eventCount);
        a.events.resize(eventCount);
        for (std::size_t i = 0; i < eventCount; ++i) {
            pointer(r);
            a.events[i].timeMs = r.u16();
            a.events[i].type = r.u16();
            lengths[i] = r.u16();
            pointer(r);
        }
        for (std::size_t i = 0; i < eventCount; ++i) {
            // Each text ends in a NUL its length leaves out.
            if (lengths[i] + 1u > r.remaining()) {
                a.events.clear();
                break;
            }
            const auto bytes = r.bytes(lengths[i] + 1u);
            std::string t(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            t.resize(std::min(t.size(), t.find('\0')));
            a.events[i].text = std::move(t);
        }
    }
    return a;
}

std::optional<EffectEvent> effectEvent(const Event& event) {
    if (event.type != kEffectEvent) {
        return std::nullopt;
    }
    // Each key starts a line: key=value.
    const auto value = [&](std::string_view key) -> std::string {
        for (std::size_t at = event.text.find(key); at != std::string::npos; at = event.text.find(key, at + 1)) {
            const std::size_t after = at + key.size();
            const bool starts = at == 0 || std::isspace(static_cast<unsigned char>(event.text[at - 1])) || event.text[at - 1] == ';';
            if (starts && after < event.text.size() && event.text[after] == '=') {
                const std::size_t end = event.text.find_first_of(" \t\r\n;", after + 1);
                return event.text.substr(after + 1, end == std::string::npos ? end : end - after - 1);
            }
        }
        return {};
    };
    EffectEvent out{value("effectName"), value("boneName"), value("op")};
    if (out.effect.empty()) {
        return std::nullopt;
    }
    return out;
}

std::optional<int> simAnticsEventId(const Event& event) {
    if (event.type != kSimAnticsEvent) {
        return std::nullopt;
    }
    const auto at = event.text.find("event=");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    int value = 0;
    const char* first = event.text.data() + at + 6;
    const char* last = event.text.data() + event.text.size();
    if (std::from_chars(first, last, value).ec != std::errc{}) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::string> soundEventName(const Event& event) {
    if (event.type != kSoundEvent) {
        return std::nullopt;
    }
    const auto at = event.text.find("sound_name=");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    const std::size_t start = at + std::string_view("sound_name=").size();
    const std::size_t end = event.text.find_first_of(" \t\r\n;", start);
    std::string name = event.text.substr(start, end == std::string::npos ? end : end - start);
    if (name.empty()) {
        return std::nullopt;
    }
    return name;
}

} // namespace ts2::anim
