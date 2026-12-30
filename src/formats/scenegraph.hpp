#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The game's 3D scenegraph resources. Each is an RCOL container: links to other resources, the
// type ids of its blocks, then the blocks, each starting with its class name, id and version.
// Blocks don't store their length, so a reader has to understand every block before the one it
// wants. The readers here take the first block, which is the one that names the resource.
namespace ts2::scenegraph {

constexpr std::uint32_t kScenegraphGroup = 0x1C0532FA;

struct Link {
    std::uint32_t type = 0;
    std::uint32_t group = 0;
    std::uint32_t instance = 0;
    std::uint32_t instanceHigh = 0;

    bool operator==(const Link&) const = default;
};

struct Container {
    std::vector<Link> links;
    std::vector<std::uint32_t> blockTypes;
};

// Mesh data (GMDC, cGeometryDataContainer).
struct Element {
    std::uint32_t identity = 0;     // what it holds: positions, normals, texture coordinates...
    std::uint32_t blockFormat = 0;  // 0 one float, 1 two, 2 three, 4 four bytes
    std::uint32_t setFormat = 0;
    // Which one of the link's elements of this identity it is: a second set of texture coordinates
    // is stream 1, and a morph's deltas are in streams 0-3.
    std::uint32_t stream = 0;
    std::uint32_t count = 0;
    std::vector<std::uint8_t> data;
};
constexpr std::uint32_t kPositions = 0x5B830781;
constexpr std::uint32_t kNormals = 0x3B83078B;
constexpr std::uint32_t kTextureCoordinates = 0xBB8307AB;
constexpr std::uint32_t kColors = 0xDB830795;  // four bytes per vertex: blue, green, red, alpha
constexpr std::uint32_t kBlendIndices = 0xFBD70111;
constexpr std::uint32_t kBlendWeights = 0x3BD70105;
constexpr std::uint32_t kTangents = 0x89D92BA0;  // three floats per vertex, for normal maps
// Morphs: a vertex moves by up to four deltas, one per stream, each scaled by the weight of the morph
// its stream's byte of the target indices names (an index into Mesh::morphs).
constexpr std::uint32_t kPositionDeltas = 0x5CF2CFE1;  // three floats per vertex
constexpr std::uint32_t kNormalDeltas = 0xCB6F3A6A;    // three floats per vertex, none on faces
constexpr std::uint32_t kMorphIndices = 0xDCF2CFDC;    // four bytes per vertex, one per stream

// The elements one part of the mesh draws from.
struct ElementLink {
    std::vector<std::uint16_t> elements;  // indices into Mesh::elements
    std::uint32_t vertexCount = 0;
    // By kind (positions, normals, texture coordinates): when set, vertex i takes item aliases[k][i]
    // of the link's elements of that kind.
    std::array<std::vector<std::uint16_t>, 3> aliases;
};

struct Group {
    std::string name;
    std::uint32_t primitive = 0;  // 2: triangle list
    std::uint32_t link = 0;       // index into Mesh::links
    std::vector<std::uint16_t> indices;
    // Called opacity in modding tools, but it orders the model's blended groups (see
    // scene::Primitive::alphaSort). Signed: 0xFFFFFFFF is -1.
    std::uint32_t opacity = 0;
    // The joints its vertices are skinned to: a vertex's blend indices pick from this list, whose
    // entries index Mesh::inverseBinds.
    std::vector<std::uint16_t> bones;
};
constexpr std::uint32_t kTriangleList = 2;

struct Mesh {
    Container container;
    std::uint32_t version = 0;
    std::string name;
    std::vector<Element> elements;
    std::vector<ElementLink> links;
    std::vector<Group> groups;
    // Per joint (by the joint index the model's transform nodes carry): the transform from the model
    // into the joint's own space in the bind pose, a rotation then a translation.
    struct InverseBind {
        std::array<float, 4> rotation{0, 0, 0, 1};  // quaternion x, y, z, w
        std::array<float, 3> translation{};
    };
    std::vector<InverseBind> inverseBinds;
    // The morphs its morph streams can take, each by its blend group and name ("faceblends",
    // "y_nose"), which clips name to weigh it. Many meshes list an empty pair first, for no morph.
    struct Morph {
        std::string group, name;
    };
    std::vector<Morph> morphs;

