#pragma once

#include "content/build_scripts.hpp"
#include "content/cliff_paint.hpp"
#include "content/paint_brush.hpp"
#include "content/lighting.hpp"
#include "content/lot_pictures.hpp"
#include "content/material_scripts.hpp"
#include "content/seabed_paint.hpp"
#include "content/user_props.hpp"
#include "scene/terrain_water.hpp"
#include "content/resource_index.hpp"
#include "formats/objd.hpp"
#include "formats/scenegraph.hpp"
#include "scene/scene.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <span>
#include <unordered_set>
#include <vector>

namespace ts2::scene {

struct OutfitCatalog;

// One mip level as the file stores it, in the texture's scenegraph format (see texfloat).
struct StoredLevel {
    std::uint32_t width = 0, height = 0;
    std::uint32_t format = 0;
    std::vector<std::uint8_t> bytes;
};

// A composite layer's texture level, as compositeLayerLevel picks it. No bytes when the texture or a
// level for the composite's size is missing.
struct LayerSource {
    std::string name;
    std::uint32_t width = 0, height = 0, format = 0;  // the level's
    std::vector<std::uint8_t> bytes;
};

struct CompositeSources {
    std::uint32_t width = 0, height = 0;  // the composite's, 0 x 0 when no sized layer is found
    std::vector<LayerSource> layers;      // one for each name, in order
};

// A layer at the composite's size, as Assets::texture(name, width, height) makes it and
// Assets::layerAsStored keeps it. These read no files, so any thread can call them. Problems with
// the layer's data go into `warnings`.
[[nodiscard]] std::optional<Image> layerImage(const LayerSource& source, std::uint32_t width, std::uint32_t height,
                                              std::vector<std::string>& warnings);
[[nodiscard]] std::optional<StoredLevel> layerStored(const LayerSource& source, std::uint32_t width, std::uint32_t height);

// The mip level (of `levels`, each one's width and height, 0 the largest) the game takes a composite
// layer of size `wanted` from: the one whose area is nearest, the first of equals. When it isn't
// that size it is shrunk to it, which needs both its sides to reach the wanted ones by halving
// together (rounding up), so only powers of two shrink. Empty when the level can't give that size.
[[nodiscard]] std::optional<std::size_t> compositeLayerLevel(std::span<const std::pair<std::uint32_t, std::uint32_t>> levels,
                                                            std::uint32_t wantedWidth, std::uint32_t wantedHeight);
// One target pixel a source pixel adds to when an image is shrunk, and how much of it.
struct FilterTap {
    std::uint32_t index = 0;
    float share = 0;
};
// The game's triangle filter along one side, shrinking `from` pixels to `to` with the edges
// mirrored: for each source pixel the target pixels it adds to, in order. Halving gives each target
// pixel 1/16, 7/16, 7/16 and 1/16 of four source pixels, and 1/2 of the outer one at an edge.
[[nodiscard]] std::vector<std::vector<FilterTap>> triangleTaps(std::uint32_t from, std::uint32_t to);
// Red, green, blue and alpha floats (0 to 1, rows from the top) shrunk to `width` x `height` with
// those taps on both sides, as the game shrinks a composite layer. Each value is the weighted sum
// kept between 0 and 1. Empty when asked to grow or when the pixels don't fill the image.
[[nodiscard]] std::vector<float> triangleShrink(std::span<const float> rgba, std::uint32_t fromWidth,
                                                std::uint32_t fromHeight, std::uint32_t width, std::uint32_t height);
// The same for an 8-bit image, rounded back to 8 bits, and unchanged when asked to grow. Layers of
// the formats texfloat reads go through texfloat::readImage and texfloat::writeImage instead. How
// the game reads and stores the others (bump heights, 16-bit) is not known yet.
[[nodiscard]] Image triangleShrink(const Image& image, std::uint32_t width, std::uint32_t height);

// Problems met reading the game's files. Any thread may add one, but only single-threaded tools
// should read them back.
class Warnings {
public:
    void push_back(std::string warning) {
        const std::lock_guard lock(mutex_);
        list_.push_back(std::move(warning));
    }
    void clear() {
        const std::lock_guard lock(mutex_);
        list_.clear();
    }
    bool empty() const {
        const std::lock_guard lock(mutex_);
        return list_.empty();
    }
    std::vector<std::string>::const_iterator begin() const { return list_.begin(); }
    std::vector<std::string>::const_iterator end() const { return list_.end(); }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> list_;
};

// The game's 3D and build-catalog assets of an installation, all products loaded in order:
// models, materials and textures (Sims3D), object definitions (for slots), the build catalog
// (floor and wall patterns, fences, roof patterns) and its scripts.
class Assets {
public:
    explicit Assets(const std::filesystem::path& install);
    ~Assets();

