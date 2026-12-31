#pragma once

#include "formats/cobject.hpp"
#include "formats/scenegraph.hpp"
#include "scene/assets.hpp"
#include "scene/model_detail.hpp"
#include "scene/scene.hpp"
#include "scene/season_look.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::scene {

// Triangles being collected for one mesh, by material index.
using Surfaces = std::map<int, Primitive>;

// Where a skeleton's joints are in a pose, in the model's space, by lowercase joint name.
using Pose = std::map<std::string, Transform>;

// Whether a model's group is one of the game's shadows on nearby walls, which it shows or hides by
// the walls around the object (not worked out yet: they stay hidden on lots). Its ground shadow and
// shadows under other names are ordinary parts of the model.
bool isWallShadowGroup(const std::string& group);
// A standard material's environment cube reflection: its cube texture's name, the colour scale
// (stdMatEnvCubeCoef) and whether the cube turns with the camera (stdMatEnvCubeLockedToCamera).
struct EnvCubeSettings {
    std::string texture;
    std::array<float, 3> coef{0, 0, 0};
    bool lockedToCamera = false;
};
// The material's reflection, as the game's standard material turns it on: a mode other than
// "none", a cube named and a coefficient whose parts add to at least 0.003. Nothing otherwise.
std::optional<EnvCubeSettings> envCubeSettings(const scenegraph::Material& m);
// A lit standard material's specular colour scale (stdMatSpecCoef) and power, the game's
// stdMatSpecPower times 0.4. The game draws none unless the power is above 1 and the scale's parts
// add to more than 0.3.
struct SpecularSettings {
    std::array<float, 3> coef{0, 0, 0};
    float power = 0;
};
std::optional<SpecularSettings> specularSettings(const scenegraph::Material& m);
// Adds a vertex to a primitive, indexed in order.
void addVertex(Primitive& p, const std::array<float, 3>& position, const std::array<float, 3>& normal,
               const std::array<float, 2>& uv);
// Adds a flat quad (corners in order around it) facing along `facing`, wound so that it does.
void addQuad(Primitive& p, const std::array<std::array<float, 3>, 4>& corners, const std::array<float, 3>& facing,
             const std::array<std::array<float, 2>, 4>& uv);

// The sea lying over a lot's own ground, in the lot's coordinates: its level and the rectangles it
// covers (x0, y0, x1, y1). Ground elsewhere is dry however low it is.
struct LotSea {
    float level = 0;
    std::vector<std::array<float, 4>> areas;
    bool beachLot = false;

    bool covers(float x, float y) const {
        for (const auto& a : areas) {
            if (x >= a[0] && x <= a[2] && y >= a[1] && y <= a[3]) {
                return true;
            }
        }
        return false;
    }
};

// Builds a Scene from the game's assets: models, materials and textures are loaded once and shared
// by everything that uses them. Materials can be looked up by name, whether they come from the game
// (TXMT) or were made here (plain colors, texture cells, wall cutouts).
// A change made to a model's mesh data before it is built. `key` names it.
struct MeshEdit {
    std::string key;
    std::function<void(scenegraph::Mesh&)> apply;
    // Drawn in place of the changed mesh from kCoarseLevel on.
    std::function<std::optional<scenegraph::Mesh>()> coarse = nullptr;
};

struct ModelRecipe {
    std::string name;
    std::vector<scenegraph::MaterialOverride> overrides;
    std::optional<MeshEdit> edit;
    std::optional<scenegraph::Link> at;
    std::optional<Pose> places;  // joints as a lot saved them (see savedPoseModel)
    Assets::Character character;
    bool skinned = false;
    bool hair = false;
    bool drawShadows = false;
    std::vector<scenegraph::Shape> shapes;  // only their levels of detail
    bool severalJoints = false;
    ModelDetail detail;
    std::size_t primitives = 0;  // those after these were added later, such as snow

    bool looksDifferent(const ModelDetail& now) const;
    bool drawnCoarse() const;
};

class SceneBuilder {
public:
    explicit SceneBuilder(Assets& assets) : assets_(assets) {}

