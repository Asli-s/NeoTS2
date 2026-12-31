#include "test_support.hpp"

#include "scene/mesh_parts.hpp"
#include "scene/part_pictures.hpp"

#include <chrono>
#include <limits>

namespace {

using namespace ts2::scene;
using Rgb = std::array<std::uint8_t, 3>;

constexpr Rgb kWhite{255, 255, 255}, kRed{220, 20, 20}, kBlue{20, 20, 220};
constexpr std::uint32_t kSide = 64;

struct Patch {
    float left, top, right, bottom;
};

Image picture(const std::vector<std::pair<Patch, Rgb>>& patches, std::uint32_t width = kSide, std::uint32_t height = kSide) {
    Image image;
    image.width = width;
    image.height = height;
    image.rgba.assign(std::size_t{width} * height * 4, 255);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width), v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
            for (const auto& [at, colour] : patches) {
                if (u >= at.left && u < at.right && v >= at.top && v < at.bottom) {
                    std::copy(colour.begin(), colour.end(), &image.rgba[(std::size_t{y} * width + x) * 4]);
                }
            }
        }
    }
    return image;
}

Primitive primitive(const std::string& group, int shape = 0) {
    Primitive p;
    p.group = group;
    p.shape = shape;
    return p;
}

void addBox(Primitive& p, const std::array<float, 3>& low, const std::array<float, 3>& high, const Patch& patch) {
    const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
    for (std::uint32_t i = 0; i < 8; ++i) {
        for (std::uint32_t k = 0; k < 3; ++k) {
            p.positions.push_back((i >> k & 1) != 0 ? high[k] : low[k]);
        }
        p.uvs.push_back((i & 1) != 0 ? patch.right : patch.left);
        p.uvs.push_back((i >> 1 & 1) != ((i >> 2) & 1) ? patch.bottom : patch.top);
    }
    for (const std::uint32_t i : {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5}) {
        p.indices.push_back(first + i);
    }
}

MeshParts partsOf(const Mesh& mesh, const std::vector<PartTexture>& textures) {
    const PlacedMesh placed{&mesh, {}, {}};
    return findParts({&placed, 1}, textures);
}

std::uint8_t partAt(const PartMap& map, float u, float v) {
    return map.part[static_cast<std::size_t>(v * static_cast<float>(map.height)) * map.width + static_cast<std::size_t>(u * static_cast<float>(map.width))];
}

constexpr Patch kLeft{0.05f, 0.05f, 0.4f, 0.95f}, kRight{0.6f, 0.05f, 0.95f, 0.95f};

void separateBoxesArePartsLargestFirst() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}, {{0.5f, 0, 1, 1}, kBlue}});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {0, 0, 0}, {0.4f, 0.4f, 0.4f}, kLeft);
    addBox(mesh.primitives[0], {0.6f, 0, 0}, {1.6f, 1, 1}, kRight);
    mesh.primitives.push_back(primitive("glass"));
    addBox(mesh.primitives[1], {-1, 0, 0}, {-0.5f, 0.5f, 0.5f}, kLeft);
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == 2 && parts.parts[0].area > parts.parts[1].area);
    CHECK(std::fabs(parts.parts[0].area - 6) < 0.01f && parts.parts[0].texture == 0);
    CHECK(parts.ofTriangle.size() == 1 && parts.ofTriangle[0].size() == 2 && parts.ofTriangle[0][0].size() == 24);
    CHECK(parts.ofTriangle[0][0][0] == 1 && parts.ofTriangle[0][0][12] == 0);
    CHECK(std::ranges::all_of(parts.ofTriangle[0][1], [](std::uint8_t part) { return part == kNoPart; }));
    CHECK(partAt(parts.maps[0], 0.2f, 0.5f) == 1 && partAt(parts.maps[0], 0.8f, 0.5f) == 0);
}

void sharedTexelsStayTogether() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {0, 0, 0}, {0.4f, 0.4f, 0.4f}, kLeft);
    addBox(mesh.primitives[0], {0.6f, 0, 0}, {1.6f, 1, 1}, {0.3f, 0.05f, 0.9f, 0.95f});
    CHECK(partsOf(mesh, {{"wood", &image}}).parts.size() == 1);
}

