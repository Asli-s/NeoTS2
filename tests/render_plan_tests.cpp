// What every renderer shares: which primitives are in view, in which order they are drawn, and the
// textures and numbers each draw is given. None of it needs a GPU.
#include "test_support.hpp"
#include "render/censor_cells.hpp"
#include "render/film_grain.hpp"
#include "render/frame_plan.hpp"
#include "render/lamp_shadows.hpp"
#include "render/mesh_pack.hpp"
#include "render/system_cards.hpp"
#include "render/terrain_mesh.hpp"
#include "scene/pool_water.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

namespace {

using namespace ts2::render;
namespace scene = ts2::scene;

// A renderer that draws nothing, to set a scene's CPU state up.
class StateOnly final : public RendererState, public ResourceQuery {
public:
    Capabilities capabilities() const override { return {}; }
    Prepared prepare(const scene::Scene&) const override { return {}; }
    void upload(Prepared) override {}
    Prepared swap(Prepared) override { return {}; }
    bool uploaded() override { return true; }
    void setSprites(const std::vector<std::pair<int, const scene::Image*>>&) override {}
    bool draw(const Camera&) override { return true; }
    void setWaitForScreen(bool) override {}
    bool drawToFile(const Camera&, unsigned, unsigned, const std::filesystem::path&) override { return true; }
    std::optional<scene::Image> drawViewToImage(const Camera&, unsigned, unsigned) override { return {}; }
    std::optional<scene::Image> drawInstancesToImage(const Camera&, unsigned, unsigned, std::optional<scene::ObjectLighting>, bool) override { return {}; }
    std::string backend() const override { return "none"; }
    std::string device() const override { return "none"; }
    void benchmark(const Camera&, unsigned, unsigned, int) override {}
    void addMaterials(const scene::Scene&) override {}
    void addMeshes(const scene::Scene&) override {}
    void replaceMeshes(const scene::Scene&, const std::vector<std::size_t>&) override {}
    void setImages(const scene::Scene&, const std::vector<int>&, bool, bool) override {}
    void setImagePixels(int, const scene::Image&) override {}
    void setLightMapFade(float) override {}
    void setLightMapFadeFrom(const std::map<int, scene::Image>&) override {}
    void setSkybox(const std::vector<scene::Image>&) override {}
    void setTerrainLightMap(const scene::Image&) override {}
    void setNeighborhoodSky(const std::vector<scene::Image>&) override {}
    void setSurroundings(const scene::Scene&) override {}

    // Takes the scene as an upload would: its CPU state, and its meshes laid out.
    void load(const scene::Scene& s) {
        Fill p;
        copyScene(p, s);
        swapScene(p);
        MeshData data;
        for (const auto& mesh : s.meshes) {
            meshes_.push_back(packMesh(mesh, s.materials, 0, data));
        }
    }
    const std::vector<GpuMesh>& meshes() const override { return meshes_; }
    bool hasImage(int i) const override { return i >= 0 && i < images; }
    bool hasEnvCube(int) const override { return false; }
    bool hasFadeFrom(int) const override { return false; }
    float lightMapFade() const override { return 1; }
    bool skinReady(std::uint32_t) const override { return true; }

    int images = 0;  // how many of the scene's images are uploaded
    std::vector<GpuMesh> meshes_;

private:
    struct Fill : PreparedBase {
        void releaseSome(std::size_t) override {}
    };
};

// A square of two triangles, 2 across, standing in the x-z plane at the origin.
scene::Mesh quad(int material) {
    scene::Mesh m;
    scene::Primitive p;
    p.material = material;
    p.positions = {-1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1};
    p.indices = {0, 1, 2, 0, 2, 3};
    m.primitives.push_back(p);
    return m;
}

scene::Instance at(int mesh, float x, float y, float z) {
    scene::Instance i;
    i.mesh = mesh;
    i.transform.m[3] = x;
    i.transform.m[7] = y;
    i.transform.m[11] = z;
    return i;
}

// A camera ten units back from the origin on the y axis, looking at it.
Camera front() {
    Camera c;
    c.eye = {0, -10, 0};
    c.target = {0, 0, 0};
    c.fovY = 0.8f;
    c.farPlane = 100;
    return c;
}

void boxesAgainstTheView() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    CHECK(boxInView(f.viewProjection, {-1, -1, -1}, {1, 1, 1}) == InView::Inside);
    CHECK(boxInView(f.viewProjection, {500, -1, -1}, {502, 1, 1}) == InView::Outside);
    // Behind the camera.
    CHECK(boxInView(f.viewProjection, {-1, -30, -1}, {1, -20, 1}) == InView::Outside);
    CHECK(boxInView(f.viewProjection, {-1, -1, -1}, {500, 1, 1}) == InView::Partly);
    // Both answer as every corner taken against every side does, across boxes of all sizes and places.
    std::minstd_rand random(12345);
    const auto place = [&](float reach) { return static_cast<float>(random() % 2001) / 1000.0f * reach - reach; };
    const auto& m = f.viewProjection.m;
    int seen[3] = {};
    for (int i = 0; i < 20000; ++i) {
        const float reach = i % 3 == 0 ? 5.0f : i % 3 == 1 ? 60.0f : 500.0f;
        const std::array<float, 3> low{place(reach), place(reach), place(reach)};
        const float size = reach * (static_cast<float>(random() % 100) / 100.0f);
        const std::array<float, 3> high{low[0] + size, low[1] + size / 2, low[2] + size * 2};
        int outside[6] = {};
        for (int c = 0; c < 8; ++c) {
            const float x = c & 1 ? high[0] : low[0], y = c & 2 ? high[1] : low[1], z = c & 4 ? high[2] : low[2];
            float p[4];
            for (int r = 0; r < 4; ++r) {
                p[r] = m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
            }
            outside[0] += p[0] < -p[3];
            outside[1] += p[0] > p[3];
            outside[2] += p[1] < -p[3];
            outside[3] += p[1] > p[3];
            outside[4] += p[2] < 0;
            outside[5] += p[2] > p[3];
        }
        const bool out = std::any_of(std::begin(outside), std::end(outside), [](int n) { return n == 8; });
        const bool in = std::all_of(std::begin(outside), std::end(outside), [](int n) { return n == 0; });
        const InView view = boxInView(f.viewProjection, low, high);
        CHECK(view == (out ? InView::Outside : in ? InView::Inside : InView::Partly));
        CHECK(boxOutside(f.viewProjection, low, high) == out);
        ++seen[static_cast<int>(view)];
    }
    CHECK(seen[0] > 100);
    CHECK(seen[1] > 100);
    CHECK(seen[2] > 100);
}

// An imposter part's box holds all its positions, not its texture coordinates.
void imposterPartBoxes() {
    scene::PaintedTerrain t;
    t.imposterTextures.push_back({});
    scene::PaintedTerrain::ImposterPart part;
    part.vertices = {1, -2, 3, 90, 91, 92, 93, -4, 5, 0, 94, 95, 96, 97};
    part.indices = {0, 1, 0};
    t.imposters.push_back(part);
    const ImposterMesh mesh = imposterParts(t);
    CHECK(mesh.draws.size() == 1);
    CHECK((mesh.draws[0].low == std::array<float, 3>{-4, -2, 0}));
    CHECK((mesh.draws[0].high == std::array<float, 3>{1, 5, 3}));
}

// A pool's reflection: the view mirrored in the plane and flipped left to right, a point on the
// plane at the near end of depth, one below it past it (not drawn).
void aPoolMirrorsTheViewInItsPlane() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    const Mat4 mirror = poolMirror(f.viewProjection, 0.5f);
    auto clip = [](const Mat4& m, float x, float y, float z) {
        std::array<float, 4> r{};
        for (int i = 0; i < 4; ++i) {
            r[i] = m.m[i * 4] * x + m.m[i * 4 + 1] * y + m.m[i * 4 + 2] * z + m.m[i * 4 + 3];
        }
        return r;
    };
    const auto mirrored = clip(mirror, 0.3f, 2, 1.5f), seen = clip(f.viewProjection, 0.3f, 2, -0.5f);
    CHECK(std::fabs(mirrored[0] + seen[0]) < 1e-4f && std::fabs(mirrored[1] - seen[1]) < 1e-4f && std::fabs(mirrored[3] - seen[3]) < 1e-4f);
    const auto onPlane = clip(mirror, 0.3f, 2, 0.5f), below = clip(mirror, 0.3f, 2, 0.4f);
    CHECK(std::fabs(onPlane[2] - onPlane[3]) < 1e-4f && below[2] > below[3]);
    CHECK(mirrored[2] < mirrored[3] && mirrored[2] > 0);
}

// Only the part of a pool's mirror image that its surface reads is drawn. The surface's corners,
// moved as far as the ripples move what they read, fall inside it, flipped left to right. The
// narrowed view stretches that part over the clip volume and keeps depth.
void aPoolMirrorIsDrawnOnlyWhereRead() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    CHECK((poolMirrorArea(f, {}, 1280, 800) == std::array<float, 4>{-1, 1, -1, 1}));
    GpuPrimitive p;
    p.hasBox = true;
    p.low = {-0.2f, 1.8f, -0.5f};
    p.high = {0.2f, 2.2f, -0.5f};
    scene::Material m;
    m.poolSurface = true;
    const scene::Instance instance;
    const Draw d{&p, &instance, &m, 0, 0, 1};
    const auto area = poolMirrorArea(f, std::span(&d, 1), 1280, 800);
    CHECK(area[1] - area[0] < 2 && area[3] - area[2] < 2);
    const Mat4 narrow = narrowedTo(f.viewProjection, area);
    for (int c = 0; c < 4; ++c) {
        const float x = c & 1 ? p.high[0] : p.low[0], y = c & 2 ? p.high[1] : p.low[1], z = p.low[2];
        const float* v = f.viewProjection.m.data();
        const float w = v[12] * x + v[13] * y + v[14] * z + v[15];
        const float sx = -(v[0] * x + v[1] * y + v[2] * z + v[3]) / w, sy = (v[4] * x + v[5] * y + v[6] * z + v[7]) / w;
        const float shift = 0.2f / w;
        CHECK(sx - shift >= area[0] && sx + shift <= area[1] && sy - shift >= area[2] && sy + shift <= area[3]);
        const float* n = narrow.m.data();
        const float nx = (n[0] * x + n[1] * y + n[2] * z + n[3]) / w;
        CHECK(std::fabs(nx - (-2 * sx - (area[0] + area[1])) / (area[1] - area[0])) < 1e-4f);
    }
    for (int k = 8; k < 16; ++k) {
        CHECK(narrow.m[k] == f.viewProjection.m[k]);
    }
}