    // The mesh of a model with these material overrides, built on first use. -1 when it has nothing
    // to draw. Each shape is placed where its reference sits in the model's transform tree. With
    // `edit`, the model's mesh data is changed first, as skinnedModel() does. With `at`, the model is
    // the resource at that key, whatever its name, as a part's reference list names it. With `hair`,
    // the model is a Sim's hair part (see material()).
    int model(const std::string& name, const std::vector<scenegraph::MaterialOverride>& overrides, const MeshEdit* edit = nullptr,
              const scenegraph::Link* at = nullptr, bool hair = false);
    // The same with its meshes skinned to a pose (named `poseName`, for sharing): each vertex follows
    // its joints, from the bind pose to where `pose` has them.
    int posedModel(const std::string& name, const std::vector<scenegraph::MaterialOverride>& overrides, const Pose& pose,
                   const std::string& poseName);

    // The same with its joints placed as a lot saved them: each saved joint's place relative to its
    // parent replaces the model's own, and the shapes under it move along (a dining chair pushed under
    // a table). Skinned vertices stay as model() leaves them. `boneKey` gets the name bone() knows the
    // result by, which is the model's own name when no joint moved.
    int savedPoseModel(const std::string& name, const std::vector<scenegraph::MaterialOverride>& overrides,
                       std::span<const cobject::SavedJoint> joints, std::string& boneKey);

    // The same left in its bind pose, skinned to be posed when drawn (see Primitive and Mesh::skin).
    // Groups without skinning data are placed as model() places them.
    // With `edit`, the model's mesh data is changed first (a newborn's blended face). Models built
    // with different edits are kept apart by the edit's key.
    int skinnedModel(const std::string& name, const std::vector<scenegraph::MaterialOverride>& overrides,
                     const MeshEdit* edit = nullptr, const scenegraph::Link* at = nullptr, bool hair = false);
    // Joints and morphs keep their places in the lists, with new ones after them. What was added to `old`,
    // such as snow, stays.
    std::optional<Mesh> remade(const Mesh& old, const std::vector<Material>& materials);
    // The box a model's shapes take in its own space, as the game measures a model: every group of
    // the level of detail drawn, with the ones that draw nothing (Null materials, a mirror's bounding
    // box) and its shadows. Nullopt for a model that can't be read or has no vertices.
    std::optional<std::pair<std::array<float, 3>, std::array<float, 3>>> modelBox(const std::string& name);
    // The morphs a model's meshes list as its scene record keeps their weights: each mesh's morphs in
    // turn, each pair once, an empty pair for no morph included. Empty for a model with none or one
    // that can't be read.
    std::vector<scenegraph::Mesh::Morph> savedMorphNames(const std::string& name);
    // A model's shape with where it sits in the model, the joint it follows (its own node when named,
    // else the nearest named one above, empty for none) and where it sits from that joint.
    struct ModelShape {
        scenegraph::Shape shape;
        Transform place;
        std::string node;
        Transform fromNode;
        int block = -1;  // the shape node's, -1 for none
        // The plane a mirror's camera reflects this shape's glass in, in the model (see
        // scenegraph::SceneNode::Reflection). Unset for shapes no camera names.
        std::optional<std::array<float, 4>> mirrorPlane;
    };
    // A model's shapes and its joints: by the index meshes skin to, each one's rest place in the
    // model, and the joints that nodes drawing shapes follow.
    struct ModelShapes {
        std::vector<ModelShape> shapes;
        std::map<int, std::string> joints;
        Pose rests;
        std::set<std::string> shapeJoints;
        Pose places;  // the joints as the lot saved them
    };
    // What a buildModel call asks for, as its parts read it.
    struct ModelRequest {
        const std::string& name;
        const std::vector<scenegraph::MaterialOverride>& overrides;
        const Pose* pose;
        bool skinned;
        bool hair;
        const Mesh* old = nullptr;
        const std::vector<Material>* materials = nullptr;
    };
    std::optional<ModelShapes> readModelShapes(const std::string& name, const Pose* places, const std::string& boneKey,
                                               const scenegraph::Link* at);
    scenegraph::Shape readShape(std::span<const std::uint8_t> data);
    std::vector<std::pair<std::size_t, scenegraph::Mesh>> drawnMeshes(const scenegraph::Shape& shape, const std::string& name, const MeshEdit* edit);
    std::optional<scenegraph::Mesh> readShapeMesh(const scenegraph::Shape& shape, std::size_t item, const std::string& name, const MeshEdit* edit);
    std::optional<Primitive> groupPrimitive(const ModelRequest& request, const ModelShapes& model, const ModelShape& placed,
                                            const scenegraph::Mesh& data, const scenegraph::Group& group, Mesh& mesh, bool& severalJoints);
    void addPickMeshes(const ModelRequest& request, const ModelShapes& model, const ModelShape& placed, const scenegraph::Mesh& data, Mesh& mesh);
    int composedFace(const scenegraph::Material& m);
    std::string faceSkin(const std::string& texture, const std::string& material);
    void readMaps(const scenegraph::Material& m, bool deprecated, Material& out);
    void readCelShade(const scenegraph::Material& m, Material& out);

