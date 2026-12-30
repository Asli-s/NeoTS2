#include "formats/cobject.hpp"

#include "formats/binary_reader.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ts2::cobject {

namespace {

constexpr std::size_t kLeadingBytes = 64;
constexpr std::size_t kMaxClasses = 8;
constexpr std::uint32_t kObjectTag = 0xFA1C39F7, kAnimatableTag = 0x7D4F2BB8, kLocomotableTag = 0xFD4F2EC7;
constexpr std::uint32_t kRequestTag = 0x09D0CE69, kRequestSubTag = 0x6C9EAF29, kInstanceTag = 0xC9DE69B6,
                        kInstanceBaseTag = 0x3AFF30DB, kCurveTag = 0x8B969D64, kAttachedTag = 0x2A6F2E97;
constexpr std::size_t kTransformFloats = 7;  // position, then rotation as a quaternion

[[noreturn]] void fail(const char* what) {
    throw std::runtime_error(std::string("cObject: ") + what);
}

void expect(std::uint32_t value, std::uint32_t wanted, const char* what) {
    if (value != wanted) {
        fail(what);
    }
}

void skipFloats(BinaryReader& r, std::size_t n) {
    r.skip(4 * n);
}

void objectData(BinaryReader& r, std::uint32_t version, SavedObject& saved) {
    if (version < 0xD) {
        r.varString();
        r.i32();
    }
    if (version >= 0xE) {
        r.varString();  // model
    }
    for (std::size_t g = r.i32Count(5); g > 0; --g) {
        r.varString();
        if (version >= 0x11) {
            r.u32();
        }
        for (std::size_t p = r.i32Count(2); p > 0; --p) {
            r.varString();
            r.varString();
        }
    }
    if (version >= 0xF) {
        std::array<float, 3> position{};
        for (auto& v : position) {
            v = r.f32();
        }
        skipFloats(r, kTransformFloats - 3);
        if (std::isfinite(position[0]) && std::isfinite(position[1]) && std::isfinite(position[2])) {
            saved.position = position;
        }
    }
    for (std::size_t j = r.i32Count(1 + 4 * kTransformFloats); j > 0; --j) {
        SavedJoint joint;
        joint.name = r.varString();
        if (version <= 0xE) {
            skipFloats(r, kTransformFloats + 1);
            continue;
        }
        for (auto& v : joint.translation) {
            v = r.f32();
        }
        for (auto& v : joint.rotation) {
            v = r.f32();
        }
        saved.joints.push_back(std::move(joint));
    }
    if (version >= 0x10) {
        for (std::size_t b = r.i32Count(6); b > 0; --b) {
            SavedBlend blend;
            blend.group = r.varString();
            blend.name = r.varString();
            blend.weight = r.f32();
            saved.blends.push_back(std::move(blend));
        }
    }
}

// The request an animation was started with: its name and type, and whose event tree it tells.
void request(BinaryReader& r, SavedAnimation& a) {
    expect(r.u32(), kRequestTag, "bad request");
    const std::uint32_t version = r.u32();
    a.flipped = (r.u32() & 1) != 0;  // flags: bit 0 played mirrored, the top 3 bits who played it
    a.name = r.varString();
    if (version >= 3) {
        a.type = r.varString();
    }
    r.i32();
    if (version >= 7) {
        a.category = r.i32();
    }
    a.eventObject = r.i16();
    a.eventTree = r.u16();
    r.i32();
    if (version >= 9) {
        a.hurryRate = r.f32();
    }
    skipFloats(r, 2);
    r.skip(3 * 4);
    a.ikObject = static_cast<std::int16_t>(r.i32());
    if (version >= 4) {
        skipFloats(r, kTransformFloats);
    }
    const std::uint32_t point = r.u32();
    const bool checksRoom = r.i32() != 0;
    if (a.look) {
        a.look->point = point;
        a.look->checksRoom = checksRoom;
    }
    if (version >= 2) {
        a.eventObjectGuid = r.u32();
    }
    if (version >= 5) {
        r.skip(2 * 4);
    }
    if (version >= 6) {
        r.varString();
    }
    if (version >= 8 && r.i32() != 0) {
        expect(r.u32(), kRequestSubTag, "bad request part");
        r.skip(3 * 4);
    }
    if (version >= 0xA) {
        a.anchorObject = r.i32();
        a.anchorName = r.u32();
    }
    if (version >= 0xB) {
        r.i32();
    }
}

// How the animation was playing: state, layer, plays, weight, its blend curve and how far it got.
void instance(BinaryReader& r, SavedAnimation& a) {
    expect(r.u32(), kInstanceTag, "bad animation instance");
    const std::uint32_t version = r.u32();
    expect(r.u32(), kInstanceBaseTag, "bad animation instance");
    r.u32();
    a.state = r.i32();
    r.i32();
    const std::int32_t started = r.i32();
    r.u32();  // stop tick
    skipFloats(r, 2);
    r.i32();
    a.layer = r.i32();
    a.weight = r.f32();
    if (r.i32() != 0) {
        expect(r.u32(), kCurveTag, "bad blend curve");
        r.skip(2 * 4);
        const float curveStart = r.f32();  // below 0 for a clip hurried past its fades
        // Segments of a kind each: 0 rising to the clip's weight, 1 holding it, 2 falling from it.
        float total = 0;
        for (std::size_t k = r.i32Count(16); k > 0; --k) {
            const std::int32_t kind = r.i32();
            const float from = r.f32(), to = r.f32();
            const float length = r.f32();
            if (a.look && kind == 2) {
                a.look->fade = SavedLook::Fade{from, to, total, length};
            }
            total += length;
            if (std::isfinite(length) && length > 0) {
                if (kind == 0) {
                    a.fadeInMs += length;
                } else if (kind == 2) {
                    a.fadeOutMs += length;
                }
            }
        }
        // A broken save could sum to infinity, which would make the fades' arithmetic NaN.
        if (std::isfinite(total)) {
            a.lengthMs = total;
            a.fadeInMs = std::min(a.fadeInMs, std::max(total, 0.0f));
            a.fadeOutMs = std::min(a.fadeOutMs, std::max(total, 0.0f));
            constexpr float kTie = 0.001f;
            if (curveStart < -kTie && a.fadeInMs > 0) {
                a.fadesPast = curveStart < kTie - a.fadeInMs ? 1.0f : 0.5f;
                a.lengthMs = std::max(0.0f, total - a.fadesPast * a.fadeInMs);
            }
        } else {
            a.fadeInMs = a.fadeOutMs = 0;
        }
    }
    r.i32();
    a.plays = r.i32();
    a.rate = r.f32();
    if (const float turn = r.f32(); std::isfinite(turn)) {
        a.turn = turn;
    }
    // Older NeoTS2 saves hold a clip's speed where the game holds the hurried rate. A hurried rate is
    // never negative, so one below 0 is the speed of a clip played backwards.
    const bool olderSave = a.hurryRate < 0;
    if (olderSave) {
        a.rate = a.hurryRate;
        a.hurryRate = 1;
    }
    skipFloats(r, 3 * (kTransformFloats + 1));
    const std::int32_t saved = r.i32();
    a.startedMsAgo = static_cast<std::int32_t>(std::max<std::int64_t>(0, std::int64_t{saved} - started));
    r.skip(3 * 4);
    r.f32();
    r.i32();
    if (const float at = r.f32(); !olderSave && std::isfinite(at) && at >= 0) {
        a.atMs = at;
    }
    if (version > 1) {
        r.f32();
    }
}

void clipInstance(BinaryReader& r, SavedAnimation& a) {
    instance(r, a);
    r.varString();  // the clip's resource name
    r.u32();
}

std::optional<SavedAnimation> entry(BinaryReader& r) {
    const std::uint32_t kind = r.u32();
    if (kind == 0) {
        return std::nullopt;
    }
    SavedAnimation a;
    if (kind == 2) {
        a.kind = SavedAnimation::Kind::Attached;
        a.look.emplace();
    }
    request(r, a);
    if (kind == 1) {
        a.kind = SavedAnimation::Kind::Clip;
        clipInstance(r, a);
    } else if (kind == 2) {
        expect(r.u32(), kAttachedTag, "bad attached animation");
        r.u32();
        instance(r, a);
        r.varString();  // what it is attached to
        SavedLook& look = *a.look;
        look.towards = r.f32();
        look.away = r.f32();
        r.i32();  // how long it was to hold
        look.state = r.i32();
        look.holdLeftMs = r.i32();
        look.noEarlyExit = r.i32() != 0;
        r.i32();  // whether it tells its states, 1 in every save
        for (float& angle : look.angles) {
            angle = r.f32();
        }
        r.i32();  // the tick it was last updated
        look.leftMs = r.f32();
    } else {
        fail("bad animation kind");
    }
    return a;
}

void animatableData(BinaryReader& r, std::uint32_t version, SavedObject& out) {
    r.f32();  // scale
    if (r.i32() != 0) {
        skipFloats(r, 2 * kTransformFloats);
    }
    if (version < 0xF) {
        for (int i = 0; i < 2; ++i) {
            if (r.i32() != 0) {
                SavedAnimation ignored;
                clipInstance(r, ignored);
            }
        }
        r.skip(2 * 4);
    }
    r.u32();
    if (version >= 0xC) {
        r.u32();
    }
    if (version < 0xA) {
        r.u32();
    }
    SavedLastClip last;
    if (version >= 9) {
        last.endTick = r.i32();
    }
    if (version >= 0xB) {
        last.fadeOutTick = r.i32();
    }
    if (version >= 0xD) {
        last.foot = r.f32();
        out.lastClip = last;
    }
    if (version >= 0xE) {
        r.skip(version < 0x10 ? 4 : 8);
    }
    skipFloats(r, kTransformFloats);
    for (std::size_t n = r.i32Count(4); n > 0; --n) {
        if (auto a = entry(r)) {
            out.animations.push_back(std::move(*a));
        }
    }
}

// A clip's name as the engine uses it, from its resource name.
std::string withoutAnim(std::string name) {
    constexpr std::string_view kEnd = "_anim";
    if (name.ends_with(kEnd)) {
        name.resize(name.size() - kEnd.size());
    }
    return name;
}

SavedWalks locomotableData(BinaryReader& r) {
    SavedWalks out;
    out.entry = r.u32();
    for (std::size_t s = r.i32Count(8); s > 0; --s) {
        SavedWalkSet& set = out.sets.emplace_back();
        set.id = r.u32();
        for (std::size_t c = r.i32Count(5); c > 0; --c) {
            std::string name = withoutAnim(r.varString());
            set.clips.emplace_back(std::move(name), r.f32());
        }
    }
    return out;
}

struct ClassHeader {
    std::uint32_t tag;
    std::uint32_t version;
};

} // namespace