// The sea's mirror image is drawn only where a sea in view reads it, and not at all when none is in view.
void aSeaMirrorIsDrawnOnlyWhereRead() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    CHECK(!seaMirrorArea(f, {}, 1280, 800));
    scene::Primitive sea;
    sea.positions = {-0.2f, 9.8f, -0.5f, 0.2f, 9.8f, -0.5f, 0.2f, 10.2f, -0.5f, -0.2f, 10.2f, -0.5f};
    sea.indices = {0, 1, 2, 0, 2, 3};
    const std::array<float, 3> low{-0.2f, 9.8f, -0.5f}, high{0.2f, 10.2f, -0.5f};
    GpuPrimitive p;
    p.patches = trianglePatches(sea, low, high);
    p.cullable = true;
    CHECK(p.patches.size() == 1);
    CHECK((p.patches[0].low == low && p.patches[0].high == high));
    scene::Material m;
    m.skirtSea = true;
    scene::Instance instance;
    const Draw d{&p, &instance, &m, 0, 0, 1};
    const auto area = seaMirrorArea(f, std::span(&d, 1), 1280, 800);
    CHECK(area && (*area)[1] - (*area)[0] < 2 && (*area)[3] - (*area)[2] < 2);
    for (std::size_t c = 0; area && c < 4; ++c) {
        const float* at = &sea.positions[c * 3];
        const float* v = f.viewProjection.m.data();
        const float w = v[12] * at[0] + v[13] * at[1] + v[14] * at[2] + v[15];
        const float sx = -(v[0] * at[0] + v[1] * at[1] + v[2] * at[2] + v[3]) / w, sy = (v[4] * at[0] + v[5] * at[1] + v[6] * at[2] + v[7]) / w;
        CHECK(sx - 2 / w >= (*area)[0] && sx + 2 / w <= (*area)[1] && sy - 2 / w >= (*area)[2] && sy + 2 / w <= (*area)[3]);
    }
    instance.transform.m[7] = -100;
    CHECK(!seaMirrorArea(f, std::span(&d, 1), 1280, 800));
    instance.transform.m[5] = 100;
    instance.transform.m[7] = -1000;
    CHECK((seaMirrorArea(f, std::span(&d, 1), 1280, 800) == std::array<float, 4>{-1, 1, -1, 1}));
    instance.transform = {};
    sea.alphas = {0, -1, 0, 1};
    p.patches = trianglePatches(sea, low, high);
    CHECK(p.patches.size() == 1 && p.patches[0].low[0] == -0.2f && p.patches[0].high[0] == 0.2f);
    sea.alphas = {0, -1, 0, 0};
    p.patches = trianglePatches(sea, low, high);
    CHECK(p.patches.empty() && !seaMirrorArea(f, std::span(&d, 1), 1280, 800));
    p.cullable = false;
    CHECK((seaMirrorArea(f, std::span(&d, 1), 1280, 800) == std::array<float, 4>{-1, 1, -1, 1}));
}

std::array<float, 4> clipOf(const Mat4& m, float x, float y, float z) {
    std::array<float, 4> r{};
    for (std::size_t i = 0; i < 4; ++i) {
        r[i] = m.m[i * 4] * x + m.m[i * 4 + 1] * y + m.m[i * 4 + 2] * z + m.m[i * 4 + 3];
    }
    return r;
}

// A mirror glass keeps its plane only while flat and on one joint.
void aMirrorGlassKeepsItsPlane() {
    std::vector<scene::Material> materials(2);
    materials[1].mirror = true;
    MeshData data;
    const GpuMesh glass = packMesh(quad(1), materials, 0, data);
    CHECK(glass.primitives.size() == 1 && glass.primitives[0].mirror);
    const auto& plane = glass.primitives[0].plane;
    CHECK(std::fabs(plane[0]) < 1e-6f && std::fabs(plane[1] + 1) < 1e-6f && std::fabs(plane[2]) < 1e-6f && std::fabs(plane[3]) < 1e-6f);
    CHECK(!packMesh(quad(0), materials, 0, data).primitives[0].mirror);
    scene::Mesh bent = quad(1);
    bent.primitives[0].positions[4] = 0.1f;
    CHECK(!packMesh(bent, materials, 0, data).primitives[0].mirror);
    scene::Mesh skinned = quad(1);
    skinned.primitives[0].joints.assign(16, 0);
    skinned.primitives[0].weights.assign(16, 0.25f);
    CHECK(!packMesh(skinned, materials, 0, data).primitives[0].mirror);
    auto& p = skinned.primitives[0];
    for (std::size_t i = 0; i < 4; ++i) {
        const std::array<std::uint8_t, 4> joints{2, 255, 255, 255};
        const std::array<float, 4> weights{1, 0, 0, 0};
        std::copy(joints.begin(), joints.end(), p.joints.begin() + static_cast<std::ptrdiff_t>(i * 4));
        std::copy(weights.begin(), weights.end(), p.weights.begin() + static_cast<std::ptrdiff_t>(i * 4));
    }
    const auto held = packMesh(skinned, materials, 0, data).primitives[0];
    CHECK(held.mirror && held.glassJoint == 2 && held.plane == plane && glass.primitives[0].glassJoint == -1);
    p.joints[4] = 1;
    CHECK(!packMesh(skinned, materials, 0, data).primitives[0].mirror);
}

// A mirror's view: a point in front of the glass is seen where its image behind the glass would be,
// flipped left to right. A point on the glass is at the near end of depth and one behind it is past
// it (not drawn). A level plane gives the pool's view exactly.
void aMirrorReflectsTheViewInItsPlane() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    const std::array<float, 4> wall{0, -1, 0, 3};  // y = 3, facing the camera
    const Mat4 mirror = planeMirror(f.viewProjection, wall);
    const auto mirrored = clipOf(mirror, 0.3f, 1, 0.2f), seen = clipOf(f.viewProjection, 0.3f, 5, 0.2f);
    CHECK(std::fabs(mirrored[0] + seen[0]) < 1e-4f && std::fabs(mirrored[1] - seen[1]) < 1e-4f && std::fabs(mirrored[3] - seen[3]) < 1e-4f);
    const auto onGlass = clipOf(mirror, 0.3f, 3, 0.2f), behind = clipOf(mirror, 0.3f, 3.1f, 0.2f);
    CHECK(std::fabs(onGlass[2] - onGlass[3]) < 1e-4f && behind[2] > behind[3]);
    CHECK(mirrored[2] < mirrored[3] && mirrored[2] > 0);
    CHECK(planeMirror(f.viewProjection, {0, 0, 1, -0.5f}, 0.1f).m == poolMirror(f.viewProjection, 0.5f, 0.1f).m);
}

// A glass in view gets its plane in world space and the part of the mirror image it shows, flipped
// left to right. Seen from behind it gets none.
void aMirrorGlassInViewIsFound() {
    std::vector<scene::Material> materials(1);
    materials[0].mirror = true;
    MeshData data;
    const GpuMesh mesh = packMesh(quad(0), materials, 0, data);
    const scene::Instance glass = at(0, 1, 3, 0);
    const Draw d{&mesh.primitives[0], &glass, &materials[0], 0, 0, 1};
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    const auto found = mirrorGlass(f, d, glass.transform, 1280, 800);
    CHECK(found.has_value());
    if (found) {
        CHECK(std::fabs(found->plane[1] + 1) < 1e-5f && std::fabs(found->plane[3] - 3) < 1e-5f);
        // The glass lies right of the middle, so its image lies left.
        CHECK(found->area[1] < 0.2f && found->area[0] > -1 && found->area[1] - found->area[0] < 1);
    }
    Camera back = camera;
    back.eye = {0, 10, 0};
    CHECK(!mirrorGlass(FrameView::make(back, 1280, 800), d, glass.transform, 1280, 800).has_value());
}

// Glasses in one plane share a mirror image, their areas joined. Images in different planes whose
// areas overlap take different targets, and with none left a glass goes without.
void mirrorGlassesShareImagesByPlane() {
    const std::vector<MirrorGlass> glasses{{{0, -1, 0, 3}, {-0.5f, -0.2f, 0, 0.5f}},
                                           {{0, -1, 0, 3.0001f}, {0.1f, 0.4f, -0.2f, 0.3f}},
                                           {{1, 0, 0, 2}, {-0.3f, 0.2f, 0.1f, 0.2f}},
                                           {{-1, 0, 0, 2}, {0.8f, 0.9f, 0.8f, 0.9f}}};
    std::vector<int> glassImage;
    const auto images = planMirrors(glasses, 3, glassImage);
    CHECK(images.size() == 3 && (glassImage == std::vector<int>{0, 0, 1, 2}));
    CHECK((images[0].area == std::array<float, 4>{-0.5f, 0.4f, -0.2f, 0.5f}));
    CHECK(images[0].target == 0 && images[1].target == 1 && images[2].target == 0);
    const auto fewer = planMirrors(glasses, 1, glassImage);
    CHECK(fewer[1].target == -1 && (glassImage == std::vector<int>{0, 0, -1, 2}));
}

