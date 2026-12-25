#include "scene/cas_picture.hpp"

#include "scene/assets.hpp"
#include "scene/object_lights.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace ts2::scene {

namespace {

namespace sg = scenegraph;

constexpr std::uint32_t kCres = 0xE519C933;
constexpr std::uint32_t kToddler = 1, kChild = 2, kTeen = 4;
// Lit as Sim portraits are: half the Sim material's 0.8, then doubled.
constexpr float kThumbnailScale = 0.4f;

using Quat = std::array<float, 4>;  // x, y, z, w
using Vec = std::array<float, 3>;

Quat times(const Quat& a, const Quat& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

Vec turned(const Quat& q, const Vec& v) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {(1 - 2 * (y * y + z * z)) * v[0] + 2 * (x * y - w * z) * v[1] + 2 * (x * z + w * y) * v[2],
            2 * (x * y + w * z) * v[0] + (1 - 2 * (x * x + z * z)) * v[1] + 2 * (y * z - w * x) * v[2],
            2 * (x * z - w * y) * v[0] + 2 * (y * z + w * x) * v[1] + (1 - 2 * (x * x + y * y)) * v[2]};
}

std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Each node's turn in the model: its own after its parents'. Nodes no parent reaches keep their own.
std::vector<Quat> worldTurns(const sg::ResourceNode& tree) {
    std::vector<int> parent(tree.nodes.size(), -1);
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        for (const auto c : tree.nodes[i].children) {
            if (c < parent.size() && c != i && parent[c] < 0) {
                parent[c] = static_cast<int>(i);
            }
        }
    }
    std::vector<Quat> out(tree.nodes.size());
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        Quat q = tree.nodes[i].rotation;
        // A chain can't be longer than the tree, which also stops a loop.
        int p = parent[i];
        for (std::size_t steps = 0; p >= 0 && steps < tree.nodes.size(); ++steps) {
            q = times(tree.nodes[static_cast<std::size_t>(p)].rotation, q);
            p = parent[static_cast<std::size_t>(p)];
        }
        out[i] = q;
    }
    return out;
}

// Adds the lights of light rig `rig` (a model of light nodes) to `into`, with the light files'
// settings over each light's own.
void addRigLights(const sg::ResourceNode& rig, const std::vector<sg::LightResource>& rigLights, const content::Lighting& lighting,
                  ObjectLighting& into) {
    std::map<std::string, const sg::LightResource*> own;
    for (const auto& l : rigLights) {
        own.emplace(lowered(l.name), &l);
    }
    const auto turns = worldTurns(rig);
    for (std::size_t i = 0; i < rig.nodes.size(); ++i) {
        const auto& node = rig.nodes[i];
        const std::string name = lowered(node.name);
        const auto it = own.find(name);
        if (node.kind != sg::SceneNode::Kind::LightRef || it == own.end()) {
            continue;
        }
        // The game draws Create-A-Sim part pictures without their rig's light from below, for a reason not known yet.
        if (name == "casthumb_z") {
            continue;
        }
        const auto* attrs = lighting.light(node.name);
        const float intensity = attrs && attrs->intensity ? *attrs->intensity : it->second->intensity;
        const Vec color = attrs && attrs->color ? *attrs->color : it->second->color;
        if (intensity <= 0) {
            continue;
        }
        const Vec shine{color[0] * intensity, color[1] * intensity, color[2] * intensity};
        if (it->second->kind == "cAmbientLight") {
            for (int k = 0; k < 3; ++k) {
                into.ambient[k] += shine[k];
            }
        } else if (it->second->kind == "cDirectionalLight") {
            // A directional light shines along its node's -z, so toward it is +z.
            ObjectLighting::Light light;
            light.direction = turned(turns[i], {0, 0, 1});
            light.color = shine;
            into.lights.push_back(light);
        }
    }
}

} // namespace

PictureAge pictureAge(std::uint32_t age) {
    return age == kToddler ? PictureAge::Toddler : age == kChild ? PictureAge::Child : age == kTeen ? PictureAge::Teen : PictureAge::Adult;
}

std::string picturePose(PictureAge age) {
    return age == PictureAge::Toddler ? "p-CAS-clothingPose" : age == PictureAge::Child ? "c-pose-neutral-stand-CAS" : "a-pose-neutral-stand-CAS";
}