void equalPiecesAreOnePart() {
    const Image image = picture({{{0, 0, 1, 0.5f}, kRed}});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {-0.1f, -0.1f, 0.6f}, {1.1f, 1.1f, 0.7f}, {0.05f, 0.05f, 0.95f, 0.4f});
    for (int leg = 0; leg < 4; ++leg) {
        const float x = leg % 2 == 0 ? 0.0f : 0.8f, y = leg < 2 ? 0.0f : 0.8f, u = 0.05f + 0.25f * static_cast<float>(leg);
        addBox(mesh.primitives[0], {x, y, 0}, {x + 0.15f, y + 0.15f, 0.5f}, {u, 0.6f, u + 0.1f, 0.9f});
    }
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == 2);
    CHECK(parts.ofTriangle[0][0][12] == 1 && parts.ofTriangle[0][0][24] == 1 && parts.ofTriangle[0][0][59] == 1);
}

void smallPiecesOfOneColourAreOneDetail() {
    const Image image = picture({{{0, 0, 1, 0.5f}, kRed}, {{0, 0.5f, 0.5f, 1}, kBlue}, {{0.5f, 0.5f, 1, 1}, {215, 25, 20}}});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    Primitive& p = mesh.primitives[0];
    addBox(p, {0, 0, 0}, {1, 1, 1}, {0.05f, 0.05f, 0.95f, 0.4f});
    addBox(p, {0.1f, 1.01f, 0.5f}, {0.2f, 1.1f, 0.6f}, {0.05f, 0.6f, 0.15f, 0.7f});
    addBox(p, {0.5f, 1.01f, 0.2f}, {0.65f, 1.1f, 0.3f}, {0.3f, 0.6f, 0.4f, 0.7f});
    addBox(p, {0.7f, 1.01f, 0.7f}, {0.8f, 1.1f, 0.75f}, {0.6f, 0.6f, 0.7f, 0.7f});
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == 2);
    CHECK(parts.ofTriangle[0][0][12] == 1 && parts.ofTriangle[0][0][24] == 1 && parts.ofTriangle[0][0][36] == 0);
}

void noMoreThanEightParts() {
    std::vector<std::pair<Patch, Rgb>> patches;
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    for (int i = 0; i < 16; ++i) {
        const float x = static_cast<float>(i % 4), z = static_cast<float>(i / 4), size = 0.5f + 0.02f * static_cast<float>(i);
        patches.push_back({{x / 4, z / 4, (x + 1) / 4, (z + 1) / 4}, {static_cast<std::uint8_t>(i * 80), static_cast<std::uint8_t>(i * 50 + 9), static_cast<std::uint8_t>(i * 130)}});
        addBox(mesh.primitives[0], {x, 0, z}, {x + size, 0.5f, z + size}, {x / 4 + 0.05f, z / 4 + 0.05f, x / 4 + 0.2f, z / 4 + 0.2f});
    }
    const Image image = picture(patches);
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == kMostParts);
    float area = 0;
    for (std::size_t i = 0; i < parts.parts.size(); ++i) {
        area += parts.parts[i].area;
        CHECK(i == 0 || parts.parts[i].area <= parts.parts[i - 1].area);
    }
    float whole = 0;
    for (int i = 0; i < 16; ++i) {
        const float size = 0.5f + 0.02f * static_cast<float>(i);
        whole += 2 * size * size + 2 * size;
    }
    CHECK(std::fabs(area - whole) < 0.01f);
}

void partsStayInTheirTexture() {
    const Image one = picture({{{0, 0, 1, 1}, kRed}}), other = picture({{{0, 0, 1, 1}, kRed}}, 32, 128);
    Mesh mesh;
    mesh.primitives = {primitive("wood"), primitive("cloth")};
    addBox(mesh.primitives[0], {0, 0, 0}, {1, 1, 1}, kLeft);
    addBox(mesh.primitives[1], {0, 0, 1}, {1, 1, 1.2f}, kLeft);
    const MeshParts parts = partsOf(mesh, {{"cloth", &other}, {"wood", &one}});
    CHECK(parts.parts.size() == 2 && parts.parts[0].texture == 1 && parts.parts[1].texture == 0);
    CHECK(parts.maps.size() == 2 && parts.maps[0].width == 32 && parts.maps[0].height == 128 && parts.maps[0].part.size() == 32 * 128);
}

void shapesAreNotWelded() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}, {{0.5f, 0, 1, 1}, {200, 30, 20}}});
    const auto count = [&](int secondShape) {
        Mesh mesh;
        mesh.primitives = {primitive("wood"), primitive("wood", secondShape)};
        addBox(mesh.primitives[0], {0, 0, 0}, {1, 1, 1}, kLeft);
        addBox(mesh.primitives[1], {0, 1, 0}, {1, 1.2f, 1}, kRight);
        return partsOf(mesh, {{"wood", &image}}).parts.size();
    };
    CHECK(count(0) == 1);
    CHECK(count(1) == 2);
}

