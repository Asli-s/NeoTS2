#include "scene/pet_build.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace ts2::scene::pet {

namespace {

BuiltPart sculpted(Assets& assets, const Sculpt& sculpt, std::uint32_t bits, const Wearer& wearer, Detail detail) {
    auto base = baseModel(assets, bits, wearer, detail);
    if (!base && detail == Detail::Low && baseModel(assets, bits, wearer, Detail::Full)) {
        return {bits, {}, {}, {}};
    }
    if (!base) {
        throw std::runtime_error("a pet's part has no base mesh in the catalog");
    }
    const LoadedShapes shapes = loadShapes(assets, sculpt, bits, wearer, detail);
    BuiltPart out{bits, std::move(*base), {}, {}};
    out.joints = out.base.joints;
    out.mesh = replaySteps(out.base.mesh, sculpt, shapes.shapes, detail == Detail::Full ? &out.joints : nullptr);
    return out;
}

} // namespace

BuiltPet buildPet(Assets& assets, const std::map<std::string, std::string>& ageData, const Wearer& wearer, Detail detail) {
    const Sculpt sculpt = readSculpt(ageData);
    const std::uint32_t worn = wornParts(bodyOptionBits(assets, ageData), wearer.species);
    BuiltPet out;
    out.face = sculpted(assets, sculpt, kFacePart, wearer, detail);
    out.body = sculpted(assets, sculpt, kBodyPart, wearer, detail);
    out.tail = sculpted(assets, sculpt, worn & kTailParts, wearer, detail);
    if ((worn & kEarParts) != 0) {
        out.ears = sculpted(assets, sculpt, worn & kEarParts, wearer, detail);
    }
    std::vector<Part*> parts{&out.face.mesh, &out.body.mesh, &out.tail.mesh};
    if (out.ears) {
        parts.push_back(&out.ears->mesh);
    }
    // The pet's other life stage keeps the normals its parts had before they were joined.
    const auto age = ageData.find("age");
    const bool ownStage = age != ageData.end() && std::strtoul(age->second.c_str(), nullptr, 0) == wearer.age;
    if (!ownStage) {
        remakeNormals(parts);
    }
    glueParts(parts);
    if (ownStage) {
        remakeNormals(parts);
    }
    for (Overlay& o : loadOverlays(assets, ageData, wearer, detail)) {
        for (const BuiltPart* p : {&out.face, &out.body, &out.tail, out.ears ? &*out.ears : nullptr}) {
            if (p != nullptr && (o.parts & p->bits) != 0) {
                Part mesh = followPart(o.mesh, p->base.mesh, p->mesh, o.mask, o.takesNormals);
                out.overlays.push_back({p->bits, std::move(o), std::move(mesh)});
                break;
            }
        }
    }
    std::vector<Part*> overlays;
    for (BuiltOverlay& o : out.overlays) {
        overlays.push_back(&o.mesh);
    }
    joinOverlays(overlays);
    return out;
}

} // namespace ts2::scene::pet