std::optional<PictureView> pictureView(const sg::ResourceNode& cameraNode, const sg::ResourceNode& rig,
                                       const std::vector<sg::LightResource>& rigLights, const content::Lighting& lighting) {
    const auto camera = std::find_if(cameraNode.nodes.begin(), cameraNode.nodes.end(), [](const sg::SceneNode& n) { return n.lens.has_value(); });
    if (camera == cameraNode.nodes.end()) {
        return std::nullopt;
    }
    // The camera looks along its own y, its z up.
    const Quat turn = worldTurns(cameraNode)[static_cast<std::size_t>(camera - cameraNode.nodes.begin())];
    const Vec ahead = turned(turn, {0, 1, 0});
    PictureView v;
    v.eye = camera->translation;
    v.target = {v.eye[0] + ahead[0], v.eye[1] + ahead[1], v.eye[2] + ahead[2]};
    v.up = turned(turn, {0, 0, 1});
    v.fovY = camera->lens->fovY;
    v.nearPlane = camera->lens->nearPlane;
    v.farPlane = camera->lens->farPlane;
    v.lighting.thumbnailScale = kThumbnailScale;
    addRigLights(rig, rigLights, lighting, v.lighting);
    return v;
}

namespace {
constexpr std::uint32_t kTopOnly = 0x04, kBottomOnly = 0x10;
} // namespace

std::string clothingPictureShot(std::uint32_t parts) {
    return parts == kTopOnly ? "clothes_tops_square" : parts == kBottomOnly ? "clothes_bottoms_cropH" : "clothes_fullbody_cropH";
}

std::string overlayPictureShot(std::uint32_t subtype, std::uint32_t bin) {
    constexpr std::uint32_t kEyebrows = 1, kJewelry = 8;
    if (subtype == kEyebrows) {
        return "face_brow_square";
    }
    if (subtype == kJewelry) {
        switch (bin) {
        case 0x32: return "face_earring_left_square";
        case 0x33: return "face_earring_right_square";
        case 0x34: return "necklace_square";
        case 0x35: case 0x3A: case 0x3D: case 0x3F: return "hand_left_square";
        case 0x36: case 0x3B: case 0x3C: case 0x3E: case 0x40: return "hand_right_square";
        default: break;
        }
    }
    return "face_fullFace_cropH";
}

std::string clothingPicturePose(PictureAge age, std::uint32_t parts) {
    if (age == PictureAge::Toddler || parts != kBottomOnly) {
        return picturePose(age);
    }
    return age == PictureAge::Child ? "c-CAS-lowerBody-pose" : "a-CAS-lowerBody-pose";
}

std::optional<PictureView> hairPictureView(Assets& assets, PictureAge age) {
    return casPictureView(assets, age, "face_hair_square");
}