// The sun's view of an 11 by 7 tile pool, fitted as the game fits it, against the game's own: across and
// in depth to a hundredth, up and down within 0.004 of the scale (0.04 of a tile).
void aPoolsSunViewIsFittedAsTheGames() {
    const std::array<float, 12> place{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const auto light = poolLight(place, {12.925f, 4.925f, -2.63f, 24.075f, 12.075f, 0.36f}, normalize({1.5f, 1.2f, 2}));
    const std::array<float, 16> game{-0.06876f, 0.08595f, 0, 0.54147f, -0.05773f, -0.04618f, 0.07101f, 1.30939f,
                                     -0.02772f, -0.02218f, -0.03697f, 1.27035f, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) {
        const float tolerance = i == 7 ? 0.005f : 0.0015f;
        CHECK(std::fabs(light.clip.m[i] - game[i]) < tolerance);
    }
    // The shadow map's texture coordinates: x from 0 to 1 across, y down.
    CHECK(std::fabs(light.texture.m[3] - (0.5f * game[3] + 0.5f)) < 0.002f && std::fabs(light.texture.m[7] - (-0.5f * game[7] + 0.5f)) < 0.003f);
    // A flipbook frame: the time's fraction picks the row (of 4), its fraction the column (of 8).
    const auto frame = causticsFrame(10.40625f, 0.75f);
    CHECK(frame.frame[0] == 5.0f / 8 && frame.frame[1] == 1.0f / 4 && frame.color[0] == 0.75f);
}

void theSunSeesTheWholeLot() {
    const std::vector<Vec3> lot{{0, 0, 0}, {30, 0, 0}, {30, 40, 0}, {0, 40, 12}};
    const auto view = sunView(lot, {1.5f, 1.2f, 2}, 8);
    CHECK(view.has_value());
    const auto at = [&](const Mat4& m, const Vec3& p) {
        Vec3 out{};
        for (std::size_t row = 0; row < 3; ++row) {
            out[row] = m.m[row * 4] * p[0] + m.m[row * 4 + 1] * p[1] + m.m[row * 4 + 2] * p[2] + m.m[row * 4 + 3];
        }
        return out;
    };
    for (const Vec3& p : lot) {
        const Vec3 clip = at(view->clip, p), texture = at(view->texture, p);
        CHECK(std::fabs(clip[0]) < 1 && std::fabs(clip[1]) < 1 && clip[2] > 0 && clip[2] < 1);
        CHECK(std::fabs(texture[0] - (0.5f * clip[0] + 0.5f)) < 1e-4f && std::fabs(texture[1] - (0.5f - 0.5f * clip[1])) < 1e-4f);
        const Vec3 above = at(view->texture, {p[0] + view->toSun[0], p[1] + view->toSun[1], p[2] + view->toSun[2]});
        CHECK(above[2] < texture[2] && std::fabs(above[0] - texture[0]) < 1e-4f && std::fabs(above[1] - texture[1]) < 1e-4f);
    }
    CHECK(!sunView({}, {0, 0, 1}, 8) && !sunView(lot, {0, 0, 0}, 8));
    CHECK(!sunView(std::vector<Vec3>{{std::nanf(""), 0, 0}}, {0, 0, 1}, 8));
    CHECK(sunView(lot, {0, 0, 1}, 8).has_value());
}

ShadowLamp lampAt(std::uint64_t key, const Vec3& position, float brightness) {
    ShadowLamp lamp;
    lamp.point = true;
    lamp.key = key;
    lamp.object = static_cast<std::uint32_t>(key);
    lamp.position = position;
    lamp.range = 6;
    lamp.brightness = brightness;
    return lamp;
}

void aLampSeesAllAroundIt() {
    const ShadowLamp lamp = lampAt(1, {3, 4, 2}, 1);
    for (int face = 0; face < 6; ++face) {
        const Mat4 view = lampView(lamp, face);
        Vec3 ahead = lamp.position;
        ahead[static_cast<std::size_t>(face / 2)] += face % 2 == 0 ? -2.0f : 2.0f;
        for (int other = 0; other < 6; ++other) {
            CHECK(boxOutside(lampView(lamp, other), ahead, ahead) == (other != face));
            CHECK(lampFaces(lamp, other, ahead, ahead) == (other == face));
        }
        const auto row = [&](std::size_t r) { return view.m[r] * ahead[0] + view.m[r + 1] * ahead[1] + view.m[r + 2] * ahead[2] + view.m[r + 3]; };
        CHECK(std::fabs(row(0)) < 1e-4f && std::fabs(row(4)) < 1e-4f && std::fabs(row(12) - 2) < 1e-4f);
        const float depth = lamp.range / (lamp.range - kLampNear) * (1 - kLampNear / 2);
        CHECK(std::fabs(row(8) / row(12) - depth) < 1e-4f);
    }
}

void nothingALampSeesIsLeftOut() {
    std::mt19937 random(7);
    std::uniform_real_distribution<float> place(-5, 5), size(0, 3);
    const ShadowLamp lamp = lampAt(1, {0.5f, -0.5f, 1}, 1);
    for (int i = 0; i < 2000; ++i) {
        const Vec3 low{place(random), place(random), place(random)};
        const Vec3 high{low[0] + size(random), low[1] + size(random), low[2] + size(random)};
        for (int face = 0; face < 6; ++face) {
            CHECK(boxOutside(lampView(lamp, face), low, high) || lampFaces(lamp, face, low, high));
        }
    }
}

void theLampsThatMatterMostCastShadows() {
    const Mat4 everything;  // a view of -1 to 1, which every lamp here reaches
    const Vec3 eye{0, 0, 10}, down{0, 0, -1};
    std::vector<ShadowLamp> lamps;
    for (std::uint64_t i = 1; i <= kShadowLamps + 1; ++i) {
        lamps.push_back(lampAt(i, {0, 0, 0.5f}, static_cast<float>(i)));
    }
    LampPicks picks;
    picks.update(lamps, everything, eye, down, 0);
    const auto weightOf = [&](std::uint64_t key) {
        for (const auto& slot : picks.slots()) {
            if (slot.used && slot.lamp.key == key) {
                return slot.weight;
            }
        }
        return -1.0f;
    };
    const auto drawAll = [&] {
        for (std::size_t i = 0; i < kShadowLamps; ++i) {
            picks.setReady(i);
        }
    };
    drawAll();
    CHECK(weightOf(1) < 0);
    for (std::uint64_t i = 2; i <= kShadowLamps + 1; ++i) {
        CHECK(weightOf(i) == 1);
    }
    lamps[0].brightness = 2.5f;
    picks.update(lamps, everything, eye, down, 0.1f);
    CHECK(weightOf(1) < 0 && weightOf(2) == 1);
    lamps[0].brightness = 50;
    picks.update(lamps, everything, eye, down, 0.1f);
    CHECK(weightOf(2) > 0 && weightOf(2) < 1 && weightOf(1) < 0);
    picks.update(lamps, everything, eye, down, 1);
    CHECK(weightOf(2) < 0 && weightOf(1) == 0);
    picks.update(lamps, everything, eye, down, 0.1f);
    CHECK(weightOf(1) == 0);
    drawAll();
    picks.update(lamps, everything, eye, down, 0.1f);
    CHECK(weightOf(1) > 0 && weightOf(1) < 1);
    lamps[3].brightness = std::nanf("");
    lamps[4].position[0] = std::nanf("");
    picks.update(lamps, everything, eye, down, 1);
    picks.update(lamps, everything, eye, down, 1);
    CHECK(weightOf(4) < 0 && weightOf(5) < 0);
    picks.update({}, everything, eye, down, 1);
    CHECK(!picks.any());
}

void aLampOutOfViewKeepsItsShadows() {
    Mat4 elsewhere;
    elsewhere.m[3] = 100;
    const Vec3 eye{0, 0, 10}, down{0, 0, -1};
    const std::vector<ShadowLamp> lamps{lampAt(1, {0, 0, 0.5f}, 1)};
    LampPicks picks;
    picks.update(lamps, {}, eye, down, 0);
    picks.setReady(0);
    picks.update(lamps, elsewhere, eye, down, 1);
    CHECK(picks.slots()[0].used && picks.slots()[0].weight == 1 && !picks.slots()[0].inView);
    picks.update(lamps, {}, eye, down, 0);
    CHECK(picks.slots()[0].used && picks.slots()[0].weight == 1 && picks.slots()[0].inView);
}

void aLampReplacingAnotherHasRoomInTheMap() {
    const Vec3 eye{0, 0, 10}, down{0, 0, -1};
    std::vector<ShadowLamp> lamps;
    for (std::uint64_t i = 1; i <= 4; ++i) {
        lamps.push_back(lampAt(i, {0, 0, 0.5f}, 1));
    }
    LampPicks picks;
    CHECK(picks.slotsNeeded() == 0);
    picks.update(lamps, {}, eye, down, 0);
    CHECK(picks.slotsNeeded() == 4);
    lamps[0].key = 9;
    picks.update(lamps, {}, eye, down, 0.1f);
    CHECK(picks.slotsNeeded() == 5 && picks.slots()[4].lamp.key == 9);
    CHECK(lampLayout(picks.slotsNeeded()).lamps() > 4);
    picks.update(lamps, {}, eye, down, 1);
    CHECK(!picks.slots()[0].used && picks.slotsNeeded() == 5);
}

void everyLampHasItsPlaceInTheMap() {
    for (std::size_t lamps = 0; lamps <= kShadowLamps + 5; ++lamps) {
        const LampLayout layout = lampLayout(lamps);
        CHECK(layout.lamps() >= std::min(std::max<std::size_t>(lamps, 1), kShadowLamps));
        CHECK(layout.width() <= 8192 && layout.height() <= 8192);
        for (std::size_t i = 0; i < layout.lamps(); ++i) {
            for (std::size_t view = 0; view < LampLayout::kViews; ++view) {
                const auto place = layout.place(i, view);
                CHECK(place.x + place.side <= layout.width() && place.y + place.side <= layout.height());
            }
        }
    }
}

void aSimKeepsItsPlaceForShadows() {
    std::vector<ShadowSims::Sim> sims;
    for (std::uint32_t i = 1; i <= kShadowSims + 1; ++i) {
        sims.push_back({i, {}, {1, 1, 1}, 0, true});
    }
    ShadowSims picks;
    picks.update(sims);
    CHECK(picks.placeOf(1) == 0 && picks.placeOf(kShadowSims + 1) == -1 && picks.placeOf(0) == -1);
    std::rotate(sims.begin(), sims.begin() + 5, sims.end());
    picks.update(sims);
    CHECK(picks.placeOf(1) == 0 && picks.placeOf(kShadowSims + 1) == -1);
    std::find_if(sims.begin(), sims.end(), [](const auto& s) { return s.key == 3; })->inView = false;
    picks.update(sims);
    CHECK(picks.placeOf(3) == -1 && picks.placeOf(kShadowSims + 1) == 2);
}

void aCloseViewHoldsItsSim() {
    ShadowLamp lamp = lampAt(1, {3, 4, 2.5f}, 1);
    lamp.range = kLampReach;
    const Vec3 low{5, 5, 0}, high{6, 5.5f, 2};
    const auto view = closeView(lamp, low, high);
    CHECK(view.has_value());
    for (int corner = 0; view && corner < 8; ++corner) {
        const Vec3 p{corner & 1 ? high[0] : low[0], corner & 2 ? high[1] : low[1], corner & 4 ? high[2] : low[2]};
        std::array<float, 4> c{};
        for (std::size_t row = 0; row < 4; ++row) {
            c[row] = dot({view->clip.m[row * 4], view->clip.m[row * 4 + 1], view->clip.m[row * 4 + 2]}, p) + view->clip.m[row * 4 + 3];
        }
        CHECK(c[3] > 0 && std::fabs(c[0]) < c[3] && std::fabs(c[1]) < c[3] && c[2] > 0 && c[2] < c[3]);
    }
    CHECK(!closeView(lamp, {2, 3, 1}, {4, 5, 3}) && !closeView(lamp, low, low));
}

void aFrameViewTakesItsFovAndNearPlane() {
    Camera camera = front();
    FrameView f = FrameView::make(camera, 1000, 500);
    CHECK(std::fabs(f.aspect - 2.0f) < 1e-6f);
    CHECK(std::fabs(f.nearZ - 0.01f) < 1e-6f);
    CHECK(std::fabs(f.fovY - 0.8f) < 1e-6f);
    camera.fovX = 1.0f;
    camera.nearPlane = 0.5f;
    f = FrameView::make(camera, 1000, 500);
    CHECK(std::fabs(f.nearZ - 0.5f) < 1e-6f);
    CHECK(std::fabs(f.fovY - 2 * std::atan(std::tan(0.5f) / 2.0f)) < 1e-6f);
    CHECK(std::fabs(f.sun[0] * f.sun[0] + f.sun[1] * f.sun[1] + f.sun[2] * f.sun[2] - 1) < 1e-5f);
    camera.shiftX = 0.25f;
    camera.shiftY = -0.5f;
    f = FrameView::make(camera, 1000, 500);
    const auto along = [&](int row) {
        const std::size_t r = static_cast<std::size_t>(row) * 4;
        return f.viewProjection.m[r] * camera.target[0] + f.viewProjection.m[r + 1] * camera.target[1] + f.viewProjection.m[r + 2] * camera.target[2] +
               f.viewProjection.m[r + 3];
    };
    CHECK(std::fabs(along(0) / along(3) - 0.25f) < 1e-4f && std::fabs(along(1) / along(3) + 0.5f) < 1e-4f);
}

void drawsAreSortedAsTheGameSortsThem() {
    scene::Scene s;
    scene::Material opaque, blend;
    opaque.layer = 0;
    blend.alpha = scene::AlphaMode::Blend;
    s.materials = {opaque, blend};
    s.meshes = {quad(0), quad(1)};
    // Two blended quads at different distances, an opaque one, one out of view, one not shown.
    s.instances = {at(1, 0, 0, 0), at(1, 0, 5, 0), at(0, 0, 0, 0), at(0, 900, 0, 0), at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.show({1, 1, 1, 1, 0});
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> opaqueDraws, layers, blended;
    FramePlan::collectDraws(r, r, f, opaqueDraws, layers, blended);
    CHECK(opaqueDraws.size() == 1);  // the culled and the hidden quads are left out
    CHECK(layers.empty());
    CHECK(blended.size() == 2);
    // Blended: the farthest from the camera first.
    CHECK(blended.size() == 2 && blended[0].instance->transform.m[7] == 5 && blended[1].instance->transform.m[7] == 0);
    CHECK(blended.size() == 2 && blended[0].depth > blended[1].depth);
}

void aMaterialSetToHiddenIsNotDrawn() {
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.setMaterials(0, {scene::kHiddenMaterial});
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> a, b, c;
    FramePlan::collectDraws(r, r, f, a, b, c);
    CHECK(a.empty() && b.empty() && c.empty());
    r.setMaterials(0, {});
    FramePlan::collectDraws(r, r, f, a, b, c);
    CHECK(a.size() == 1);
}

void instancesSentOutOfOrderAreDrawn() {
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    s.instances.push_back(at(0, 0, 0, 0));
    s.instances.push_back(at(0, 0, 0, 0));
    r.setInstance(s, 2);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> a, b, c;
    FramePlan::collectDraws(r, r, f, a, b, c);
    CHECK(a.size() == 3);
    s.instances[1].mesh = -1;
    r.setInstance(s, 1);
    a.clear();
    FramePlan::collectDraws(r, r, f, a, b, c);
    CHECK(a.size() == 2);
}

void textureReferencesFollowWhatIsUploaded() {
    scene::Scene s;
    scene::Material m;
    m.image = 3;
    m.clamp = true;
    m.color = {0.5f, 0.25f, 1, 1};
    s.materials = {m};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;

    r.images = 0;  // its image didn't upload: drawn plain white
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1);
    DrawUniforms u = FramePlan::uniformsFor(r, r, f, draws[0], 0);
    CHECK(u.samplers[0].texture.kind == TextureRef::Kind::White);
    CHECK(u.fragment.hasTexture == 0);
    CHECK(u.samplers[5].texture.kind == TextureRef::Kind::BlackCube);

    r.images = 4;
    u = FramePlan::uniformsFor(r, r, f, draws[0], 0);
    CHECK(u.samplers[0].texture.kind == TextureRef::Kind::Image && u.samplers[0].texture.index == 3);
    CHECK(u.samplers[0].sampler == SamplerKind::Clamped);
    CHECK(u.fragment.hasTexture == 1);
    CHECK(u.fragment.color[0] == 0.5f && u.fragment.color[1] == 0.25f);
    CHECK(u.samplers[2].texture.kind == TextureRef::Kind::White && u.samplers[2].sampler == SamplerKind::Repeat);
}

void texturesSlideTurnAndGrow() {
    using Wave = scene::TextureMotion::Wave;
    const auto at = [](const scene::TextureMotion& motion, double seconds, float u, float v) {
        scene::Material m;
        m.textureMotion = motion;
        const TextureCoordinates c = showTexture(&m, seconds);
        return std::array{u * c.tile[0] + v * c.cross[0] + c.tile[2], v * c.tile[1] + u * c.cross[1] + c.tile[3]};
    };
    const auto is = [](const std::array<float, 2>& uv, float u, float v) { return std::abs(uv[0] - u) < 1e-4f && std::abs(uv[1] - v) < 1e-4f; };
    scene::TextureMotion belt;
    belt.slide = {2, Wave::Sawtooth, {0, 1}, {0, 0}};
    CHECK(is(at(belt, 0, 0.25f, 0.5f), 0.25f, 1.5f) && is(at(belt, 0.125, 0.25f, 0.5f), 0.25f, 1.25f) && is(at(belt, 0.5, 0.25f, 0.5f), 0.25f, 1.5f));
    belt.slide = {1, Wave::Triangle, {0, 0}, {1, 0}};
    CHECK(is(at(belt, 0, 0, 0), 1, 0) && is(at(belt, 0.25, 0, 0), 0.5f, 0) && is(at(belt, 0.5, 0, 0), 0, 0));
    belt.slide.wave = Wave::Sine;
    CHECK(is(at(belt, 0, 0, 0), 0.5f, 0) && is(at(belt, 0.25, 0, 0), 1, 0) && is(at(belt, 0.75, 0, 0), 0, 0));

    scene::TextureMotion rotor;
    rotor.turn = {1, Wave::Sawtooth, {0, 0}, {1, 1}};
    CHECK(is(at(rotor, 0.25, 1, 0.5f), 0.5f, 1) && is(at(rotor, 0.25, 0.5f, 1), 0, 0.5f) && is(at(rotor, 0.25, 0.5f, 0.5f), 0.5f, 0.5f));
    scene::TextureMotion ripple;
    ripple.scale = {1, Wave::Sawtooth, {1, 1}, {2, 2}};
    CHECK(is(at(ripple, 0.5, 1, 0), 1.25f, -0.25f));
    ripple.slide = {1, Wave::Sawtooth, {0, 0}, {1, 0}};
    ripple.turn = {1, Wave::Sawtooth, {0, 0}, {1, 1}};
    CHECK(is(at(ripple, 0.25, 0.5f, 0.5f), 0.5f, 0.8125f));

    CHECK(is(at({}, 3, 0.25f, 0.5f), 0.25f, 0.5f));
    scene::Material frames;
    frames.tiles = 2;
    frames.tileSpeed = 1;
    const TextureCoordinates second = showTexture(&frames, 1);
    CHECK(second.tile[0] == 0.5f && second.tile[2] == 0.5f && second.cross[0] == 0 && showTexture(nullptr, 1).tile[0] == 1);
}

void textureLightScalesOnlyTheMaterialsThatTakeIt() {
    scene::Scene s;
    scene::Material dim, plain;
    dim.takesTextureLight = true;
    s.materials = {dim, plain};
    s.meshes = {quad(0), quad(1)};
    s.instances = {at(0, 0, 0, 0), at(1, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    scene::ObjectLighting night;
    night.textureLight = {0.35f, 0.35f, 0.7f};
    r.setObjectLighting(night);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 2);
    const DrawUniforms a = FramePlan::uniformsFor(r, r, f, draws[0], 0);
    const DrawUniforms b = FramePlan::uniformsFor(r, r, f, draws[1], 0);
    CHECK(std::fabs(a.fragment.color[0] - 0.35f) < 1e-6f && std::fabs(a.fragment.color[2] - 0.7f) < 1e-6f);
    CHECK(b.fragment.color[0] == 1.0f);
}

// A shape colour blends a standard material and scales its colour and alpha, as the game's standard
// material script draws one. The TextureAlpha material script has none, so it draws as it is.
void shapeColourOnlyChangesTheMaterialsThatTakeIt() {
    scene::Scene s;
    scene::Material standard, groundShadow;
    groundShadow.alpha = scene::AlphaMode::Blend;
    groundShadow.takesShapeColor = false;
    s.materials = {standard, groundShadow};
    scene::Mesh tree = quad(0);
    tree.primitives.push_back(quad(1).primitives[0]);
    s.meshes = {tree};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.setShapeColor(0, std::array<float, 4>{1, 1, 1, 0.25f});
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.empty() && blended.size() == 2);
    for (const Draw& d : blended) {
        const float alpha = FramePlan::uniformsFor(r, r, f, d, 0).fragment.color[3];
        CHECK(alpha == (d.material->takesShapeColor ? 0.25f : 1.0f));
    }
}

// A Sim that turns into a vampire is marked to be left out of reflections, and still drawn itself.
void aVampireIsMarkedForReflectionsOnly() {
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.setNoReflection(0, true);
    r.setNoReflection(7, true);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1 && draws[0].instance->noReflection);
    r.setNoReflection(0, false);
    draws.clear();
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1 && !draws[0].instance->noReflection);
}