    // Where a named node of a model sits in it, once the model has been built.
    const Transform* bone(const std::string& model, const std::string& node) const;
    // The joint (lower case) that every shape of a built model hangs under, unskinned, so that the
    // whole drawn model moves with it (a dining chair's seat joint). Null for other models.
    const std::string* followJoint(const std::string& model) const;

    // Names the texture for a face whose skin is missing.
    void setFaceStandIn(std::function<std::string()> texture) { faceStandIn_ = std::move(texture); }

    // A material by name, -1 when there is no such material. With `hair`, for a Sim's hair part: the
    // game draws that part's SimStandardMaterial materials as SimHair. `asType` reads the material as
    // that type instead of its own.
    int material(const std::string& name, bool hair = false, std::string_view asType = {});
    bool drawsNothing(const std::string& name);

    // A game material (by name) whose texture is drawn over other textures (`under`, bottom first),
    // as one image: a Sim's clothing over its skin. Known afterwards as `name`.
    // Textures in `over` are drawn over it, bottom first. The first `skinLayers` of `under` are the
    // Sim's skin: an opaque material then keeps in its texture's alpha how much skin shows (see
    // Material::skin).
    int layeredMaterial(const std::string& name, const std::string& material, const std::vector<std::string>& under,
                        const std::vector<std::string>& over = {}, std::size_t skinLayers = 0);
    // A game material (by name) drawn with `textures` laid one over another (bottom first) instead
    // of its own texture, which it may lack. Known afterwards as `name`. The first `skinLayers` are
    // the Sim's skin, as for layeredMaterial. -1 when the material is missing.
    int compositeMaterial(const std::string& name, const std::string& material, const std::vector<std::string>& textures,
                          std::size_t skinLayers, std::string_view asType = {});

