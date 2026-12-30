#include "scene/newborn_face.hpp"

#include "scene/face_blend.hpp"
#include "scene/newborn_face_shape.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

namespace ts2::scene {

namespace {

namespace sg = scenegraph;

constexpr std::uint32_t kFaceRegion = 0x8C93BF6C, kFaceInfo = 0x46414345;
constexpr std::uint32_t kShpe = 0xFC6EB1F7, kGmnd = 0x7BA3838C, kGmdc = 0xAC4F8687;
constexpr std::uint32_t kBabyAgeFlag = 0x20;

} // namespace

std::optional<MeshSource> shapeMeshSource(Assets& assets, const sg::Link& link, std::size_t from) {
    const auto shpe = assets.byKey(link);
    if (!shpe) {
        return std::nullopt;
    }
    const sg::Shape shape = sg::parseShape(*shpe);
    for (std::size_t i = from; i < shape.geometryNodes.size() || i < shape.geometryLinks.size(); ++i) {
        const auto linked = i < shape.geometryLinks.size() ? shape.geometryLinks[i] : std::nullopt;
        auto gmnd = linked ? (*linked < shape.container.links.size() ? assets.byKey(shape.container.links[*linked]) : std::nullopt)
                           : assets.byName(kGmnd, shape.geometryNodes[i]);
        if (!gmnd) {
            continue;
        }
        for (const auto& l : sg::parseContainer(*gmnd).links) {
            if (l.type == kGmdc) {
                if (auto bytes = assets.byKey(l)) {
                    return MeshSource{std::move(*gmnd), std::move(*bytes)};
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<sg::Mesh> shapeMesh(Assets& assets, const sg::Link& link, std::size_t from) {
    const auto source = shapeMeshSource(assets, link, from);
    return source ? std::optional(sg::parseMesh(source->mesh)) : std::nullopt;
}

// A mask point's weight is its vertex colour's alpha.
FaceMasks faceRegionMasks(Assets& assets, std::uint32_t age) {
    FaceMasks masks;
    assets.forEachSkinResource(kFaceRegion, [&](const sg::Link& key, const std::vector<std::uint8_t>& bytes) {
        try {
            const auto p = propset::parse(bytes);
            const auto name = p.find("name");
            const auto ages = p.find("age");
            if (name == p.end() || ages == p.end() || !(std::strtoul(ages->second.c_str(), nullptr, 10) & age) ||
                masks.contains(name->second)) {
                return;
            }
            const auto refs = assets.skinResource({reflist::kType, key.group, key.instance, key.instanceHigh});
            if (!refs) {
                return;
            }
            for (const auto& l : reflist::parse(*refs)) {
                if (l.type != kShpe) {
                    continue;
                }
                const auto mesh = shapeMesh(assets, l);
                if (!mesh) {
                    break;
                }
                masks[name->second] = maskPoints(*mesh);
                break;
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("face: a face region that can't be read is left out: ") + ex.what());
        }
    });
    return masks;
}

namespace {

// The face pairs, in the order the blend takes their regions (FaceInfo).
std::vector<FacePair> facePairs(Assets& assets) {
    std::vector<FacePair> pairs;
    assets.forEachSkinResource(kFaceInfo, [&](const sg::Link&, const std::vector<std::uint8_t>& bytes) {
        if (!pairs.empty()) {
            return;
        }
        try {
            pairs = readFacePairs(bytes);
        } catch (const std::exception& ex) {
            pairs.clear();
            diag::warnOnce(std::string("newborn face: the face pairs can't be read: ") + ex.what());
        }
    });
    return pairs;
}

// What a newborn's face is blended from.
struct Blend {
    std::optional<faceshape::FaceShape> a, b;
    std::vector<std::pair<std::string, bool>> picks;
    std::shared_ptr<NewbornFaceData> data;
};

void blend(Assets& assets, sg::Mesh& mesh, Blend& from) {
    if (!blendsBabyFace(from.a, from.b, from.picks)) {
        return;
    }
    auto& data = *from.data;
    std::call_once(data.read, [&] {
        data.masks = faceRegionMasks(assets, kBabyAgeFlag);
        data.pairs = facePairs(assets);
    });
    blendBabyFace(mesh, from.a, from.b, from.picks, data.masks, data.pairs);
}

} // namespace

MeshEdit newbornFaceEdit(Assets& assets, std::shared_ptr<NewbornFaceData> data, std::string key, std::optional<faceshape::FaceShape> a,
                         std::optional<faceshape::FaceShape> b, std::vector<std::pair<std::string, bool>> picks, std::uint32_t gender,
                         std::string skinTone) {
    auto from = std::make_shared<Blend>(Blend{std::move(a), std::move(b), std::move(picks), data ? std::move(data) : std::make_shared<NewbornFaceData>()});
    MeshEdit edit{std::move(key), [&assets, from](sg::Mesh& mesh) { blend(assets, mesh, *from); }};
    if (gender != 0) {
        edit.coarse = [&assets, from, shapeGender = static_cast<std::uint8_t>(gender == 1 ? 1 : 0), tone = std::move(skinTone)] {
            constexpr std::uint8_t kBaby = 5;
            const auto face = blendsBabyFace(from->a, from->b, from->picks)
                                  ? newbornFaceVertices(assets, *from->a, *from->b, from->picks, tone, kBaby, shapeGender, true)
                                  : std::nullopt;
            return farFaceMesh(assets, tone, kBaby, shapeGender, face);
        };
    }
    return edit;
}

namespace {

template <typename File>
std::optional<faceshape::FaceShape> readFaceShape(const File& characterFile, SavedShape which) {
    constexpr std::uint32_t kOwnShape = 1, kSurgeryShape = 2;
    try {
        dbpf::Package package{characterFile};
        const auto read = [&](std::uint32_t instance) -> std::optional<faceshape::FaceShape> {
            for (const auto& e : package.entries()) {
                if (e.key.type == faceshape::kType && e.key.instance == instance) {
                    return faceshape::parse(package.read(e));
                }
            }
            return std::nullopt;
        };
        auto shape = which == SavedShape::Worn ? read(kSurgeryShape) : std::nullopt;
        if (!shape) {
            shape = read(kOwnShape);
        }
        // Such a shape doesn't show the face the Sim wears, but its child can still be made.
        if (which == SavedShape::Worn && shape && !shape->hasCoordinates()) {
            diag::warnOnce("a Sim's face shape is of version 1 or 2, so its face can't be changed");
            return std::nullopt;
        }
        return shape;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("a Sim's face shape can't be read: ") + ex.what());
    }
    return std::nullopt;
}

} // namespace

std::optional<faceshape::FaceShape> faceShapeOf(const std::filesystem::path& characterFile, SavedShape which) {
    return readFaceShape(characterFile, which);
}

std::optional<faceshape::FaceShape> faceShapeOf(std::span<const std::uint8_t> characterFile, SavedShape which) {
    return readFaceShape(characterFile, which);
}

} // namespace ts2::scene