// A fading object's opaque material draws on its blended layer, 17 above its opaque one, and first
// writes its depth alone. An alpha-tested material, an adding one or one named for a bed doesn't.
void aFadingObjectSortsAndWritesDepthAsTheGames() {
    scene::Scene s;
    scene::Material standard, tested, adding, bed;
    standard.layer = 18;
    tested.alpha = scene::AlphaMode::Mask;
    adding.alpha = scene::AlphaMode::Add;
    adding.layer = 17;
    bed.name = "bedmattress";
    s.materials = {standard, tested, adding, bed};
    scene::Mesh mesh = quad(0);
    for (int m = 1; m < 4; ++m) {
        mesh.primitives.push_back(quad(m).primitives[0]);
    }
    s.meshes = {mesh};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.setShapeColor(0, std::array<float, 4>{1, 1, 1, 1});
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(blended.size() == 4);
    for (const Draw& d : blended) {
        const scene::Material& m = *d.material;
        CHECK(d.layer == (m.alpha == scene::AlphaMode::Add ? 17 : m.layer + 17));
        CHECK(FramePlan::writesDepthFirst(d) == (m.alpha == scene::AlphaMode::Opaque && m.name.empty()));
    }
    scene::Material swirl;
    swirl.alpha = scene::AlphaMode::Blend;
    swirl.takesParticleColour = true;
    Draw particle = blended[0];
    particle.material = &swirl;
    CHECK(FramePlan::writesDepthFirst(particle));
    swirl.blendWritesDepth = true;
    CHECK(!FramePlan::writesDepthFirst(particle));
}