    // A scenegraph resource by name (e.g. "fridgeCheap_cres") or by a link from another resource.
    // A name may name its group ("#0x7f93b1db!age3_0_gmdc", or with "##" as custom content writes it).
    // While a character file is in use, its own resources are found too: by name, and by links into
    // the file (group 0xFFFFFFFF).
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> byName(std::uint32_t type, const std::string& name);
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> byKey(const scenegraph::Link& link);
    // A link into the character file in use (group 0xFFFFFFFF) with that file's own group, as two
    // files may hold resources of the same names. Other links are returned as given.
    [[nodiscard]] scenegraph::Link ownLink(const scenegraph::Link& link) const;
    [[nodiscard]] std::uint32_t packageGroup(const scenegraph::Link& set);
    // A texture (TXTR) by name, without its "_txtr". As the game does, one its own group lacks is
    // looked up again in the game's group 0x1C0532FA, so custom content may name a texture a
    // replacement holds there under its own group.
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> textureByName(const std::string& name);

    [[nodiscard]] const content::ScriptMaterial* scriptMaterial(const std::string& name) const;

    // Keeps a picture made on a lot, whose material and texture byName then finds. Past a limit the
    // oldest go, as what shows them has its own copy by then.
    void addLotPicture(const content::LotPicture& picture);
    [[nodiscard]] bool hasLotPicture(const std::string& name) const;

    // Makes a Sim's character file (Neighborhoods/<hood>/Characters/*.package) the one in use. Its
    // resources are indexed under the file's own group on first use. An empty path stops using one.
    void useCharacterFile(const std::filesystem::path& file);
    // Holds the character package `bytes` in memory, so that useCharacterFile finds it by `name`,
    // which need not be a file. The first one kept under a name stays.
    void addCharacterPackage(const std::filesystem::path& name, std::span<const std::uint8_t> bytes);
    // Takes in a package of outfits written to Downloads during play, over what it held before.
    void takeSewnPackage(const std::filesystem::path& file);
    void takeRecolourPackage(const std::filesystem::path& file);
    // Reads again a character file a save has replaced, if it was in use before.
    void refreshCharacterFile(const std::filesystem::path& file);
    // Makes a group of the object packages the character in use, as a Sim without a character file
    // (an NPC made from its object) keeps its looks there. Links into group 0xFFFFFFFF go to it.
    void useCharacterGroup(std::uint32_t group);

    struct Character {
        std::optional<std::uint32_t> localGroup, characterGroup;
    };
    Character characterNow() const { return character(); }

    // A character file or group in use until it goes out of scope, even when what uses it throws.
    // The one in use before comes back then, so holders can nest.
    class CharacterInUse {
    public:
        CharacterInUse(Assets& assets, const std::filesystem::path& file) : CharacterInUse(assets) { assets.useCharacterFile(file); }
        CharacterInUse(Assets& assets, std::uint32_t group) : CharacterInUse(assets) { assets.useCharacterGroup(group); }
        CharacterInUse(Assets& assets, const Character& character) : CharacterInUse(assets) { assets.character() = character; }
        CharacterInUse(const CharacterInUse&) = delete;
        CharacterInUse& operator=(const CharacterInUse&) = delete;
        ~CharacterInUse() {
            auto& in = assets_.character();
            in.localGroup = localGroup_;
            in.characterGroup = characterGroup_;
        }

    private:
        explicit CharacterInUse(Assets& assets)
            : assets_(assets), localGroup_(assets.character().localGroup), characterGroup_(assets.character().characterGroup) {}

        Assets& assets_;
        std::optional<std::uint32_t> localGroup_, characterGroup_;
    };