void tilesOfAnObjectShareParts() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}, {{0.5f, 0, 1, 1}, kBlue}});
    Mesh left, right;
    left.primitives.push_back(primitive("wood"));
    addBox(left.primitives[0], {0, 0, 0}, {0.9f, 0.9f, 0.3f}, kLeft);
    addBox(left.primitives[0], {0, 0, 0.4f}, {0.9f, 0.9f, 1.3f}, kRight);
    right.primitives.push_back(primitive("wood"));
    addBox(right.primitives[0], {0, 0, 0}, {0.9f, 0.9f, 0.3f}, kLeft);
    const std::array<PlacedMesh, 3> tiles{PlacedMesh{&left, {}, {}}, PlacedMesh{}, PlacedMesh{&right, Transform::at(1, 0, 0, 0), {}}};
    const std::vector<PartTexture> textures{{"wood", &image}};
    const MeshParts parts = findParts(tiles, textures);
    CHECK(parts.parts.size() == 2 && parts.ofTriangle.size() == 3 && parts.ofTriangle[1].empty());
    CHECK(parts.ofTriangle[0][0][0] == parts.ofTriangle[2][0][0] && parts.ofTriangle[0][0][0] != parts.ofTriangle[0][0][12]);
    CHECK(partPictures(tiles, parts, 32, kBlue, kWhite).size() == 2);
}

void texelsNearAPartTakeIt() {
    const Image image = picture({});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {0, 0, 0}, {1, 1, 1}, {0.25f, 0.25f, 0.5f, 0.5f});
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    const PartMap& map = parts.maps[0];
    const auto at = [](std::size_t x, std::size_t y) { return y * kSide + x; };
    CHECK(map.covered[at(20, 20)] && map.part[at(20, 20)] == 0);
    CHECK(!map.covered[at(39, 20)] && map.part[at(39, 20)] == 0);
    CHECK(!map.covered[at(41, 20)] && map.part[at(41, 20)] == kNoPart);
    CHECK(map.part[at(8, 8)] == 0 && map.part[at(7, 20)] == kNoPart);
    const auto covered = std::ranges::count(map.covered, true);
    CHECK(covered >= 16 * 16 && covered <= 16 * 16 + 4);
}

void hiddenPiecesJoinAnother() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}, {{0.5f, 0, 1, 1}, kBlue}}), other = picture({});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {0, 0, 0}, {1, 1, 1}, kLeft);
    addBox(mesh.primitives[0], {0.2f, 0.2f, 0.2f}, {0.8f, 0.8f, 0.8f}, kRight);
    mesh.primitives.push_back(primitive("inside"));
    addBox(mesh.primitives[1], {0.3f, 0.3f, 0.3f}, {0.7f, 0.7f, 0.7f}, kLeft);
    const MeshParts parts = partsOf(mesh, {{"wood", &image}, {"inside", &other}});
    CHECK(parts.parts.size() == 1 && parts.ofTriangle[0][0][12] == 0 && parts.ofTriangle[0][1][0] == kNoPart);
    CHECK(partAt(parts.maps[0], 0.8f, 0.5f) == 0 && std::ranges::count(parts.maps[1].part, kNoPart) == kSide * kSide);
}

void holesAreNotDrawn() {
    Image image = picture({});
    for (std::size_t i = 0; i < image.rgba.size() / 2; i += 4) {
        image.rgba[i + 3] = 0;
    }
    Mesh mesh;
    mesh.primitives.push_back(primitive("lace"));
    Primitive& p = mesh.primitives[0];
    p.positions = {0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1};
    p.uvs = {0, 1, 1, 1, 0, 0, 1, 0};
    p.indices = {0, 1, 2, 1, 3, 2};
    const auto shape = [&](bool cutOut) {
        const PlacedMesh placed{&mesh, {}, {}};
        const std::vector<PartTexture> textures{{"lace", &image, cutOut}};
        const MeshParts parts = findParts({&placed, 1}, textures);
        CHECK(parts.maps[0].hole.size() == (cutOut ? std::size_t{kSide} * kSide : 0));
        const auto pictures = partPictures({&placed, 1}, parts, 32, kBlue, kWhite);
        CHECK(pictures.size() == 1);
        std::size_t filled = 0;
        for (std::size_t i = 3; !pictures.empty() && i < pictures[0].rgba.size(); i += 4) {
            filled += pictures[0].rgba[i] > 127;
        }
        return filled;
    };
    const std::size_t solid = shape(false), cut = shape(true);
    CHECK(solid > 500 && cut > 300 && cut < solid * 3 / 4);
}