namespace {

std::optional<PictureView> pictureViewOf(Assets& assets, const std::string& who, const std::string& shot) {
    const std::string rigName = "casThumbnailCameras2";
    const std::string camera = rigName + "_camera_thumbnail_" + who + "_" + shot + "Shape_cres";
    const auto cameraData = assets.byName(kCres, camera);
    const auto rigData = assets.byName(kCres, rigName + "_cres");
    if (!cameraData || !rigData) {
        return std::nullopt;
    }
    try {
        const auto cameraNode = sg::parseResourceNode(*cameraData);
        const auto rig = sg::parseResourceNode(*rigData);
        std::vector<sg::LightResource> lights;
        for (const auto& link : rig.container.links) {
            if ((link.type & 0xFFFFFF00u) != 0xC9C81B00u) {
                continue;  // not a light resource
            }
            if (const auto data = assets.byKey(link)) {
                try {
                    lights.push_back(sg::parseLight(*data));
                } catch (const std::exception&) {
                    // A light that can't be read is left out.
                }
            }
        }
        return pictureView(cameraNode, rig, lights, assets.lighting());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

constexpr std::uint32_t kSmallDog = 4, kCat = 8;

} // namespace

std::optional<PictureView> casPictureView(Assets& assets, PictureAge age, const std::string& shot) {
    static constexpr const char* kAgeWords[] = {"toddler", "child", "teen", "adult"};
    return pictureViewOf(assets, kAgeWords[static_cast<int>(age)], shot);
}

std::optional<PictureView> petPictureView(Assets& assets, std::uint32_t species, const std::string& shot) {
    return pictureViewOf(assets, species == kCat ? "cat" : species == kSmallDog ? "smalldog" : "dog", shot);
}

std::string petStandPose(std::uint32_t species) {
    return species == kCat ? "f-neutral-pose-stand" : species == kSmallDog ? "l-idle-stand-pose" : "d-pose-neutral-stand";
}

std::string petPicturePose(std::uint32_t species) {
    return species == kCat ? "f-neutral-pose-stand" : species == kSmallDog ? "l-idle-stand-pose" : "d-pose-neutral-stand";
}

namespace {

// The lights of a model's light nodes, read from the light resources it links.
std::vector<sg::LightResource> rigLights(Assets& assets, const sg::ResourceNode& rig) {
    std::vector<sg::LightResource> lights;
    for (const auto& link : rig.container.links) {
        if ((link.type & 0xFFFFFF00u) != 0xC9C81B00u) {
            continue;  // not a light resource
        }
        if (const auto data = assets.byKey(link)) {
            try {
                lights.push_back(sg::parseLight(*data));
            } catch (const std::exception&) {
                // A light that can't be read is left out.
            }
        }
    }
    return lights;
}

// A node's place in its model: its own after its parents'. A chain can't be longer than the tree.
Transform placeInModel(const sg::ResourceNode& tree, std::size_t node) {
    std::vector<int> parent(tree.nodes.size(), -1);
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        for (const auto c : tree.nodes[i].children) {
            if (c < parent.size() && c != i && parent[c] < 0) {
                parent[c] = static_cast<int>(i);
            }
        }
    }
    Transform place = Transform::of(tree.nodes[node].translation, tree.nodes[node].rotation);
    int p = parent[node];
    for (std::size_t steps = 0; p >= 0 && steps < tree.nodes.size(); ++steps) {
        const auto& n = tree.nodes[static_cast<std::size_t>(p)];
        place = Transform::of(n.translation, n.rotation) * place;
        p = parent[static_cast<std::size_t>(p)];
    }
    return place;
}

// How the camera of a catalog picture stands to the box it fits.
struct PictureStand {
    float turn = 0, tilt = 0;            // degrees
    float away = 1;                      // times the distance that fits the box
    float nearShare = 0, farShare = 0;   // the near and far planes' shares of that distance
};

// Adds the lights an object picture gets to `into`: the "Thumbnails" light rig's four brightest, by the
// length of their colour, brightest first. Its mirror glass shows the blue the game's mirror material
// gives pictures. False when the rig can't be read.
bool addObjectPictureLights(Assets& assets, ObjectLighting& into) {
    constexpr std::size_t kPictureLights = 4;
    constexpr std::array<float, 3> kPictureGlass{0.5f, 0.6f, 0.75f};
    into.glassColor = kPictureGlass;
    const auto rigData = assets.byName(kCres, "Thumbnails_cres");
    if (!rigData) {
        return false;
    }
    try {
        const auto rig = sg::parseResourceNode(*rigData);
        addRigLights(rig, rigLights(assets, rig), assets.lighting(), into);
    } catch (const std::exception&) {
        return false;
    }
    const auto strength = [](const ObjectLighting::Light& l) { return l.color[0] * l.color[0] + l.color[1] * l.color[1] + l.color[2] * l.color[2]; };
    std::stable_sort(into.lights.begin(), into.lights.end(), [&](const auto& a, const auto& b) { return strength(a) > strength(b); });
    if (into.lights.size() > kPictureLights) {
        into.lights.resize(kPictureLights);
    }
    return true;
}

std::optional<PictureView> fittedView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high, const PictureStand& stand) {
    // The game's thumbnail camera: 20 degrees from top to bottom.
    constexpr float kFovY = 0.34906585f;
    constexpr float kDegrees = 3.14159265f / 180;
    constexpr float kNearest = 0.01f;  // the camera never comes nearer than this
    if (!(low[0] <= high[0] && low[1] <= high[1] && low[2] <= high[2])) {
        return std::nullopt;
    }
    PictureView v;
    if (!addObjectPictureLights(assets, v.lighting)) {
        return std::nullopt;
    }
    low[2] = std::max(low[2], 0.0f);
    high[2] = std::max(high[2], low[2]);
    const Vec size{high[0] - low[0], high[1] - low[1], high[2] - low[2]};
    const Vec centre{low[0] + size[0] / 2, low[1] + size[1] / 2, low[2] + size[2] / 2};
    // The width fits the picture, or the height when the object is taller than wide. The camera
    // stands back that far plus half the box's depth.
    const float fitted = size[0] / size[2] < 1 ? size[2] : size[0];
    const float distance = std::max(fitted / (2 * std::tan(kFovY / 2)), kNearest);
    const float back = size[1] / 2 + distance;
    const float yawed = -stand.turn * kDegrees, tilted = -stand.tilt * kDegrees;
    const Quat yaw{0, 0, std::sin(yawed / 2), std::cos(yawed / 2)};
    const Quat tilt{std::sin(tilted / 2), 0, 0, std::cos(tilted / 2)};
    // The camera looks along its own y, its z up.
    const Quat turn = times(yaw, tilt);
    const Vec ahead = turned(turn, {0, 1, 0});
    const float off = back * stand.away;
    v.target = centre;
    v.eye = {centre[0] - ahead[0] * off, centre[1] - ahead[1] * off, centre[2] - ahead[2] * off};
    v.up = turned(turn, {0, 0, 1});
    v.fovY = kFovY;
    v.nearPlane = distance * stand.nearShare;
    v.farPlane = back * stand.farShare;
    return v;
}

} // namespace