    // A plain colored material.
    int colorMaterial(const std::string& name, const std::array<float, 3>& color, bool doubleSided = false);
    // A plain see-through color (its alpha last), unlit, blended over what lies behind it, on draw
    // layer `layer`.
    int blendedColorMaterial(const std::string& name, const std::array<float, 4>& color, int layer);
    // A pool's water surface (see Material::poolSurface) waved by the bump map `bump`, on draw layer
    // `layer`, `tint` added to it (the game's pools add 0, 0.25, 0.5). `murk` (0 to 1, 0 in the game)
    // dims its mirror image and hides more of what is under it. -1 when the bump map is missing.
    int poolSurfaceMaterial(const std::string& name, const std::string& bump, const std::string& caustics, int layer,
                            const std::array<float, 3>& tint = {0, 0.25f, 0.5f}, float murk = 0);
    // The water in a lot's ponds (see Material::pondWater), on draw layer `layer`, its ripples the
    // normal maps of the bump maps `ripples`. -1 when its textures are missing.
    int pondWaterMaterial(const std::string& name, const std::string& cube, const std::array<std::string, 2>& ripples, int layer);
    // The ice on a frozen pond (see Material::pondIce), showing the texture `ice`. `cube` is only there for
    // the water's shader. -1 when a texture is missing, as without Seasons.
    int pondIceMaterial(const std::string& name, const std::string& cube, const std::string& ice, int layer);
    // A pool wall's covering: the material `name`, lit by the pools' caustics. Returns the name to
    // find it by, or `name` when that material is missing.
    std::string poolWallMaterial(const std::string& name);
    // The pools' floor caustics alone, added over what is below: the ground under ponds drawn like
    // pools (not in the original game). Adds nothing when the pools' caustics aren't drawn.
    int causticsOverlayMaterial(const std::string& name);
    // A texture shown as it is, unlit, blended over what lies behind it by each vertex's alpha alone
    // (the texture's own alpha left out), on draw layer `layer`. -1 when the texture is missing.
    int blendedTextureMaterial(const std::string& texture, int layer);
    // The cube texture `cube` seen along the reflected view in the world, times `scale`, unlit,
    // `alpha` see-through, on draw layer `layer`. -1 when the cube is missing.
    int cubeReflectionMaterial(const std::string& name, const std::string& cube, const std::array<float, 3>& scale, float alpha,
                               int layer);
    // A beach lot's sea (see Material::skirtSea), rippled by the bump map `bump`, on draw layer
    // `layer`, with cubeReflectionMaterial's look where it can't be drawn. With `caustics`, the
    // flipbook the pools' caustics play from, for a sea drawn with them (not in the original game).
    // -1 when the bump map or the cube is missing.
    int skirtSeaMaterial(const std::string& name, const std::string& bump, const std::string& cube, const std::array<float, 3>& scale,
                         float alpha, int layer, const std::string& caustics = {});
    // A particle sprite as the game's StandardParticlesMaterial draws it: the texture (clamped)
    // times `color`, unlit, from both sides, added over what lies behind it or blended, on draw
    // layer `layer`. -1 when the texture is missing.
    int particleMaterial(const std::string& texture, const std::array<float, 4>& color, bool added, int layer);
    // A texture shown as it is, tinted by `shade`.
    int textureMaterial(const std::string& texture, float shade = 1.0f, bool doubleSided = false);
    // One cell of a texture laid out as a grid (counted from the top left), resampled to 128 pixels
    // square so that the cell repeats on its own.
    int textureCellMaterial(const std::string& texture, int columns, int rows, int column, int row,
                            const std::array<float, 3>& color);
    // The part of a texture between fractions (u0, v0) and (u1, v1) of its size, resampled.
    int textureRegionMaterial(const std::string& texture, double u0, double v0, double u1, double v1, std::uint32_t width,
                              std::uint32_t height, const std::array<float, 3>& color);
    // A terrain texture with its detail texture ("<name>_detail", `repeats` times across it) laid
    // over by the detail's alpha (see Material::terrain), tinted by `shade`. Canvas (opaque) or paint
    // (a layer).
    int terrainMaterial(const std::string& texture, int repeats, float shade, bool paint);
    // The ground storey's tile grid in Buy and Build modes, as the game's floorGridBlack material
    // draws it: the floor-grid texture in black at 0.775 of its alpha, laid over the ground as a
    // layer, and over the water of pools. With `underPonds` it is drawn before water that looks like a
    // pool's, which then covers it. -1 when the texture is missing.
    int groundGridMaterial(bool underPonds = false);
    // An upper storey's grid, as the game's floorGridWhite (floorGridWhiteActiveLevel on the storey
    // looked at): white times the texture's alpha added to what is there times that alpha, where the
    // alpha is above 50 of 255. -1 when the texture is missing.
    int upperGridMaterial(bool active);
    // A wall covering with a door or window's wall mask cut out of it: alpha below half in the mask
    // is a hole (see Material::mask). The mask runs right to left across the face when its material's
    // tsMirrorWallMask is 1. -1 when either is missing.
    int maskedMaterial(const std::string& covering, const std::string& mask);
    // Each of the scene's images by what it was made from (a texture's name, or a name and how it was
    // made), empty for images made for this scene alone such as light maps. Builders on the same
    // assets make the same image from the same key, so scenes joined later can share them.
    std::vector<std::string> imageKeys() const;
    // Forgets the models built so far, for a builder whose scene's meshes were taken away: the next
    // use of each builds it again. What was made from a mesh goes too, as its number is given out again.
    void forgetModels() {
        models_.clear();
        fenceParts_.clear();
        snowed_.clear();
    }

    // Adds the collected surfaces as a mesh. -1 when there is nothing in them.
    int addMesh(const std::string& name, Surfaces surfaces);

    // Places a mesh and returns the instance, or nullptr when the mesh is -1.
    Instance* place(int mesh, const std::string& name, const Transform& transform, Part part = Part::Other, int level = 0);