void aSolidShapeColourKeepsTheMaterialsBlending() {
    scene::Scene s;
    s.materials.emplace_back();
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    s.instances[0].part = scene::Part::Object;
    StateOnly r;
    r.load(s);
    r.setObjectLighting(scene::ObjectLighting{});
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1);
    if (draws.size() != 1) return;
    const float ambient = FramePlan::uniformsFor(r, r, f, draws[0], 1).vertex.frame.ambient[0];
    const auto plan = [&] {
        draws.clear();
        layers.clear();
        blended.clear();
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
    };
    r.setShapeColor(0, std::array<float, 4>{1, 1, 0, 1});
    r.setShapeLight(0, true, true);
    plan();
    CHECK(draws.size() == 1 && blended.empty());
    if (draws.size() != 1) return;
    const DrawUniforms u = FramePlan::uniformsFor(r, r, f, draws[0], 1);
    CHECK(std::fabs(u.vertex.frame.ambient[0] - ambient - 1) < 1e-5f && u.fragment.color[2] == 0 && u.fragment.color[3] == 1);
    CHECK(!FramePlan::addsForLook(draws[0]));
    r.setShapeLight(0, true, false);
    plan();
    CHECK(draws.empty() && blended.size() == 1);
    r.setShapeColor(0, std::nullopt);
    plan();
    CHECK(draws.size() == 1 && FramePlan::uniformsFor(r, r, f, draws.at(0), 1).vertex.frame.ambient[0] == ambient);
}

void aGhostIsAddedToWhatIsBehind() {
    scene::Scene s;
    scene::Material skin, hair, groundShadow;
    hair.alpha = scene::AlphaMode::Blend;
    hair.blendedHair = true;
    groundShadow.alpha = scene::AlphaMode::Blend;
    groundShadow.takesShapeColor = false;
    s.materials = {skin, hair, groundShadow};
    scene::Mesh mesh = quad(0);
    for (int m = 1; m < 3; ++m) {
        mesh.primitives.push_back(quad(m).primitives[0]);
    }
    s.meshes = {mesh};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    const auto blendedDraws = [&] {
        std::vector<Draw> draws, layers, blended;
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
        return blended;
    };
    r.setShapeAdds(0, true);
    CHECK(std::ranges::none_of(blendedDraws(), FramePlan::addsForLook));
    r.setShapeColor(0, std::array<float, 4>{100 / 255.0f, 120 / 255.0f, 1, 200 / 255.0f});
    const auto ghost = blendedDraws();
    CHECK(ghost.size() == 3);
    for (const Draw& d : ghost) {
        CHECK(FramePlan::addsForLook(d) == d.material->takesShapeColor);
        const auto u = FramePlan::uniformsFor(r, r, f, d, 1);
        const float cutoff = FramePlan::depthFirstCutoff(d, u);
        CHECK(d.material->blendedHair ? std::fabs(cutoff - 100.0f / 255) < 1e-5f : cutoff == u.fragment.alphaCutoff);
    }
    r.setShapeColor(0, std::array<float, 4>{1, 1, 1, 0});
    CHECK(std::ranges::none_of(blendedDraws(), FramePlan::writesDepthFirst));
    r.setShapeAdds(0, false);
    CHECK(std::ranges::none_of(blendedDraws(), FramePlan::addsForLook));
}

// A candle flame's texture holds 4 frames side by side, shown 10 a second on the lot's clock, left to
// right and over again, as the game steps it. Its colour is added whatever its alpha, so nothing of
// it is cut away.
void tiledTexturesStepThroughTheirFrames() {
    scene::Scene s;
    scene::Material flame;
    flame.tiles = 4;
    flame.tileSpeed = 10;
    flame.alpha = scene::AlphaMode::Sum;
    flame.color[3] = 0;
    s.materials = {flame};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(blended.size() == 1);
    if (blended.size() != 1) return;
    r.setLotTime(0.25);
    const DrawUniforms third = FramePlan::uniformsFor(r, r, f, blended[0], 1);
    CHECK(third.fragment.uvTile[0] == 0.25f && third.fragment.uvTile[1] == 1 && third.fragment.uvTile[2] == 0.5f && third.fragment.uvTile[3] == 0);
    CHECK(third.fragment.alphaCutoff == 0);
    r.setLotTime(0.45);
    CHECK(FramePlan::uniformsFor(r, r, f, blended[0], 1).fragment.uvTile[2] == 0);

    const auto frame = [&](double seconds, float speed) {
        scene::Scene grid = s;
        grid.materials[0].tileRows = 2;
        grid.materials[0].tileSpeed = speed;
        StateOnly rows;
        rows.load(grid);
        rows.setLotTime(seconds);
        draws.clear();
        layers.clear();
        blended.clear();
        FramePlan::collectDraws(rows, rows, f, draws, layers, blended);
        CHECK(blended.size() == 1);
        const auto& tile = FramePlan::uniformsFor(rows, rows, f, blended.at(0), 1).fragment.uvTile;
        return std::array<float, 4>{tile[0], tile[1], tile[2], tile[3]};
    };
    CHECK((frame(0.55, 10) == std::array<float, 4>{0.25f, 0.5f, 0.25f, 0.5f}));
    CHECK((frame(0.85, 10) == std::array<float, 4>{0.25f, 0.5f, 0, 0}));
    CHECK((frame(7, 0) == std::array<float, 4>{0.25f, 0.5f, 0, 0}));
}

void celRampsFilterAsTheirMaterialSays() {
    scene::CelShade cel;
    const auto kind = [&](bool nearer, bool farther) {
        cel.rampSmooth = nearer;
        cel.rampSmoothFar = farther;
        scene::Scene s;
        s.materials.emplace_back();
        s.materials[0].cel = cel;
        s.meshes = {quad(0)};
        s.instances = {at(0, 0, 0, 0)};
        StateOnly r;
        r.load(s);
        const Camera camera = front();
        const FrameView f = FrameView::make(camera, 1280, 800);
        std::vector<Draw> draws, layers, blended;
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
        CHECK(draws.size() == 1);
        return FramePlan::uniformsFor(r, r, f, draws.at(0), 0).samplers[2].sampler;
    };
    CHECK(kind(false, false) == SamplerKind::Point && kind(true, true) == SamplerKind::Smooth);
    CHECK(kind(true, false) == SamplerKind::SmoothNear && kind(false, true) == SamplerKind::SmoothFar);
}

// With Terrain Detail on, the ground of a lot, the ground around it and the sand over that get finer
// together and hide their repeats. Roads and everything else stay as they are.
void terrainDetailChangesOnlyTheGround() {
    scene::Scene s;
    scene::Material ground, plain;
    ground.terrain = true;
    s.materials = {ground, plain};
    s.meshes = {quad(0), quad(1)};
    // Told apart by where they stand.
    s.instances = {at(0, 0, 0, 0), at(1, 1, 0, 0), at(1, 2, 0, 0), at(1, 3, 0, 0), at(1, 4, 0, 0)};
    s.instances[1].part = scene::Part::Skirt;
    s.instances[2].skirtSand = 1;
    s.instances[3].part = scene::Part::Skirt;
    s.instances[3].skirtRoad = true;
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 5);
    const auto finer = [&](int x) {
        const auto d = std::find_if(draws.begin(), draws.end(), [&](const Draw& draw) { return draw.instance->transform.m[3] == static_cast<float>(x); });
        if (d == draws.end()) return false;
        const FragmentUniforms u = FramePlan::uniformsFor(r, r, f, *d, 0).fragment;
        CHECK((u.uvTile[0] == 2 && u.uvTile[1] == 2) == (u.terrainTexture[3] == 1));
        return u.uvTile[0] == 2;
    };
    for (int x = 0; x < 5; ++x) CHECK(!finer(x));
    r.setTerrainTiles(6.5f);
    CHECK(finer(0) && finer(1) && finer(2) && !finer(3) && !finer(4));
}

// Ponds' water takes as much of the moonlight's colour as the outdoor light says, and none without one.
void pondWaterTakesTheMoonlight() {
    scene::Scene s;
    s.meshes = {quad(0)};
    s.materials = {scene::Material{}};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1 && FramePlan::pondUniformsFor(r, f, draws[0]).moonlight[3] == 0);
    scene::ObjectLighting light;
    light.moonlitWater = 0.5f;
    r.setObjectLighting(light);
    const PondUniforms u = FramePlan::pondUniformsFor(r, f, draws[0]);
    CHECK(u.moonlight[3] == 0.5f && u.moonlight[2] < 1 && u.moonlight[2] < 1.6f * u.moonlight[0]);
}

// Thin snow on the ground gets finer with the ground under it. Deep snow, hail and the snow on roofs stay
// as they are.
void terrainDetailMakesThinSnowFiner() {
    using Kind = scene::SnowCover::Kind;
    scene::Scene s;
    scene::Material m;
    m.roofLight = true;
    s.materials = {m};
    s.meshes = {quad(0)};
    const std::pair<Kind, float> snows[] = {{Kind::Over, 23.0f}, {Kind::Alone, 23.0f}, {Kind::Deep, 1.0f}, {Kind::Over, 4.0f}, {Kind::Roof, 8.0f}};
    for (const auto& [kind, tiles] : snows) {
        s.instances.push_back(at(0, static_cast<float>(s.instances.size()), 0, 0));
        s.instances.back().snow = {kind, false, {0, 0}, {tiles, tiles}};
    }
    StateOnly r;
    r.images = 1;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 5);
    for (const float detail : {0.0f, 6.5f}) {
        r.setTerrainTiles(detail);
        for (const Draw& d : draws) {
            const auto i = static_cast<std::size_t>(d.instance->transform.m[3]);
            const bool finer = detail > 0 && i < 2;
            const FragmentUniforms u = FramePlan::uniformsFor(r, r, f, d, 0).fragment;
            CHECK(u.snow[0] == static_cast<float>(snows[i].first));
            CHECK(std::fabs(u.snowRepeat[0] * snows[i].second - (finer ? 4.0f : 1.0f)) < 1e-5f && u.snowRepeat[2] == (finer ? 1.0f : 0.0f));
        }
    }
}

// Near the cursor a lot's deep snow is drawn by its see-through part, and a neighbor's stays whole.
void deepSnowOpensByCursor() {
    using ByCursor = scene::SnowCover::ByCursor;
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    for (const auto part : {ByCursor::Whole, ByCursor::Solid, ByCursor::SeeThrough}) {
        s.instances.push_back(at(0, static_cast<float>(s.instances.size()), 0, 0));
        s.instances.back().snow = {scene::SnowCover::Kind::Deep, false, {0, 0}};
        s.instances.back().snow.byCursor = part;
    }
    StateOnly r;
    r.images = 1;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 3);
    const auto parts = [&] {
        std::array<float, 3> out{};
        for (const Draw& d : draws) {
            const DrawUniforms all = FramePlan::uniformsFor(r, r, f, d, 0);
            const FragmentUniforms& u = all.fragment;
            out[static_cast<std::size_t>(d.instance->transform.m[3])] = u.snowRepeat[3];
            CHECK(FramePlan::depthFirst(d, all) == (u.snowRepeat[3] == 0));
            CHECK(u.snowRepeat[3] == 0 || (u.snowRepeat[0] == 3 && u.snowRepeat[1] == 4 && u.snowRepeat[2] == 5));
        }
        return out;
    };
    CHECK((parts() == std::array<float, 3>{0, 0, 0}));
    r.setSnowCursor(std::array<float, 3>{3, 4, 5});
    CHECK((parts() == std::array<float, 3>{0, 1, 2}));
    r.setSnowCursor(std::nullopt);
    CHECK((parts() == std::array<float, 3>{0, 0, 0}));
}