namespace {

// The spot lights of stage `stage`, with the light files' settings over each light's own.
std::vector<ObjectLighting::Light> stageSpots(const sg::ResourceNode& stage, const std::vector<sg::LightResource>& own, const content::Lighting& lighting) {
    constexpr float kRadians = 3.14159265f / 180;
    std::vector<objectlights::LampLight> lamps;
    for (std::size_t i = 0; i < stage.nodes.size(); ++i) {
        const auto& node = stage.nodes[i];
        const auto light = std::ranges::find_if(own, [&](const auto& l) { return l.kind == "cSpotLight" && lowered(l.name) == lowered(node.name); });
        if (node.kind != sg::SceneNode::Kind::LightRef || light == own.end()) {
            continue;
        }
        const auto* set = lighting.light(node.name);
        const Transform place = placeInModel(stage, i);
        objectlights::LampLight lamp;
        lamp.spot = true;
        place.apply(lamp.position.data(), true);
        place.apply(lamp.axis.data(), false);
        const float intensity = set && set->intensity ? *set->intensity : light->intensity;
        lamp.color = set && set->color ? *set->color : light->color;
        for (float& c : lamp.color) {
            c *= intensity;
        }
        lamp.falloff = set && set->falloffRate ? *set->falloffRate : light->falloffRate;
        lamp.coneAngle = set && set->coneAngle ? *set->coneAngle * kRadians : light->coneAngle;
        lamp.conePenumbra = set && set->conePenumbra ? *set->conePenumbra * kRadians : light->conePenumbra;
        lamps.push_back(lamp);
    }
    std::vector<ObjectLighting::Light> out;
    for (auto& p : objectlights::pointLights({}, lamps, lighting.number("lightRangeCutoff", 0.275f))) {
        p.light.softReach = false;
        out.push_back(p.light);
    }
    return out;
}

// Stage model `stageName` seen from camera model `camera`, its slots the nodes named `mark` and a number.
std::optional<FamilyPictureStage> pictureStage(Assets& assets, const std::string& stageName, const std::string& camera, const std::string& mark, bool spots) {
    const auto stageData = assets.byName(kCres, stageName + "_cres");
    const auto cameraData = assets.byName(kCres, stageName + "_camera_thumbnail_" + camera + "Shape_cres");
    if (!stageData || !cameraData) {
        return std::nullopt;
    }
    try {
        const auto stage = sg::parseResourceNode(*stageData);
        const auto cameraNode = sg::parseResourceNode(*cameraData);
        const auto lights = rigLights(assets, stage);
        auto view = pictureView(cameraNode, stage, lights, assets.lighting());
        if (!view) {
            return std::nullopt;
        }
        FamilyPictureStage out;
        out.view = *view;
        if (spots) {
            out.view.lighting.lights = stageSpots(stage, lights, assets.lighting());
        }
        for (std::size_t i = 0; i < stage.nodes.size(); ++i) {
            const std::string name = lowered(stage.nodes[i].name);
            if (name.size() > mark.size() && name.compare(0, mark.size(), mark) == 0) {
                const std::string number = name.substr(mark.size());
                if (number.size() <= 2 && std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                    out.slots.emplace(std::stoi(number), placeInModel(stage, i));
                }
            }
        }
        return out;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

std::optional<FamilyPictureStage> familyPictureStage(Assets& assets, const std::string& camera) {
    return pictureStage(assets, "casNeighborhoodPose", "casNeighborhoodPose_" + camera, "simmark_", false);
}

std::optional<FamilyPictureStage> photoBoothStage(Assets& assets) {
    return pictureStage(assets, kBoothBackdrop, kBoothBackdrop, "photoboothbackdrop_slot_", true);
}

std::string photoBoothPose(BoothMood mood, int number, int slot, bool child, bool vampire) {
    const std::string age = child ? "c" : "a";
    const bool alone = slot == 3;
    const std::string who = alone ? age : age + "2" + age;
    const std::string kind = mood == BoothMood::Romantic ? "romantic" : mood == BoothMood::Goofy ? "goofy" : alone && vampire ? "vampire" : "normal";
    return who + "-photoBooth-pose-" + kind + "-0" + std::to_string(number) + (alone ? "" : slot == 1 ? "-simA" : "-simB");
}

std::optional<PictureView> objectPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high) {
    return fittedView(assets, low, high, {.turn = 160, .tilt = 30, .nearShare = 0.8f, .farShare = 1.2f});
}

std::optional<PictureView> awningPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high) {
    return fittedView(assets, low, high, {.turn = 150, .tilt = 25, .away = 1.1f, .nearShare = 0.2f, .farShare = 2.4f});
}

std::optional<PictureView> dormerPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high) {
    return fittedView(assets, low, high, {.turn = 90, .tilt = 10, .nearShare = 0.8f, .farShare = 1.2f});
}