    // Whether models' shadows on walls are drawn too (the neighborhood draws all of its trees' shadows).
    void setDrawShadows(bool draw) { drawShadows_ = draw; }
    // Images drawn already, by their keys (see imageKeys), with their sizes. The scene gets an image of that
    // size without pixels in their place.
    using DrawnImages = std::map<std::string, std::array<std::uint32_t, 2>>;
    void setDrawnImages(DrawnImages images) { drawnImages_ = std::move(images); }
    void setKeepPixels(bool keep) { keepPixels_ = keep; }
    void setPlaceSims(bool place) { placeSims_ = place; }
    bool placeSims() const { return placeSims_; }
    // Whether lots' ponds are drawn like pools, with their surface, depth tint and caustics. Not in
    // the original game, which draws them with its waterOnTerrain material.
    void setPoolStylePonds(bool on) { poolStylePonds_ = on; }
    bool poolStylePonds() const { return poolStylePonds_; }
    // Whether the sea around a lot gets a colour that deepens with the water and the pools' caustics on
    // the ground under it, its surface left clear but for its reflection. Not in the original game.
    void setPoolStyleSea(bool on) { poolStyleSea_ = on; }
    bool poolStyleSea() const { return poolStyleSea_; }
    // Whether lots are joined to the ground around them without the game's seams: the skirt follows
    // the lot's edge between its tile corners, and the lot's paints reach its far edges, where saved
    // strength maps can hold 0. In a neighborhood, the sea bed is drawn going on around its beach lots.
    // Not in the original game.
    void setSmoothLotSkirts(bool on) { smoothLotSkirts_ = on; }
    bool smoothLotSkirts() const { return smoothLotSkirts_; }
    // The season the plants and outdoor objects added from now on wear.
    void setSeason(const SeasonLook& season);
    // The next material() reads those with `part` (lowercase) in their name from their file again.
    void forgetMaterials(const std::string& part) {
        std::erase_if(materials_, [&](const auto& known) { return known.first.find(part) != std::string::npos; });
    }
    const SeasonLook& season() const { return season_; }
    // A model's and a material's name as that season shows it (see seasonModelName). With `sheltered` as an
    // object under a roof wears it, here and below.
    std::string seasonModel(const std::string& name, bool sheltered = false);
    std::string seasonMaterial(const std::string& name, bool sheltered = false);
    std::vector<scenegraph::MaterialOverride> seasonMaterials(std::vector<scenegraph::MaterialOverride> overrides, bool sheltered = false);
    // Lets an instance placed in the builder's season change with it later, when its model has looks for the seasons.
    void markSeasonal(Instance& instance, const std::vector<scenegraph::MaterialOverride>& colours, bool sheltered = false);
    // The model much snow draws over this one (see seasonExtraName), empty for none, and the model's
    // `mesh` with it.
    std::string snowModel(const std::string& name, bool sheltered = false);
    int withSnowModel(const std::string& name, int mesh, bool sheltered = false);
    // A fence's mesh in two: what always shows, and the part that goes with the walls down (a greenhouse
    // wall above its foot), each -1 when there is none.
    struct FenceParts {
        int always = -1, wallsShown = -1;
    };
    FenceParts fenceParts(int mesh);
    // Where Build mode lets a floor go on the storeys above the ground (grid level, tile x, y), for
    // their grid. Unset, those storeys get no grid.
    using FloorAllowed = std::function<bool(int level, int x, int y)>;
    void setFloorAllowed(FloorAllowed allowed) { floorAllowed_ = std::move(allowed); }
    const FloorAllowed& floorAllowed() const { return floorAllowed_; }
    // The sea over the lot's own ground, none on a dry lot. With smooth lot skirts the lot's sea bed is
    // rounded under it (see Heights::drawnGrid).
    void setLotSea(std::optional<LotSea> sea) { lotSea_ = std::move(sea); }
    // The sea that rounds the lot's drawn sea bed: only with smooth lot skirts.
    std::optional<LotSea> edgeSea() const { return smoothLotSkirts_ ? lotSea_ : std::nullopt; }

    std::size_t missingModels = 0, missingMaterials = 0;