void objectsKeepTheirBumpsAtLowMaterialDetail() {
    scene::Scene s;
    scene::Material standard, sim;
    standard.normalMap = 0;
    sim.normalMap = 0;
    sim.simLighting = true;
    s.materials = {standard, sim};
    s.meshes = {quad(0), quad(1)};
    for (auto& mesh : s.meshes) {
        mesh.primitives[0].tangents = {1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
        mesh.primitives[0].uvs = {0, 0, 1, 0, 1, 1, 0, 1};
    }
    s.instances = {at(0, 0, 0, 0), at(1, 1, 0, 0), at(0, 2, 0, 0)};
    s.instances[0].part = scene::Part::Object;
    s.instances[1].part = scene::Part::Object;
    s.instances[2].part = scene::Part::Wall;
    StateOnly r;
    r.images = 1;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 3);
    const auto bumps = [&] {
        std::array<float, 3> out{};
        for (const Draw& d : draws) {
            out[static_cast<std::size_t>(d.instance->transform.m[3])] = FramePlan::uniformsFor(r, r, f, d, 0).fragment.normalMapped;
        }
        return out;
    };
    CHECK((bumps() == std::array<float, 3>{1, 1, 1}));
    r.setMaterialDetailBumps(false);
    CHECK((bumps() == std::array<float, 3>{1, 0, 0}));
    r.setMaterialDetailBumps(true);
    r.setBumpMapping(false);
    CHECK((bumps() == std::array<float, 3>{0, 0, 0}));
}

// Snow glints only with the option on and a light to catch, and hail never does.
void snowShimmers() {
    using Kind = scene::SnowCover::Kind;
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    const std::pair<Kind, float> snows[] = {{Kind::Deep, 1.0f}, {Kind::Over, 23.0f}, {Kind::Over, 4.0f}};
    for (const auto& [kind, tiles] : snows) {
        s.instances.push_back(at(0, static_cast<float>(s.instances.size()), 0, 0));
        s.instances.back().snow = {kind, false, {0, 0}, {tiles, tiles}};
    }
    StateOnly r;
    r.images = 1;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 3);
    const auto strongest = [&] {
        std::array<float, 3> out{};
        for (const Draw& d : draws) {
            out[static_cast<std::size_t>(d.instance->transform.m[3])] = FramePlan::uniformsFor(r, r, f, d, 0).fragment.shimmer[3];
        }
        return out;
    };
    const std::array<float, 3> none{};
    scene::ObjectLighting light;
    light.lights.emplace_back();
    r.setObjectLighting(light);
    CHECK(strongest() == none);
    r.setSnowShimmer(true);
    const auto on = strongest();
    CHECK(on[0] > on[1] && on[1] > 0 && on[2] == 0);
    r.setObjectLighting(scene::ObjectLighting{});
    CHECK(strongest() == none);
}

// With Tree Detail at High, a plant that has a detailed mesh is drawn with it at any distance.
void plantsAreDrawnInDetail() {
    scene::Scene s;
    s.materials = {scene::Material{}, scene::Material{}};
    s.meshes = {quad(0), quad(1)};
    s.instances = {at(0, 0, -5, 0), at(0, 1, 60, 0), at(0, -1, -5, 0)};
    s.instances[0].detailMesh = s.instances[1].detailMesh = 1;
    s.instances[2].detailMesh = 7;  // names no mesh
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    CHECK(FramePlan::meshShown(r, r.meshes(), 0) == 0);
    r.setDetailedTrees(true);
    CHECK(FramePlan::meshShown(r, r.meshes(), 0) == 1 && FramePlan::meshShown(r, r.meshes(), 1) == 1 && FramePlan::meshShown(r, r.meshes(), 2) == 0);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 3 && std::ranges::count_if(draws, [](const Draw& d) { return d.primitive->material == 1; }) == 2);
}

// A mesh with lists of fewer triangles is drawn with them when it is small in the picture, and not at
// all where the list is empty. The renderer keeps the lists behind the full one.
void smallMeshesAreDrawnLighter() {
    scene::Scene s;
    s.materials = {scene::Material{}};
    s.meshes = {quad(0)};
    s.meshes[0].primitives[0].lighter = {{0.01f, {0, 1, 2}}, {0.05f, {}}};
    s.instances = {at(0, 0, 0, 0)};
    const Camera camera = front();
    const auto drawn = [&](unsigned height, const StateOnly& r) {
        const FrameView f = FrameView::make(camera, height * 8 / 5, height);
        std::vector<Draw> draws, layers, blended;
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
        return draws;
    };
    StateOnly r;
    r.load(s);
    const auto full = drawn(40000, r), light = drawn(400, r), none = drawn(20, r);
    CHECK(full.size() == 1 && full[0].lighter == nullptr && full[0].count() == 6 && full[0].firstIndex() == full[0].primitive->firstIndex);
    CHECK(light.size() == 1 && light[0].count() == 3 && light[0].firstIndex() == light[0].primitive->firstIndex + 6);
    CHECK(none.empty());
    // A list that names a missing vertex is left out, as are those after it.
    s.meshes[0].primitives[0].lighter[0].indices[1] = 99;
    StateOnly broken;
    broken.load(s);
    CHECK(drawn(20, broken).size() == 1);
}

// Draws that differ only in where they stand are drawn as one, with their places in the list's order. A
// shape colour, another list of triangles or a surface drawn in its own way keeps a draw apart.
void repeatedMeshesAreDrawnAsOne() {
    scene::Scene s;
    s.materials = {scene::Material{}, scene::Material{}};
    s.materials[1].wireframe = true;
    s.meshes = {quad(0), quad(1)};
    for (int i = 0; i < 4; ++i) {
        s.instances.push_back(at(0, static_cast<float>(i), 0, 0));
    }
    s.instances.push_back(at(1, 0, 0, 0));
    s.instances.push_back(at(1, 1, 0, 0));
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 6);
    std::vector<DrawUniforms> uniforms;
    for (const Draw& d : draws) {
        uniforms.push_back(FramePlan::uniformsFor(r, r, f, d, 0));
    }
    std::vector<RepeatedDraw> repeated;
    std::vector<Place> places;
    FramePlan::repeatedDraws(draws, uniforms, repeated, places);
    CHECK(repeated.size() == 1 && places.size() == 4);
    if (repeated.size() != 1 || places.size() != 4) {
        return;
    }
    CHECK(repeated[0].count == 4 && repeated[0].place == 0);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(places[i][3] == draws[repeated[0].first + i].instance->transform.m[3]);
    }
    // The third differs in colour, then in its triangles.
    const std::size_t third = repeated[0].first + 2;
    uniforms[third].fragment.color[0] += 0.5f;
    FramePlan::repeatedDraws(draws, uniforms, repeated, places);
    CHECK(repeated.size() == 1 && repeated[0].count == 2 && places.size() == 2);
    uniforms[third].fragment.color[0] -= 0.5f;
    const GpuPrimitive::Lighter fewer{0.1f, 0, 3};
    draws[third].lighter = &fewer;
    FramePlan::repeatedDraws(draws, uniforms, repeated, places);
    CHECK(repeated.size() == 1 && repeated[0].count == 2);
    FramePlan::repeatedDraws({}, {}, repeated, places);
    CHECK(repeated.empty() && places.empty());
}