    // The meshes the game tests the mouse against instead of the drawn groups. An unskinned mesh has
    // a bounding mesh, and a skinned one has a hull per joint (by joint index), each moved by its joint.
    // A mesh with neither can't be clicked. Light glows, rays and shadows are left out of them.
    struct Hull {
        std::vector<float> points;  // three per point, in the model for the bounding mesh and in its joint's own space for a hull
        std::vector<std::uint16_t> indices;  // three per triangle
    };
    Hull bounds;
    std::vector<Hull> hulls;
    bool hullsRead = false;  // false for a mesh with a broken end, which is clicked by its groups

    // In lower case.
    std::vector<std::string> noShadow;

    // An element of the link with this identity, or null.
    const Element* find(const ElementLink& link, std::uint32_t identity) const;
};
Mesh parseMesh(std::span<const std::uint8_t> data);

// Floats of an element (one, two or three per item).
std::vector<float> floats(const Element& element);

// Floats of the link's element with this identity, one item per vertex of the link (aliases
// applied). Empty when the link has no such element or an alias points past its items. `nth` picks
// among elements of the same identity (a second set of texture coordinates).
std::vector<float> vertexFloats(const Mesh& mesh, const ElementLink& link, std::uint32_t identity, std::size_t nth = 0);

// Shape (SHPE, cShape): the geometry nodes it draws and the material of each mesh group.
struct ShapePart {
    std::string group;
    std::string material;
};
struct Shape {
    Container container;
    std::uint32_t version = 0;
    std::string name;
    std::vector<std::string> geometryNodes;  // per item, by name (empty when linked)
    // Per item: the index in the container's links of its geometry node, for shapes before
    // version 8 and items that refer to the node instead of naming it.
    std::vector<std::optional<std::uint32_t>> geometryLinks;
    std::vector<std::uint32_t> detailLevels;  // per item: the level of detail it is drawn at
    std::vector<std::uint32_t> namedLevels;
    std::vector<ShapePart> parts;
};
Shape parseShape(std::span<const std::uint8_t> data);

// Resource node (CRES) and geometry node (GMND): only their links are read.
Container parseContainer(std::span<const std::uint8_t> data);

// The node tree of a resource node (CRES): transform nodes (joints, slots, routing points), shape
// references and light references, each with a local transform. Shapes are drawn and lights shine
// at their reference's place in the tree (a light is known by its node's name). Nodes are indexed
// by block, and other blocks are kept as empty nodes.
struct DataValue;
struct SceneNode {
    // ModelRef: a resource node inside the tree, naming another model ("<name>_cres") drawn at its
    // place. DataList: a data list extension (see DataValue). ViewerRef: a camera's node, such as a
    // mirror's reflection camera, with its place and children but nothing drawn.
    enum class Kind { Other, Root, Transform, ShapeRef, LightRef, ModelRef, DataList, ViewerRef };
    Kind kind = Kind::Other;
    std::string name;
    std::vector<std::uint32_t> children;  // block indices
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};  // quaternion x, y, z, w
    std::int32_t joint = -1;                    // a transform node's joint index, -1 for none
    std::vector<std::uint32_t> shapeLinks;     // indices into the container's links
    std::vector<std::uint32_t> extensions;     // a transform or model node's extension blocks (block indices)
    // A bone data extension block (cBoneDataExtension): three words, a weight and a rotation.
    struct BoneData {
        std::array<std::uint32_t, 3> words{};
        float weight = 0;
        std::array<float, 4> rotation{0, 0, 0, 1};  // quaternion x, y, z, w
    };
    std::optional<BoneData> boneData;
    std::shared_ptr<const DataValue> dataList;  // a DataList node's list
    // A Create-A-Sim picture camera's lens (a ViewerRef node of class cViewerRefNode, version 14): its
    // view from top to bottom in radians and its near and far planes. Unset for other cameras.
    struct Lens {
        float fovY = 0, nearPlane = 0, farPlane = 0;
    };
    std::optional<Lens> lens;
    // A mirror's camera (a ViewerRef node of class cViewerRefNodeRecursive): the shape node of the
    // glass it reflects in (a block index) and the plane it mirrors and clips at, (a, b, c, d) with
    // a unit normal, in that node's own place. The plane comes from this data, not from the glass,
    // and may sit a little in front of it, which keeps a mirror's frame and back out of the image.
    struct Reflection {
        std::uint32_t glass = 0;
        std::array<float, 4> plane{};
    };
    std::optional<Reflection> reflection;
};
struct ResourceNode {
    Container container;
    std::vector<SceneNode> nodes;
};
ResourceNode parseResourceNode(std::span<const std::uint8_t> data);