    // The scene built so far.
    Scene& scene() { return scene_; }
    Assets& assets() { return assets_; }
    // The scene's image of a texture, added on first use. -1 when it is missing.
    int image(const std::string& texture);
    // Null when it can't be read. It stays valid until another image is added.
    const Image* imageWithPixels(int index);
    // A cube texture's index in Scene::envCubes, loaded once per name. -1 when it is missing or broken.
    int envCube(const std::string& texture);

private:
    // `places`: joints' places relative to their parents that replace the model's own (see
    // savedPoseModel), its bones then known as `boneKey`.
    int buildModel(const std::string& name, const std::vector<scenegraph::MaterialOverride>& overrides, const Pose* pose,
                   bool skinned = false, const Pose* places = nullptr, const std::string& boneKey = {},
                   const MeshEdit* edit = nullptr, const scenegraph::Link* at = nullptr, bool hair = false);
    std::optional<Mesh> buildMesh(const ModelRequest& request, const ModelShapes& model, const MeshEdit* edit, Mesh mesh, bool& skinnedGroups,
                                  bool& severalJoints);
    // A bump map's normal map (see Assets::normalMap), -1 when it is missing.
    int normalMap(const std::string& texture);
    // A wall covering's normal map, as the game gives walls one, -1 for none.
    int wallNormalMap(const scenegraph::Material& m);
    // Textures drawn one over another by their alpha, bottom first, at the smallest one's size, opaque.
    int layeredImage(const std::vector<std::string>& textures);
    // A composite layer: its texture and, for a masked layer, its mask and amount (0 to 255).
    struct ImageLayer {
        std::string texture;
        std::string mask;
        std::uint8_t amount = 255;
    };
    // The same with masks: a masked layer covers by its mask's green channel and its amount. A layer
    // whose mask is missing is left out. With `skinLayers`, the alpha is how much of those first
    // layers still shows, 255 where nothing covers them.
    // What a composite keeps of its first layer's mask: nothing, its alpha in DXT1 or in 8-bit colour.
    enum class CompositeAlpha { None, Dxt1, Rgba };
    int layeredImage(const std::vector<ImageLayer>& layers, std::size_t skinLayers = 0, CompositeAlpha alpha = CompositeAlpha::None);
    // The same made as the game makes it, a DXT1 picture (see BlockComposite). Empty when the game
    // wouldn't start one from the bottom layer, which is then drawn in 8-bit colour. `sources` holds
    // the layers' textures and then their masks, `maskOf` each layer's mask there (-1 for none).
    std::optional<Image> blockComposite(const std::vector<ImageLayer>& layers, const CompositeSources& sources,
                                        const std::vector<int>& maskOf, CompositeAlpha alpha);
    // A wall covering's material with `maskTexture` as its wall mask (see maskedMaterial). -1 when
    // either is missing.
    int cutMaterial(const std::string& name, const std::string& covering, const std::string& maskTexture, bool mirrored);
    int addImage(Image image);
    int addMaterial(const std::string& key, Material m);

    Assets& assets_;
    Scene scene_;
    bool drawShadows_ = false;
    bool placeSims_ = true;
    bool keepPixels_ = true;
    DrawnImages drawnImages_;
    std::map<int, Image> pixels_;
    std::optional<int> knownImage(const std::string& key);
    bool poolStylePonds_ = false;
    bool poolStyleSea_ = false;
    bool smoothLotSkirts_ = false;
    SeasonLook season_;
    std::map<std::string, std::string> seasonModels_, seasonMaterials_, snowModels_;  // by seasonKey
    std::map<std::string, bool> hasSeasons_;  // by plain name
    std::map<int, int> snowed_;                                                         // a mesh and the same under snow
    std::map<int, FenceParts> fenceParts_;  // by the whole fence's mesh
    FloorAllowed floorAllowed_;
    std::optional<LotSea> lotSea_;
    std::map<std::string, int> models_, materials_, images_, envCubes_;
    std::map<std::string, bool> drawsNothing_;
    std::map<std::string, std::map<std::string, Transform>> bones_;
    std::map<std::string, std::string> followJoints_;  // see followJoint, by the name bone() takes
    // Each model's joints at rest relative to their parents, by lower-case model and joint name, read once.
    struct RestJoint {
        std::array<float, 3> translation{};
        std::array<float, 4> rotation{0, 0, 0, 1};
    };
    std::map<std::string, std::map<std::string, RestJoint>> restJoints_;
    std::function<std::string()> faceStandIn_;
    std::map<std::string, std::string> baseTextures_;  // game materials' base textures, by material key
};

} // namespace ts2::scene