// The game's hair state keeps only alpha above 60 out of 255, where other blended surfaces keep
// nearly everything.
void blendedHairDropsLowAlpha() {
    scene::Scene s;
    scene::Material hair;
    hair.alpha = scene::AlphaMode::Blend;
    hair.blendedHair = true;
    scene::Material glass;
    glass.alpha = scene::AlphaMode::Blend;
    s.materials = {hair, glass};
    s.meshes = {quad(0), quad(1)};
    s.instances = {at(0, 0, 0, 0), at(1, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(blended.size() == 2);
    for (const Draw& d : blended) {
        const float cutoff = FramePlan::uniformsFor(r, r, f, d, 1).fragment.alphaCutoff;
        CHECK(cutoff == (d.material->blendedHair ? 60.5f / 255 : 0.01f));
    }
}

// A tree's leaves keep the pixels at their material's reference while it is solid, and at 40 while a
// shape colour makes it see-through.
void fadingLeavesKeepMoreOfTheirPixels() {
    scene::Scene s;
    scene::Material leaves;
    leaves.alpha = scene::AlphaMode::Mask;
    leaves.alphaReference = 126.5f / 255;
    s.materials = {leaves};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    const auto cutoff = [&](std::optional<std::array<float, 4>> color) {
        r.setShapeColor(0, color);
        std::vector<Draw> draws, layers, blended;
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
        draws.insert(draws.end(), blended.begin(), blended.end());
        return draws.size() == 1 ? FramePlan::uniformsFor(r, r, f, draws[0], 1).fragment.alphaCutoff : -1.0f;
    };
    CHECK(cutoff(std::nullopt) == 126.5f / 255);
    CHECK(cutoff(std::array<float, 4>{1, 1, 1, 1}) == 126.5f / 255);
    CHECK(cutoff(std::array<float, 4>{1, 1, 1, 0.4f}) == 39.5f / 255);
}

// A hair's groups may lie in the model in any order. The sort numbers decide, the lowest first and
// -1 before all, wherever each group is.
void blendedGroupsDrawByTheirSortNumbers() {
    scene::Scene s;
    scene::Material hair;
    hair.alpha = scene::AlphaMode::Blend;
    s.materials = {hair};
    scene::Mesh m = quad(0);
    const scene::Primitive first = m.primitives[0];
    m.primitives.clear();
    for (const int number : {-1, 1, 2, 4, 3}) {
        scene::Primitive p = first;
        p.alphaSort = number;
        m.primitives.push_back(p);
    }
    s.meshes = {m};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    std::vector<int> order;
    for (const Draw& d : blended) {
        order.push_back(d.primitive->alphaSort);
    }
    CHECK((order == std::vector<int>{-1, 1, 2, 3, 4}));
}

// Blended groups with the same sort number and the same box draw the later group first, as the game
// draws a skill meter's liquid (group 1) before its shell (group 0), whatever order they were built in.
void tiedBlendedGroupsDrawTheLaterGroupFirst() {
    scene::Scene s;
    scene::Material glass;
    glass.alpha = scene::AlphaMode::Blend;
    s.materials = {glass};
    scene::Mesh m = quad(0);
    const scene::Primitive first = m.primitives[0];
    m.primitives.clear();
    for (const int group : {0, 1}) {
        scene::Primitive p = first;
        p.groupIndex = group;
        m.primitives.push_back(p);
    }
    s.meshes = {m};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(blended.size() == 2 && blended[0].primitive->groupIndex == 1 && blended[1].primitive->groupIndex == 0);
}

void poolSurfaceDrawsLastWithTheCameraOverThePool() {
    scene::Scene s;
    scene::Material sheet;
    sheet.alpha = scene::AlphaMode::Blend;
    s.materials = {sheet, sheet, sheet, sheet};
    scene::Mesh water;
    for (int n = 0; n < 4; ++n) {
        const float z = -0.75f * static_cast<float>(n);
        scene::Primitive p;
        p.material = n;
        p.positions = {-20, -20, z, 20, -20, z, 20, 20, z, -20, 20, z};
        p.indices = {0, 1, 2, 0, 2, 3};
        water.primitives.push_back(p);
    }
    scene::poolwater::sortSheets(water);
    s.meshes = {water};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    for (const float back : {5.0f, 60.0f}) {
        Camera camera = front();
        camera.eye = {0, -back, 3};
        const FrameView f = FrameView::make(camera, 1280, 800);
        std::vector<Draw> draws, layers, blended;
        FramePlan::collectDraws(r, r, f, draws, layers, blended);
        std::vector<int> order;
        for (const Draw& d : blended) {
            order.push_back(d.primitive->material);
        }
        CHECK((order == std::vector<int>{3, 2, 1, 0}));
    }
}

// Opaque surfaces sharing a material draw together, so textures are bound less often. Roofs come
// first in the order placed, and a lower layer stays before a higher one.
void opaqueDrawsGroupByMaterial() {
    scene::Scene s;
    s.materials.resize(3);
    s.materials[2].layer = -18;
    s.meshes = {quad(1), quad(0), quad(1), quad(0), quad(1), quad(2)};
    for (int m = 0; m < 6; ++m) {
        s.instances.push_back(at(m, static_cast<float>(m), 0, 0));
    }
    s.instances[0].part = scene::Part::Roof;
    s.instances[1].part = scene::Part::Roof;
    for (std::size_t i = 2; i < 6; ++i) {
        s.instances[i].part = scene::Part::Object;
    }
    StateOnly r;
    r.load(s);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    std::vector<int> order;
    for (const Draw& d : draws) {
        order.push_back(static_cast<int>(d.instance->transform.m[3]));
    }
    CHECK((order == std::vector<int>{5, 0, 1, 3, 2, 4}));
}

void packedMeshesAreLaidOutInTheSharedBuffers() {
    scene::Mesh m = quad(0);
    scene::Mesh bad = quad(0);
    bad.primitives[0].indices = {0, 1, 9};  // reads past its vertices
    MeshData data;
    const std::vector<scene::Material> materials(1);
    const GpuMesh first = packMesh(m, materials, 0, data);
    const GpuMesh skipped = packMesh(bad, materials, 0, data);
    const GpuMesh second = packMesh(m, materials, 0, data);
    CHECK(first.primitives.size() == 1 && skipped.primitives.empty() && second.primitives.size() == 1);
    CHECK(first.primitives[0].firstVertex == 0 && second.primitives[0].firstVertex == 4);
    CHECK(second.primitives[0].firstIndex == 6);
    CHECK(data.vertices.size() == 8 * kVertexFloats && data.indices.size() == 12);
    CHECK(first.anyCullable && first.low[0] == -1 && first.high[2] == 1);
}

// The GPU vertex keeps position, texture and light-map coordinates and alpha as they are, colors as
// their bytes, and normals and tangents as half floats rounded to the nearest. Primitives without a
// light map, color or tangent share one run of extra parts.
void gpuVerticesPackAsTheyRead() {
    using namespace ts2::render;
    CHECK(halfFloat(1.0f) == 0x3C00 && halfFloat(-2.0f) == 0xC000 && halfFloat(0.0f) == 0 && halfFloat(65504.0f) == 0x7BFF);
    CHECK(halfFloat(1e6f) == 0x7C00 && halfFloat(5.960464477539063e-08f) == 0x0001 && halfFloat(1.0f + 1.0f / 4096) == 0x3C00);
    CHECK(halfFloat(1.0f + 3.0f / 4096) == 0x3C01 && halfFloat(1.0f + 6.0f / 4096) == 0x3C02 && halfFloat(0.3333333f) == 0x3555);
    std::vector<float> v(kVertexFloats);
    for (std::size_t i = 0; i < v.size(); ++i) {
        v[i] = static_cast<float>(i) * 0.25f - 1.0f;
    }
    v[11] = 128.0f / 255, v[12] = 1.0f, v[13] = 0.0f;
    std::uint8_t base[kGpuVertexBytes], extra[kGpuExtraBytes];
    gpuBase(v.data(), base);
    gpuExtra(v.data(), extra);
    float f[3];
    std::memcpy(f, base, sizeof f);
    CHECK(f[0] == v[0] && f[2] == v[2]);
    std::memcpy(f, base + kGpuUvOffset, sizeof f);
    CHECK(f[0] == v[6] && f[1] == v[7] && f[2] == v[8]);
    std::memcpy(f, extra + kGpuLightUvOffset, 2 * sizeof(float));
    CHECK(f[0] == v[9] && f[1] == v[10]);
    CHECK(extra[kGpuColorOffset] == 128 && extra[kGpuColorOffset + 1] == 255 && extra[kGpuColorOffset + 2] == 0 && extra[kGpuColorOffset + 3] == 255);
    std::uint16_t h[4];
    std::memcpy(h, base + kGpuNormalOffset, sizeof h);
    CHECK(h[0] == halfFloat(v[3]) && h[2] == halfFloat(v[5]) && h[3] == 0);
    std::memcpy(h, extra + kGpuTangentOffset, sizeof h);
    CHECK(h[0] == halfFloat(v[14]) && h[2] == halfFloat(v[16]));

    // Three primitives of 2, 3 and 1 vertices: only the second has a vertex with a color.
    std::vector<float> all(6 * kVertexFloats, 0.0f);
    for (std::size_t i = 0; i < 6; ++i) {
        std::fill_n(&all[i * kVertexFloats + 11], 3, 1.0f);
    }
    all[3 * kVertexFloats + 12] = 0.5f;
    CHECK(!hasExtra(&all[0]) && hasExtra(&all[3 * kVertexFloats]));
    GpuPrimitive a, b, c;
    a.firstVertex = 0, a.vertices = 2;
    b.firstVertex = 2, b.vertices = 3;
    c.firstVertex = 5, c.vertices = 1;
    GpuPrimitive* const list[3] = {&a, &b, &c};
    const auto streams = gpuStreams(all, list);
    CHECK(streams.base.size() == 6 * kGpuVertexBytes);
    CHECK(b.ownExtras && b.firstExtra == 0 && !a.ownExtras && !c.ownExtras && a.firstExtra == 3 && c.firstExtra == 3);
    CHECK(streams.extras.size() == 5 * kGpuExtraBytes);
    CHECK(streams.extras[1 * kGpuExtraBytes + kGpuColorOffset + 1] == 128 && streams.extras[3 * kGpuExtraBytes + kGpuColorOffset] == 255);
}

// A vertex's curvature is the mean over its edges of how far the normals at their ends differ over
// the edge's length.
void vertexCurvatureIsTheNormalsTurnPerLength() {
    using namespace ts2::render;
    ts2::scene::Primitive p;
    p.positions = {0, 0, 0, 0.1f, 0, 0, 0, 0.1f, 0};
    p.normals = {0, 0, 1, 1, 0, 0, 0, 0, 2};
    p.indices = {0, 1, 2};
    const auto c = vertexCurvature(p);
    const auto near = [](float a, double b) { return std::abs(a - b) < 1e-3; };
    CHECK(c.size() == 3 && near(c[0], std::sqrt(2.0) / 0.2) && near(c[1], (std::sqrt(2.0) / 0.1 + 10) / 2) && near(c[2], 5));
    // A flat surface doesn't bend, and without normals there is nothing to measure.
    p.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
    const auto flat = vertexCurvature(p);
    CHECK(flat.size() == 3 && flat[0] == 0 && flat[1] == 0 && flat[2] == 0);
    p.normals.clear();
    CHECK(vertexCurvature(p).empty());
    // Two triangles split along a texture seam: both copies of a seam vertex get the same curvature.
    ts2::scene::Primitive seam;
    seam.positions = {0, 0, 0, 0.1f, 0, 0, 0, 0.1f, 0, 0.1f, 0, 0, 0, 0.1f, 0, 0.1f, 0.1f, 0};
    seam.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 0};
    seam.indices = {0, 1, 2, 3, 5, 4};
    const auto split = vertexCurvature(seam);
    CHECK(split.size() == 6 && split[1] == split[3] && split[2] == split[4] && split[1] > 0);
}

// Linux's card list is read from its folders: cards in number order, their outputs and folders
// without a driver left out, and a broken memory file read as nothing.
void systemCardsAreReadFromTheirFolders() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-cards-test-" + std::to_string(std::random_device{}()));
    const auto write = [&](const fs::path& file, const std::string& text) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    };
    write(root / "card1" / "device" / "uevent", "DRIVER=amdgpu\nPCI_CLASS=30000\nPCI_ID=1002:73FF\n");
    write(root / "card1" / "device" / "boot_vga", "1\n");
    write(root / "card1" / "device" / "mem_info_vram_total", "8573157376\n");
    write(root / "card1" / "device" / "mem_info_vram_used", "536870912\n");
    write(root / "card0" / "device" / "uevent", "DRIVER=i915\nPCI_ID=8086:5916\n");
    write(root / "card0" / "device" / "mem_info_vram_total", "lots\n");
    write(root / "card0-HDMI-A-1" / "device" / "uevent", "DRIVER=i915\n");
    write(root / "card2" / "device" / "uevent", "PCI_ID=10DE:1C8D\n");
    write(root / "renderD128" / "device" / "uevent", "DRIVER=amdgpu\n");

    const auto cards = ts2::render::systemCards(root);
    CHECK(cards.size() == 2);
    if (cards.size() == 2) {
        CHECK(cards[0].name == "card0" && cards[0].driver == "i915" && cards[0].vendor == 0x8086 && cards[0].device == 0x5916);
        CHECK(!cards[0].bootDisplay && cards[0].memory == 0);
        CHECK(cards[1].name == "card1" && cards[1].driver == "amdgpu" && cards[1].vendor == 0x1002 && cards[1].device == 0x73ff);
        CHECK(cards[1].bootDisplay && cards[1].memory == 8573157376u && cards[1].memoryUsed == 536870912u);
        CHECK(ts2::render::describe(cards[1]) == "card1: PCI 1002:73ff, driver amdgpu, boot display, 8.0 GB of video memory, 512 MB in use");
    }
    CHECK(ts2::render::systemCards(root / "missing").empty());
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