    // A resource of the Sims' outfit catalog (Catalog/Skins: property sets and their reference
    // lists), or of the character file in use.
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> skinResource(const scenegraph::Link& link);
    // Every resource of `type` in the outfit catalog, in load order (unreadable ones are skipped).
    void forEachSkinResource(std::uint32_t type, const std::function<void(const std::vector<std::uint8_t>&)>& visit);
    // The same with each resource's key.
    void forEachSkinResource(std::uint32_t type, const std::function<void(const scenegraph::Link&, const std::vector<std::uint8_t>&)>& visit);
    // The outfit catalog's packages, in the order the catalog is read, for a reader of its own on
    // another thread.
    std::vector<std::filesystem::path> skinPackages() const;
    // The packages of the skin catalog, in the order the game reads them (see skinCatalogPackages).
    const std::vector<std::filesystem::path>& skinCatalog() const { return skinCatalog_; }
    // Each of those packages' product number (see skinCatalogProducts).
    const std::vector<std::uint32_t>& skinCatalogProducts() const { return skinCatalogProducts_; }
    // The skin catalog read from those packages (see readOutfitCatalog) on first use, which takes a
    // while. Safe to call from any thread.
    const OutfitCatalog& outfitCatalog();
    // Data worked out from the game's files and kept under `name` for as long as this Assets lives,
    // so the work is done once. Null when nothing is kept under the name. Safe from any thread.
    std::shared_ptr<const void> derived(const std::string& name) const;
    // Keeps `value` under `name` unless something is kept there already, and gives the kept one.
    // Past kMaxDerived names nothing more is kept, so a long session can't fill memory with them.
    std::shared_ptr<const void> keepDerived(const std::string& name, std::shared_ptr<const void> value);
    static constexpr std::size_t kMaxDerived = 1024;
    // The packages of the catalog bins (see catalogBinPackages).
    const std::vector<std::filesystem::path>& catalogBins() const { return catalogBins_; }