std::optional<PictureView> platformPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high, bool diagonal) {
    return fittedView(assets, low, high, {.turn = diagonal ? 45.0f : 0.0f, .tilt = 36, .nearShare = 0.2f, .farShare = 2.4f});
}

std::optional<PictureView> objectPictureView(Assets& assets, const std::string& camera) {
    const auto cameraData = assets.byName(kCres, camera);
    if (!cameraData) {
        return std::nullopt;
    }
    try {
        const auto cameraNode = sg::parseResourceNode(*cameraData);
        const auto lens = std::find_if(cameraNode.nodes.begin(), cameraNode.nodes.end(), [](const sg::SceneNode& n) { return n.lens.has_value(); });
        if (lens == cameraNode.nodes.end()) {
            return std::nullopt;
        }
        // The camera looks along its own y, its z up.
        const Quat turn = worldTurns(cameraNode)[static_cast<std::size_t>(lens - cameraNode.nodes.begin())];
        const Vec ahead = turned(turn, {0, 1, 0});
        PictureView v;
        v.eye = lens->translation;
        v.target = {v.eye[0] + ahead[0], v.eye[1] + ahead[1], v.eye[2] + ahead[2]};
        v.up = turned(turn, {0, 0, 1});
        v.fovY = lens->lens->fovY;
        v.nearPlane = lens->lens->nearPlane;
        v.farPlane = lens->lens->farPlane;
        if (!addObjectPictureLights(assets, v.lighting)) {
            return std::nullopt;
        }
        return v;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<PictureView> modelPictureView(Assets& assets, const std::string& model, std::array<float, 3> low, std::array<float, 3> high) {
    if (const auto cres = assets.byName(kCres, model)) {
        try {
            for (const auto& list : sg::parseDataLists(*cres)) {
                if (list.name != "thumbnailExtension" || list.items.empty() || list.items.front().name.empty()) {
                    continue;
                }
                std::string camera = list.items.front().name;
                if (!lower(camera).ends_with("_cres")) {
                    camera += "_cres";
                }
                if (auto view = objectPictureView(assets, camera)) {
                    return view;
                }
            }
        } catch (const std::exception&) {
            // A model whose lists can't be read gets the usual camera.
        }
    }
    return objectPictureView(assets, low, high);
}

} // namespace ts2::scene