// A value of a data list (cDataListExtension): a named flag, number, vector, string, byte blob or list
// of more values. Resource nodes carry such lists, e.g. "footprint" (where Sims can't walk).
struct DataValue {
    enum class Type : std::uint8_t {
        Bool = 1, Int = 2, Float = 3, Vector2 = 4, Vector = 5, String = 6, List = 7, Rotation = 8, Bytes = 9
    };
    Type type = Type::Int;
    std::string name;
    std::int32_t integer = 0;  // Bool: 0 or 1
    std::vector<float> floats;  // Float: one, Vector2: two, Vector: three, Rotation: four
    std::string text;
    std::vector<std::uint8_t> bytes;
    std::vector<DataValue> items;  // a list's values
    const DataValue* find(std::string_view itemName) const;
};
// The data lists of a resource node (CRES), each a List value named after it.
std::vector<DataValue> parseDataLists(std::span<const std::uint8_t> data);

// The mesh groups (lower case) the "tsNoShadow" list keeps out of the shadow picture, such as a lamp's glow.
std::vector<std::string> noShadowGroups(std::span<const std::uint8_t> geometryNode);

// Material definition (TXMT, cMaterialDefinition): a type and name-value properties.
struct Material {
    std::uint32_t version = 0;
    std::string name;
    std::string description;
    std::string type;  // e.g. "StandardMaterial"
    std::map<std::string, std::string> properties;
    std::vector<std::string> textures;
};
Material parseMaterial(std::span<const std::uint8_t> data);
// `enabled` is stdMatBaseTextureEnabled, which the game's older types have fixed.
[[nodiscard]] bool drawsBaseTexture(std::string_view type, std::string_view enabled);

// Texture (TXTR, cImageData): mip levels from the smallest, each either inline or the name of a
// large mip level resource (LIFO).
struct MipLevel {
    std::vector<std::uint8_t> data;
    std::string largeMipName;  // set instead of data
};
struct Image {
    std::uint32_t version = 0;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t format = 0;  // 4 DXT1, 5 DXT3, 8 DXT5, 1 raw 32-bit, 2 raw 24-bit, 3 alpha only
    std::vector<MipLevel> mips;               // the first texture's
    std::vector<std::vector<MipLevel>> faces;  // every texture's: one normally, six for a cube map
    // The first texture's float from version 8: a bump map's height scale when the game makes its
    // normal map (10 in the game's files). Unset before version 8.
    std::optional<float> bumpAmplitude;
    std::uint32_t colour = 0;  // the first texture's, from version 6
};
Image parseImage(std::span<const std::uint8_t> data);

// A large mip level (LIFO, cLevelInfo): its size and data.
struct LevelInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> data;
};
LevelInfo parseLevelInfo(std::span<const std::uint8_t> data);

// A placed object's scene record in its lot (cObject, instance = object id): the model it shows and
// the materials replacing a mesh group's default one (recolors). Records may wrap cObject in a
// cAnimatable block. The model name is empty for objects without one. After the model comes a
// list of entries (in practice none or one), each a name and a number and, from cObject version
// 0x11 on, its material overrides. Older records have no overrides.
struct MaterialOverride {
    std::string material;
    std::string group;
};
struct SceneObject {
    std::string model;
    std::vector<MaterialOverride> overrides;
};
SceneObject parseSceneObject(std::span<const std::uint8_t> data);

// A light resource (LGHT: cPointLight, cSpotLight, cDirectionalLight or cAmbientLight): the values the
// light files can override by the light's name. Directional and ambient lights have only the
// intensity, specular and colour. Other light kinds are not read (parseLight throws).
struct LightResource {
    std::string kind;   // "cPointLight", "cSpotLight", "cDirectionalLight" or "cAmbientLight"
    std::string name;   // the light's own name
    float intensity = 0;
    float specular = 0;  // relSpecIntensity
    std::array<float, 3> color{0, 0, 0};
    float falloffRate = 0;
    float range = 0;
    float coneAngle = 0, conePenumbra = 0;  // spot lights, in radians
};
LightResource parseLight(std::span<const std::uint8_t> data);

// The bytes a texture level of this size and format takes in the file. Throws for an unknown format.
std::size_t textureBytes(std::uint32_t width, std::uint32_t height, std::uint32_t format);

// Decodes a mip level of the given size and format to 8-bit RGBA.
std::vector<std::uint8_t> decodeRgba(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
                                     std::uint32_t format);

} // namespace ts2::scenegraph