void glassHidesNothing() {
    Scene scene;
    scene.images = {picture({{{0, 0, 1, 1}, kRed}}), picture({})};
    for (std::size_t i = 3; i < scene.images[1].rgba.size(); i += 4) {
        scene.images[1].rgba[i] = 60;
    }
    scene.materials.resize(3);
    scene.materials[0].image = 0;
    scene.materials[1].image = 1;
    scene.materials[1].alpha = AlphaMode::Blend;
    scene.materials[2].image = 0;
    scene.materials[2].alpha = AlphaMode::Blend;
    Mesh& mesh = scene.meshes.emplace_back();
    mesh.primitives = {primitive("wood"), primitive("glass"), primitive("cloth")};
    addBox(mesh.primitives[0], {0.2f, 0.2f, 0.2f}, {0.8f, 0.8f, 0.8f}, kLeft);
    addBox(mesh.primitives[1], {0, 0, 0}, {1, 1, 1}, kLeft);
    addBox(mesh.primitives[2], {0, 0, 1.1f}, {1, 1, 1.4f}, kLeft);
    for (int i = 0; i < 3; ++i) {
        mesh.primitives[static_cast<std::size_t>(i)].material = i;
    }
    const PlacedMesh placed = placeMesh(scene, 0, {});
    CHECK(placed.mesh == &mesh && placed.seeThrough == std::vector<bool>({false, true, false}));
    CHECK(placeMesh(scene, 1, {}).mesh == nullptr);
    const std::vector<PartTexture> textures{{"wood", &scene.images[0]}, {"glass", &scene.images[1]}};
    const MeshParts parts = findParts({&placed, 1}, textures);
    CHECK(parts.parts.size() == 2 && parts.parts[0].texture == 1 && parts.parts[1].texture == 0);
    CHECK(partsShown({&placed, 1}, parts) == std::vector<bool>({true, true}));
    PlacedMesh solid = placed;
    solid.seeThrough.clear();
    CHECK(findParts({&solid, 1}, textures).parts.size() == 1);
}

void brokenMeshesAreRead() {
    const Image image = picture({}), empty, halfRead = [] {
        Image i = picture({});
        i.rgba.resize(100);
        return i;
    }();
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    Primitive& p = mesh.primitives[0];
    addBox(p, {0, 0, 0}, {1, 1, 1}, kLeft);
    p.indices.insert(p.indices.end(), {0, 1, 900, 1, 1, 1, 0, 1});
    constexpr float kInfinite = std::numeric_limits<float>::infinity();
    p.positions.insert(p.positions.end(), {kInfinite, 0, 0, 1e30f, 0, 0, 0.5f, 0.5f, 2});
    p.uvs.insert(p.uvs.end(), {0, 0, 0, 0, std::numeric_limits<float>::quiet_NaN(), 1e20f});
    p.indices.insert(p.indices.end(), {1, 2, 8, 9, 1, 2, 3, 1, 10, 2, 3});
    p.normals = {1, 2, 3};
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == 1 && std::isfinite(parts.parts[0].area));
    CHECK(partsOf(mesh, {{"wood", &empty}, {"wood", &halfRead}, {"wood", nullptr}, {"none", &image}}).parts.empty());
    const PlacedMesh placed{&mesh, {}, {}};
    CHECK(partPictures({&placed, 1}, parts, 0, kBlue, kWhite).size() == 1);
    CHECK(partPictures({&placed, 1}, parts, 100000, kBlue, kWhite)[0].width == 512);
    Mesh facing = mesh;
    facing.primitives[0].normals.assign(facing.primitives[0].positions.size(), kInfinite);
    facing.primitives[0].normals[1] = std::numeric_limits<float>::quiet_NaN();
    const PlacedMesh unlit{&facing, {}, {}};
    CHECK(partPictures({&unlit, 1}, partsOf(facing, {{"wood", &image}}), 16, kBlue, kWhite).size() == 1);
    CHECK(partPictures({}, parts, 16, kBlue, kWhite).size() == 1 && partPictures({&placed, 1}, {}, 16, kBlue, kWhite).empty());
    CHECK(findParts(std::span<const PlacedMesh>{}, {}).parts.empty());
}