// What a box covers in the picture, also when it reaches behind the camera.
void censoredBoxesCoverWholePixels() {
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1000, 500);
    const auto area = censorArea(f.viewProjection, {-1, -1, -1}, {1, 1, 1}, 1000, 500);
    CHECK(area.has_value());
    // The near face, nine units away, decides for the size and the depth.
    const float half = 250 / std::tan(0.4f) / 9;
    CHECK(area && area->x0 == static_cast<int>(std::floor(500 - half)) && area->x1 == static_cast<int>(std::ceil(500 + half)));
    CHECK(area && area->y0 == static_cast<int>(std::floor(250 - half)) && area->y1 == static_cast<int>(std::ceil(250 + half)));
    const auto& m = f.viewProjection.m;
    CHECK(area && std::abs(area->depth - (m[9] * -1 + m[11]) / 9) < 1e-5f);
    // A box the camera stands in covers all of the picture, at the near plane.
    const auto around = censorArea(f.viewProjection, {-1, -11, -1}, {1, -9, 1}, 1000, 500);
    CHECK(around && around->x0 == 0 && around->x1 == 1000 && around->y0 == 0 && around->y1 == 500 && around->depth == 1);
    CHECK(!censorArea(f.viewProjection, {-1, -30, -1}, {1, -20, 1}, 1000, 500));
    CHECK(!censorArea(f.viewProjection, {500, -1, -1}, {502, 1, 1}, 1000, 500));
}

// Each block has one colour, that of the pixel at its middle in a copy a tenth of the size.
void censorBlocksReadTheirMiddle() {
    std::vector<ts2::scene::ParticleVertex> cells;
    const CensorArea whole{0, 0, 100, 50, 0};
    appendCensorCells({20, 10, 60, 26, 0.5f}, whole, 100, 50, false, cells);
    CHECK(cells.size() == 8 * 8 * 6);
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    // The first block: five pixels wide and two tall. Its middle (22.5, 11) is in the copy's pixel (2, 1),
    // which stands for the view's pixel (25, 15).
    CHECK(near(cells[0].position[0], -0.6f) && near(cells[0].position[1], 0.6f) && cells[0].position[2] == 0.5f);
    CHECK(near(cells[2].position[0], -0.5f) && near(cells[2].position[1], 0.52f));
    CHECK(std::all_of(cells.begin(), cells.begin() + 6, [&](const auto& v) { return near(v.uv[0], 25.5f / 100) && near(v.uv[1], 15.5f / 50); }));
    CHECK(near(cells.back().position[1], 1 - 26.0f / 50 * 2) && near(cells[cells.size() - 2].position[0], 0.2f));
    // With its first row lowest the picture is read the other way up.
    cells.clear();
    appendCensorCells({20, 10, 60, 26, 0.5f}, whole, 100, 50, true, cells);
    CHECK(near(cells[0].uv[1], 1 - 15.5f / 50));
    // Nothing is read from outside the part there is.
    cells.clear();
    appendCensorCells({20, 10, 60, 26, 0.5f}, {40, 0, 50, 50, 0}, 100, 50, false, cells);
    CHECK(std::all_of(cells.begin(), cells.end(), [](const auto& v) { return v.uv[0] > 0.4f && v.uv[0] < 0.5f; }));
    // A hidden Sim has no blocks.
    cells.clear();
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 100, 50);
    const std::vector<ts2::scene::CensorBox> boxes{{{-1, -1, -1}, {1, 1, 1}, 1}};
    collectCensorCells(boxes, {1, 0}, f.viewProjection, 100, 50, whole, false, cells);
    CHECK(cells.empty());
    collectCensorCells(boxes, {0, 1}, f.viewProjection, 100, 50, whole, false, cells);
    CHECK(cells.size() == 8 * 8 * 6);
}

void filmGrainIsEvenAndMild() {
    const auto noise = ts2::render::filmGrainNoise();
    CHECK(noise.size() == std::size_t{ts2::render::kFilmGrainSide} * ts2::render::kFilmGrainSide);
    double sum = 0, squares = 0;
    for (const std::uint8_t v : noise) {
        const double level = v / 127.5 - 1;
        sum += level;
        squares += level * level;
    }
    const double mean = sum / static_cast<double>(noise.size()), spread = std::sqrt(squares / static_cast<double>(noise.size()));
    CHECK(std::abs(mean) < 0.05 && spread > 0.15 && spread < 0.4);
    CHECK(noise[std::size_t{ts2::render::kFilmGrainSide} * (ts2::render::kFilmGrainSide - 1)] == 128);
}

} // namespace

namespace {

void modelsSwingByTheirMaterial() {
    using Kind = scene::Swing::Kind;
    const auto same = [](float a, double b) { return std::abs(std::sin(a) - std::sin(b)) < 1e-4 && std::abs(std::cos(a) - std::cos(b)) < 1e-4; };
    CHECK((swingAt(nullptr, std::nullopt, 1) == std::array<float, 4>{}));
    scene::Material m;
    CHECK((swingAt(&m, std::nullopt, 1) == std::array<float, 4>{}));
    m.swing = scene::Swing{Kind::PondFish, 0.05f, 1.5f, 6};
    const auto fish = swingAt(&m, std::nullopt, 2);
    CHECK(fish[0] == 3 && same(fish[1], 90) && fish[2] == 0.05f);
    m.swing->kind = Kind::Banner;
    CHECK(same(swingAt(&m, std::nullopt, 2)[1], -90) && swingAt(&m, std::nullopt, 2)[0] == 4);
    m.swing = scene::Swing{};
    const auto bird = swingAt(&m, std::array<float, 4>{0.5f, 0.6f, 0, 0.25f}, 2);
    CHECK(bird[0] == 1 && same(bird[1], 60 + 1.57) && bird[2] == 0.6f);
    CHECK(swingAt(&m, std::nullopt, 2)[2] == 0);

    scene::Scene s;
    m.swing = scene::Swing{Kind::Fish, 0.02f, 1, 0};
    s.materials = {m};
    s.meshes = {quad(0)};
    s.instances = {at(0, 0, 0, 0)};
    StateOnly r;
    r.load(s);
    r.setLotTime(21);
    r.setTime(1);
    const Camera camera = front();
    const FrameView f = FrameView::make(camera, 1280, 800);
    std::vector<Draw> draws, layers, blended;
    FramePlan::collectDraws(r, r, f, draws, layers, blended);
    CHECK(draws.size() == 1);
    CHECK(!draws.empty() && same(FramePlan::uniformsFor(r, r, f, draws[0], 0).vertex.frame.swing[1], 10));
}

} // namespace

std::vector<Test> renderPlanTests() {
    return {
        {"Boxes are tested against the view", boxesAgainstTheView},
        {"Censored boxes cover whole pixels", censoredBoxesCoverWholePixels},
        {"Censor blocks read their middle", censorBlocksReadTheirMiddle},
        {"An imposter part's box holds its positions", imposterPartBoxes},
        {"A pool mirrors the view in its plane", aPoolMirrorsTheViewInItsPlane},
        {"GPU vertices pack as they read", gpuVerticesPackAsTheyRead},
        {"A vertex's curvature is how far the normals turn per length", vertexCurvatureIsTheNormalsTurnPerLength},
        {"A pool's mirror image is drawn only where read", aPoolMirrorIsDrawnOnlyWhereRead},
        {"A sea's mirror image is drawn only where read", aSeaMirrorIsDrawnOnlyWhereRead},
        {"A mirror's glass keeps its plane", aMirrorGlassKeepsItsPlane},
        {"A mirror reflects the view in its plane", aMirrorReflectsTheViewInItsPlane},
        {"A mirror's glass in view is found", aMirrorGlassInViewIsFound},
        {"Mirror glasses share images by plane", mirrorGlassesShareImagesByPlane},
        {"A pool's sun view is fitted as the game's", aPoolsSunViewIsFittedAsTheGames},
        {"The sun's view holds the whole lot", theSunSeesTheWholeLot},
        {"a lamp sees all around it", aLampSeesAllAroundIt},
        {"nothing a lamp sees is left out", nothingALampSeesIsLeftOut},
        {"the lamps that matter most cast shadows", theLampsThatMatterMostCastShadows},
        {"a lamp out of view keeps its shadows", aLampOutOfViewKeepsItsShadows},
        {"a lamp replacing another has room in the map", aLampReplacingAnotherHasRoomInTheMap},
        {"every lamp has its place in the map", everyLampHasItsPlaceInTheMap},
        {"a Sim keeps its place for shadows", aSimKeepsItsPlaceForShadows},
        {"a close view holds its Sim", aCloseViewHoldsItsSim},
        {"A frame view takes its fov and near plane as the game does", aFrameViewTakesItsFovAndNearPlane},
        {"Draws are sorted as the game sorts them", drawsAreSortedAsTheGameSortsThem},
        {"A hidden material is not drawn", aMaterialSetToHiddenIsNotDrawn},
        {"Instances sent out of order are drawn", instancesSentOutOfOrderAreDrawn},
        {"Texture references follow what is uploaded", textureReferencesFollowWhatIsUploaded},
        {"Textures slide, turn and grow", texturesSlideTurnAndGrow},
        {"The texture light scales only the materials that take it", textureLightScalesOnlyTheMaterialsThatTakeIt},
        {"A shape colour only changes the materials that take it", shapeColourOnlyChangesTheMaterialsThatTakeIt},
        {"A fading object sorts and writes depth as the game's", aFadingObjectSortsAndWritesDepthAsTheGames},
        {"A ghost is added to what is behind", aGhostIsAddedToWhatIsBehind},
        {"A solid shape colour keeps the material's blending", aSolidShapeColourKeepsTheMaterialsBlending},
        {"A fading object sorts and writes depth as the game's", aVampireIsMarkedForReflectionsOnly},
        {"Tiled textures step through their frames", tiledTexturesStepThroughTheirFrames},
        {"Cel ramps filter as their material says", celRampsFilterAsTheirMaterialSays},
        {"Terrain Detail changes only the ground", terrainDetailChangesOnlyTheGround},
        {"pond water takes the moonlight", pondWaterTakesTheMoonlight},
        {"deep snow opens by the cursor", deepSnowOpensByCursor},
        {"snow shimmers", snowShimmers},
        {"Terrain Detail makes thin snow finer", terrainDetailMakesThinSnowFiner},
        {"plants are drawn in detail", plantsAreDrawnInDetail},
        {"small meshes are drawn lighter", smallMeshesAreDrawnLighter},
        {"repeated meshes are drawn as one", repeatedMeshesAreDrawnAsOne},
        {"models swing by their material", modelsSwingByTheirMaterial},
        {"Blended hair drops low alpha", blendedHairDropsLowAlpha},
        {"Opaque draws group by material", opaqueDrawsGroupByMaterial},
        {"fading leaves keep more of their pixels", fadingLeavesKeepMoreOfTheirPixels},
        {"Blended groups draw by their sort numbers", blendedGroupsDrawByTheirSortNumbers},
        {"Tied blended groups draw the later group first", tiedBlendedGroupsDrawTheLaterGroupFirst},
        {"a pool's surface draws last with the camera over the pool", poolSurfaceDrawsLastWithTheCameraOverThePool},
        {"Packed meshes share their buffers", packedMeshesAreLaidOutInTheSharedBuffers},
        {"Linux's graphics cards are read from their folders", systemCardsAreReadFromTheirFolders},
        {"film grain is even and mild", filmGrainIsEvenAndMild},
        {"objects keep their bumps at low Material Detail", objectsKeepTheirBumpsAtLowMaterialDetail},
    };
}