SavedObject parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.skip(kLeadingBytes);
    SavedObject saved;
    std::vector<ClassHeader> headers;
    while (true) {
        if (headers.size() == kMaxClasses) {
            fail("no cObject class");
        }
        const ClassHeader h{r.u32(), r.u32()};
        saved.classes.push_back(r.varString());
        headers.push_back(h);
        if (h.tag == kObjectTag) {
            break;
        }
    }
    saved.outerTag = headers.front().tag;
    const std::uint32_t objectVersion = headers.back().version;
    if (objectVersion < 0xC || objectVersion > 0x11) {
        fail("unknown cObject version");
    }
    objectData(r, objectVersion, saved);
    for (auto h = headers.rbegin() + 1; h != headers.rend(); ++h) {
        switch (h->tag) {
        case kAnimatableTag:
            if (h->version < 8 || h->version > 16) {
                fail("unknown cAnimatable version");
            }
            animatableData(r, h->version, saved);
            break;
        case kLocomotableTag:
            expect(h->version, 4, "unknown cLocomotable version");
            saved.walks = locomotableData(r);
            break;
        case kPersonTag:
            expect(h->version, 3, "unknown cPerson version");
            break;
        default:
            fail("unknown class");
        }
    }
    if (r.remaining() != 0) {
        fail("data after the end");
    }
    return saved;
}

} // namespace ts2::cobject