void repeatedTexturesEnd() {
    const Image image = picture({}, 1024, 1024);
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    std::mt19937 random(7);
    std::uniform_real_distribution<float> place(-2, 2), uv(-9000, 9000);
    for (std::uint32_t i = 0; i < 3000; ++i) {
        mesh.primitives[0].positions.insert(mesh.primitives[0].positions.end(), {place(random), place(random), place(random)});
        mesh.primitives[0].uvs.insert(mesh.primitives[0].uvs.end(), {uv(random), uv(random)});
        mesh.primitives[0].indices.push_back(i);
    }
    CHECK(partsOf(mesh, {{"wood", &image}}).parts.size() == 1);
}

void emptyRowsEnd() {
#if !defined(NDEBUG) || defined(__SANITIZE_ADDRESS__)
    constexpr std::chrono::seconds kLongest{150};
#else
    constexpr std::chrono::seconds kLongest{30};
#endif
    const Image image = picture({}, 1024, 1024);
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    Primitive& p = mesh.primitives[0];
    for (std::uint32_t i = 0; i < 300000; ++i) {
        const float at = static_cast<float>(i % 1000) / 1000, step = i % 3 == 1 ? 0.01f : 0.0f;
        p.positions.insert(p.positions.end(), {at + step, static_cast<float>(i / 1000) / 100, i % 3 == 2 ? 0.01f : 0.0f});
        p.uvs.insert(p.uvs.end(), {0.0001f, i % 3 == 0 ? 0.0f : 63.0f});
        p.indices.push_back(i);
    }
    const auto before = std::chrono::steady_clock::now();
    CHECK(partsOf(mesh, {{"wood", &image}}).parts.size() == 1);
    CHECK(std::chrono::steady_clock::now() - before < kLongest);
}

void picturesShowTheirPart() {
    const Image image = picture({{{0, 0, 0.5f, 1}, kRed}, {{0.5f, 0, 1, 1}, kBlue}});
    Mesh mesh;
    mesh.primitives.push_back(primitive("wood"));
    addBox(mesh.primitives[0], {0, 0, 0}, {1, 1, 1}, kLeft);
    addBox(mesh.primitives[0], {0.1f, 1.1f, 0.1f}, {0.9f, 1.5f, 0.6f}, kRight);
    const PlacedMesh placed{&mesh, {}, {}};
    const MeshParts parts = partsOf(mesh, {{"wood", &image}});
    CHECK(parts.parts.size() == 2);
    CHECK(partsShown({&placed, 1}, parts) == std::vector<bool>({true, true}));
    const auto pictures = partPictures({&placed, 1}, parts, 64, {0, 0, 200}, {200, 0, 0});
    CHECK(pictures.size() == 2);
    for (const Image& p : pictures) {
        CHECK(p.width == 64 && p.height == 64 && p.rgba.size() == 64 * 64 * 4);
        std::size_t blue = 0, red = 0;
        std::uint32_t top = 64, bottom = 0;
        for (std::uint32_t i = 0; i < 64 * 64; ++i) {
            const std::uint8_t* c = &p.rgba[std::size_t{i} * 4];
            blue += c[3] == 255 && c[2] > 60 && c[0] == 0;
            red += c[3] == 255 && c[0] > 60 && c[2] == 0;
            if (c[3] > 0) {
                top = std::min(top, i / 64);
                bottom = std::max(bottom, i / 64);
            }
        }
        CHECK(blue > 100 && red > 100 && top <= 1 && bottom >= 62);
        CHECK(p.rgba[3] == 0);
    }
}

} // namespace

std::vector<Test> meshPartsTests() {
    return {
        {"separate pieces are parts, largest first", separateBoxesArePartsLargestFirst},
        {"pieces that share texels stay together", sharedTexelsStayTogether},
        {"equal pieces are one part", equalPiecesAreOnePart},
        {"small pieces of one colour are one detail", smallPiecesOfOneColourAreOneDetail},
        {"an object has eight parts at most", noMoreThanEightParts},
        {"parts stay in their texture", partsStayInTheirTexture},
        {"only one shape's points are welded", shapesAreNotWelded},
        {"an object's tiles share parts", tilesOfAnObjectShareParts},
        {"texels near a part take it", texelsNearAPartTakeIt},
        {"hidden pieces join another part", hiddenPiecesJoinAnother},
        {"holes are not drawn in part pictures", holesAreNotDrawn},
        {"glass hides nothing in part pictures", glassHidesNothing},
        {"broken meshes have parts too", brokenMeshesAreRead},
        {"widely repeated textures are read quickly", repeatedTexturesEnd},
        {"triangles over many empty rows are read quickly", emptyRowsEnd},
        {"part pictures show their part", picturesShowTheirPart},
    };
}