    // The largest mip level of a texture, decoded. Empty when it is missing or unreadable.
    [[nodiscard]] std::optional<Image> texture(const std::string& name);
    // The same, also keeping a DXT texture's levels (Image::blockLevels), for a texture drawn
    // unchanged. When the file's levels stop early it keeps only the largest, for makeBlockLevels.
    // Without `pixels`, an image that can be drawn from its DXT levels comes with those alone.
    [[nodiscard]] std::optional<Image> textureAsStored(const std::string& name, bool pixels = true);
    // The size of a texture's largest mip level that is there. Empty when it is missing or unreadable.
    [[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>> textureSize(const std::string& name);
    // A texture at exactly this size for a composite, as the game takes a layer: the level
    // compositeLayerLevel picks, decoded and shrunk to the size when it is larger. Empty when no
    // level can give that size.
    [[nodiscard]] std::optional<Image> texture(const std::string& name, std::uint32_t width, std::uint32_t height);
    // The same layer kept in the texture's own format (a shrunk one stored again in it, as the game
    // does). Empty also for a larger level of a format texfloat doesn't read.
    [[nodiscard]] std::optional<StoredLevel> layerAsStored(const std::string& name, std::uint32_t width, std::uint32_t height);
    // A composite's layers, each texture read once. As in the game, its size is the smallest of the
    // first `sized` names' largest levels, and every layer is read for that size.
    [[nodiscard]] CompositeSources compositeSources(const std::vector<std::string>& names, std::size_t sized);
    // The normal map the game makes of a bump map (see bumpNormals), with each mip level made from
    // the file's level of that size. A texture of another format is decoded as it is. Empty when it
    // is missing or unreadable.
    [[nodiscard]] std::optional<Image> normalMap(const std::string& name);
    // Every face of a texture (six for a cube map, in the file's order), the largest mip level each.
    // The game's skies come recoloured while the Realistic sky is chosen (see recolourRealisticSky).
    std::vector<Image> textureFaces(const std::string& name);
    // Whether the skies read from now on are the Realistic ones, not in the original game.
    void setRealisticSky(bool on) { realisticSky_ = on; }
    bool realisticSky() const { return realisticSky_; }

    // The game's lighting settings (Lights/Lighting.txt of every product).
    const content::Lighting& lighting() const { return lighting_; }
    // The same with a lot's own lighting file read over it (see content::Lot::lightingFile). Without one, or when
    // no product has the file, lighting() itself. Safe from any thread.
    std::shared_ptr<const content::Lighting> lightingFor(const std::optional<std::string>& file);
    // The install's pagoda roof settings (globalProps.xml).
    const content::PagodaTuning& pagodaTuning() const { return pagodaTuning_; }
    // How see-through the water in a lot's ponds is by its depth (the newest product's
    // Sys/Terrain.ini). Empty when no product has a readable one.
    const terrainwater::AlphaCurve& waterAlphaCurve() const { return waterAlphaCurve_; }
    // How the ground of ponds is painted, from the same file.
    const content::SeabedRules& seabedRules() const { return seabedRules_; }
    // How steep ground is painted, from the same file.
    const content::CliffRules& cliffRules() const { return cliffRules_; }
    const content::PaintBrushRules& paintBrushRules() const { return paintBrushRules_; }

    // Names of every material in the Sims3D packages (for finding doors' and windows' wall masks).
    const std::vector<std::string>& materialNames() const { return materialNames_; }
    // Whether naked Sims are covered with coarse blocks, which a mod's material script can take away.
    bool censorBlocks() const { return censorBlocks_; }

    // The object definition (OBJD) of the object type `guid`. Null when no objects package has it.
    const objd::ObjectDefinition* objectDefinition(std::uint32_t guid);

    // The model bone container slot `slot` of the object type `guid` sits at. Empty for none.
    std::string slotBone(std::uint32_t guid, std::size_t slot);
    // How many container slots the object type `guid` has (a chess board has one per square).
    std::size_t containerSlotCount(std::uint32_t guid) { return slotBones(guid).size(); }

    // Entry `entry` (US English) of string table `table` in the objects' code group `group`. Nullopt
    // when there is none.
    [[nodiscard]] std::optional<std::string> objectString(std::uint32_t group, std::uint32_t table, std::size_t entry);
    // All of that table's entries (US English), none when there is no such table.
    [[nodiscard]] std::vector<std::string> objectStrings(std::uint32_t group, std::uint32_t table);
    // The code group the object type `guid` is defined in. Nullopt when no objects package has it.
    [[nodiscard]] std::optional<std::uint32_t> objectGroup(std::uint32_t guid);
    // Sets a field of the definition of type `guid` as a script does (SetObjectDefinitionField).
    // Nothing happens when no objects package has the type.
    void setDefinitionField(std::uint32_t guid, std::size_t field, std::uint32_t value);

    // The material a lot's floor or wall pattern name shows: a built-in pattern from the catalog
    // scripts, or a catalog pattern by its GUID in hex.
    std::string patternMaterial(const std::string& name, bool wall) const;
    // True when the catalog scripts or a catalog entry have pattern `name`.
    bool knowsPattern(const std::string& name, bool wall) const;
    // That material's base texture (stdMatBaseTextureName), largest level. Empty when it is missing.
    [[nodiscard]] std::optional<Image> patternTexture(const std::string& name, bool wall);
    // Whether a covering has a floor or wallpaper material, which only a light map lights. A deck's
    // lattice has a standard one.
    [[nodiscard]] bool litByLightMap(const std::string& name, bool wall);

    // The subsets of model `model` (without "_cres") the Design tool recolours, at most two: in the
    // order its shapes' geometry nodes list them in their "tsDesignModeEnabled" lists, each once, none
    // with "shadow" in its name. Each comes with the model its recolours are filed under, the node's
    // "tsMaterialsMeshName" for that subset with "_cres", empty when the node names none, and with the
    // material the shape draws on the subset (empty when it draws none).
    struct DesignSubset {
        std::string subset, mesh, material;
    };
    [[nodiscard]] std::vector<DesignSubset> designSubsets(const std::string& model);
    // Not in the original game: the other subsets that recolours may make recolourable. None for a mod's
    // model, whose creator chose its subsets.
    struct PlainSubset {
        std::string subset, material;
        bool changes = false;
    };
    [[nodiscard]] std::vector<PlainSubset> plainSubsets(const std::string& model);
    // The subsets of `model` whose material follows another's ("tsDesignModeSlaveSubsets"), by the
    // lowercase subset they follow. Each is lowercase, with the material the model draws on it.
    // Subsets the model doesn't draw are left out.
    struct LinkedSubset {
        std::string subset, material;
    };
    [[nodiscard]] std::map<std::string, std::vector<LinkedSubset>> linkedSubsets(const std::string& model);

    // A fence's models: one tile of rail along +x, the same diagonally (1.41 long), and a post, and
    // whether Sims may walk over it (flowerbed edging). A half wall (XFNC ishalfwall) also has a
    // painted wall under its rail, and its models sit on top of that wall.
    struct Fence {
        std::string rail, diagonalRail, post;
        bool mayWalkOver = false;
        bool halfWall = false;
        bool bearsLoad = false;  // XFNC bearsload: its posts hold up a floor on the storey above
        bool greenhouse = false;  // XFNC isgreenhouse: never built diagonally
        // XFNC posttilespacing: a post at every so many corners along a run, 0 for none between its
        // ends or with no post model. 1 when the fence lacks the setting.
        int postSpacing = 0;
        bool noShadow = false;  // XFNC noshadow: casts no sun shadow on the lot, unless it is a half wall
    };
    const Fence* fence(std::uint32_t guid) const;

    // A roof pattern's textures.
    struct RoofPattern {
        std::string top, under, edges, trim;
    };
    const RoofPattern* roofPattern(std::uint32_t guid) const;

    const content::BuildScripts& buildScripts() const { return scripts_; }

    // Problems met while loading (missing textures, unreadable files), for tools to report.
    Warnings warnings;

private:
    std::atomic<bool> realisticSky_ = false;
    // Each geometry node of a model's shapes, from the root down. The caller holds the lock.
    struct ShapeLists {
        std::shared_ptr<const scenegraph::Shape> shape;
        std::vector<scenegraph::DataValue> lists;
    };
    std::vector<ShapeLists> shapeLists(const std::string& model);
    void readMaterialNames(const std::filesystem::path& path);
    // The material names of a catalog bundle, which has no name map: each material's own name.
    void readBundleMaterialNames(const std::filesystem::path& path);
    void readCatalog();

    std::vector<content::LotPicture> lotPictures_;
    content::ResourceIndex models_;    // Res/Sims3D and Res/3D packages, then the language's own
    content::ResourceIndex objects_;   // objects packages
    content::ResourceIndex catalog_;   // Catalog/Patterns packages
    content::ResourceIndex skins_;     // Catalog/Skins packages, read on first use
    std::vector<std::filesystem::path> skinPackages_;
    std::vector<std::filesystem::path> skinCatalog_;
    std::vector<std::uint32_t> skinCatalogProducts_;
    std::once_flag outfitCatalogOnce_;
    std::shared_ptr<const OutfitCatalog> outfitCatalog_;
    std::vector<std::filesystem::path> catalogBins_;
    bool skinsRead_ = false;
    void readSkins();
    // The character file and the object group in use as a character. Each thread has its own, so a
    // Sim can be dressed beside the game's thread.
    Character& character() const;
    // Each thread's characters by the Assets' id, since a later Assets can have a removed one's address.
    static std::map<std::uint64_t, Character>& threadCharacters();
    const std::uint64_t id_;
    // Taken by every call that reads the game's files or their caches, so threads may share one
    // Assets. Recursive, as calls take it again inside each other.
    mutable std::recursive_mutex mutex_;
    std::map<std::string, std::shared_ptr<const void>> derived_;
    std::set<std::filesystem::path> added_;
    std::vector<std::string> materialNames_;
    bool censorBlocks_ = true;
    // Adds the save folder's Downloads over the install's objects, models and catalog.
    void addDownloads();
    content::BuildScripts scripts_;
    content::Lighting lighting_;
    std::vector<content::Product> products_;  // for a lot's own lighting file
    content::ScriptMaterials scriptMaterials_;
    content::PagodaTuning pagodaTuning_;
    terrainwater::AlphaCurve waterAlphaCurve_;
    content::SeabedRules seabedRules_;
    content::CliffRules cliffRules_;
    content::PaintBrushRules paintBrushRules_;
    std::map<std::uint32_t, std::string> patternsByGuid_;
    std::map<std::uint32_t, Fence> fences_;
    std::map<std::uint32_t, RoofPattern> roofPatterns_;
    // Object types by GUID: their group and SLOT instance, read on first use.
    struct ObjectType {
        std::uint32_t group = 0;  // the objects package group it was found in
        objd::ObjectDefinition definition;
    };
    std::map<std::uint32_t, ObjectType> objectTypes_;  // by GUID
    // Each object type's container slot bones in slot order (empty names for none), read once.
    std::map<std::uint32_t, std::vector<std::string>> slotBones_;
    const std::vector<std::string>& slotBones(std::uint32_t guid);
    void readObjectTypes();
    bool objectTypesRead_ = false;
    std::unordered_set<std::size_t> overridePackages_;  // of objects_, from Res/Overrides
};

std::string lower(std::string s);

} // namespace ts2::scene
