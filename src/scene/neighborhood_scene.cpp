#include "scene/neighborhood_scene.hpp"

#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/lot_description.hpp"
#include "formats/nhood_objects.hpp"
#include "formats/nhood_terrain.hpp"
#include "scene/beach_sea_bed.hpp"
#include "scene/imposter_cache.hpp"
#include "scene/imposters.hpp"
#include "scene/lot_snow.hpp"
#include "scene/neighborhood_paint.hpp"
#include "scene/tree_detail.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>

namespace ts2::scene {

namespace {

// A tile is 10 world units (the game's terrain keeps it at 10).
constexpr float kTile = 10.0f;

// The smallest power of two above n, as the game sizes its alpha maps (256 for 128 tiles).
std::uint32_t powerAbove(std::uint32_t n) {
    std::uint32_t v = n;
    v |= v >> 16;
    v |= v >> 8;
    v |= v >> 4;
    v |= v >> 2;
    return (v >> 1 | v) + 1;
}

// The game's random numbers: state * 0x41C64E6D + 12345, each draw bits 16 to 47 of that sum.
struct GameRandom {
    std::uint32_t state;
    std::uint32_t next() {
        const std::uint64_t sum = static_cast<std::uint64_t>(state) * 0x41C64E6Du + 12345u;
        state = static_cast<std::uint32_t>(sum);
        return static_cast<std::uint32_t>(sum >> 16);
    }
    std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>((static_cast<std::uint64_t>(next()) * n) >> 32); }
};

// A copy of an image at another size, nearest texel.
Image resized(const Image& image, std::uint32_t width, std::uint32_t height) {
    Image out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t from = (static_cast<std::size_t>(y * image.height / height) * image.width + x * image.width / width) * 4;
            std::copy_n(&image.rgba[from], 4, &out.rgba[(static_cast<std::size_t>(y) * width + x) * 4]);
        }
    }
    return out;
}

// The highlights' materials (Materials.package NHoodTerrainHighlightMaterial): their texture, drawn at
// 0.4 of its alpha, lit as the ground is.
constexpr float kHighlightAlpha = 0.40f;
// A lot with an imposter is highlighted by a copy of its imposter's ground, this far over it. A lot
// without one is highlighted by a copy of the neighborhood's ground over its tiles, kGroundHighlightLift
// over it.
constexpr float kImposterHighlightLift = 1.5f;
constexpr float kGroundHighlightLift = 0.8f;
// A lot without an imposter yet (an empty lot never entered) shows its tiles highlighted in its place
// (DefaultResidentialLotImposterMaterial or DefaultCommunityLotImposterMaterial), at 0.5 of the
// texture's alpha and lying on the ground.
constexpr float kPlaceholderAlpha = 0.5f;

// The highlight material for a lot type, by lot info type: 1 community, 2 dorm, any other residential.
int highlightMaterial(SceneBuilder& builder, std::map<std::uint8_t, int>& made, std::uint8_t type) {
    const std::uint8_t kind = type == 1 || type == 2 ? type : 0;
    if (const auto known = made.find(kind); known != made.end()) {
        return known->second;
    }
    const char* texture = kind == 1 ? "lothighlight-community" : kind == 2 ? "lothighlight-dorm" : "lothighlight-residential";
    int index = -1;
    if (auto image = builder.assets().texture(texture)) {
        auto& scene = builder.scene();
        Material m;
        m.name = texture;
        m.color = {1, 1, 1, kHighlightAlpha};
        m.unlit = true;
        m.image = static_cast<int>(scene.images.size());
        m.alpha = AlphaMode::Blend;
        scene.images.push_back(std::move(*image));
        index = static_cast<int>(scene.materials.size());
        scene.materials.push_back(std::move(m));
    } else {
        builder.assets().warnings.push_back(std::string("lot highlight texture missing: ") + texture);
    }
    made[kind] = index;
    return index;
}

// What snow changes of the neighborhood: the light over its ground and the thin layer on its lots.
void layOutSnow(SceneBuilder& builder, PaintedTerrain& out, const SeasonLook& look) {
    if (!look.snow || look.accumulation < 1) {
        return;
    }
    out.snow = look.accumulation;
    out.snowLight = {0.3f, 0.3f, 0.35f};
    for (const char* name : {"snow-light-pass1", "snow-light-pass2", "snow-light-roof-pass1"}) {
        auto image = builder.assets().texture(name);
        if (!image) {
            builder.assets().warnings.push_back(std::string("snow texture missing: ") + name);
            out.snowLayers = {};
            return;
        }
        out.snowLayers.push_back(std::move(*image));
    }
}

// The material of the highlight a lot without an imposter shows: community for lot info type 1,
// residential for any other.
int placeholderMaterial(SceneBuilder& builder, std::map<std::uint8_t, int>& made, std::uint8_t type) {
    const std::uint8_t kind = type == 1 ? 1 : 0;
    if (const auto known = made.find(kind); known != made.end()) {
        return known->second;
    }
    const char* texture = kind == 1 ? "lothighlight-community" : "lothighlight-residential";
    int index = -1;
    if (auto image = builder.assets().texture(texture)) {
        auto& scene = builder.scene();
        Material m;
        m.name = texture;
        m.color = {1, 1, 1, kPlaceholderAlpha};
        m.unlit = true;
        m.image = static_cast<int>(scene.images.size());
        m.alpha = AlphaMode::Blend;
        // It lies on the ground it copies, so it is nudged over it.
        m.overSurface = true;
        scene.images.push_back(std::move(*image));
        index = static_cast<int>(scene.materials.size());
        scene.materials.push_back(std::move(m));
    } else {
        builder.assets().warnings.push_back(std::string("lot highlight texture missing: ") + texture);
    }
    made[kind] = index;
    return index;
}

// A lot's highlight over ground of `columns` by `rows` corners (see lotHighlightMesh). None when the
// lot lies off it.
std::optional<Primitive> lotHighlight(std::uint32_t columns, std::uint32_t rows, const std::vector<float>& heights, const std::vector<float>& normals,
                                      const LotFootprint& lot, int material, float lift) {
    const auto [x0, y0, x1, y1] = lot.highlightTiles;
    if (x0 < 0 || y0 < 0 || x1 <= x0 || y1 <= y0 || x1 >= columns || y1 >= rows ||
        heights.size() < static_cast<std::size_t>(columns) * rows || normals.size() < heights.size() * 3) {
        return std::nullopt;
    }
    Primitive p;
    p.material = material;
    const auto across = static_cast<std::uint32_t>(x1 - x0 + 1);
    for (std::int64_t y = y0; y <= y1; ++y) {
        for (std::int64_t x = x0; x <= x1; ++x) {
            const std::size_t corner = static_cast<std::size_t>(y) * columns + static_cast<std::size_t>(x);
            p.positions.insert(p.positions.end(), {static_cast<float>(x) * kTile, static_cast<float>(y) * kTile, heights[corner] + lift});
            p.normals.insert(p.normals.end(), {normals[corner * 3], normals[corner * 3 + 1], normals[corner * 3 + 2]});
            p.uvs.insert(p.uvs.end(), {static_cast<float>(x - x0) / static_cast<float>(x1 - x0), static_cast<float>(y - y0) / static_cast<float>(y1 - y0)});
        }
    }
    // Split as the ground is, from each tile's (x, y) corner to its (x + 1, y + 1) corner.
    for (std::uint32_t y = 0; y + y0 < y1; ++y) {
        for (std::uint32_t x = 0; x + x0 < x1; ++x) {
            const std::uint32_t a = y * across + x, b = a + 1, d = a + across, e = d + 1;
            p.indices.insert(p.indices.end(), {a, b, e, a, e, d});
        }
    }
    return p;
}

// A copy of the ground of lot `lot`'s imposter, kImposterHighlightLift over it, its texture laid as the
// imposter's ground texture is. None when the imposter has no ground.
std::optional<Primitive> imposterHighlight(const PaintedTerrain& terrain, std::uint32_t lot, int material) {
    Primitive p;
    p.material = material;
    for (const auto& part : terrain.imposters) {
        if (part.lot != lot || part.kind != PaintedTerrain::ImposterPart::Kind::Terrain) {
            continue;
        }
        const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
        const std::size_t count = part.vertices.size() / 7;
        for (std::size_t v = 0; v < count; ++v) {
            const float* at = &part.vertices[v * 7];
            p.positions.insert(p.positions.end(), {at[0], at[1], at[2] + kImposterHighlightLift});
            p.normals.insert(p.normals.end(), {0, 0, 1});
            p.uvs.insert(p.uvs.end(), {at[3], at[4]});
        }
        for (const std::uint32_t i : part.indices) {
            if (i >= count) {
                return std::nullopt;
            }
            p.indices.push_back(first + i);
        }
    }
    if (p.indices.empty()) {
        return std::nullopt;
    }
    return p;
}

// A lot's highlight: over its imposter's ground when it has one, else over the neighborhood's ground
// at `groundLift`.
std::optional<Primitive> lotHighlight(const PaintedTerrain& ground, const LotFootprint& lot, int material, float groundLift) {
    if (lot.hasImposter) {
        if (auto p = imposterHighlight(ground, lot.id, material)) {
            return p;
        }
    }
    return lotHighlight(ground.columns, ground.rows, ground.heights, ground.normals, lot, material, groundLift);
}

// Adds a lot's highlight (see lotHighlightMesh) and returns its instance, -1 when there is none.
int addLotHighlight(SceneBuilder& builder, const PaintedTerrain& ground, const LotFootprint& lot, int material, float groundLift) {
    if (material < 0) {
        return -1;
    }
    auto p = lotHighlight(ground, lot, material, groundLift);
    if (!p) {
        return -1;
    }
    Surfaces surfaces;
    surfaces.emplace(material, std::move(*p));
    const int mesh = builder.addMesh("lot highlight", std::move(surfaces));
    Instance* placed = builder.place(mesh, "lot highlight", Transform{});
    if (placed == nullptr) {
        return -1;
    }
    placed->litOutdoors = true;
    placed->neighborhoodOnly = true;
    return static_cast<int>(builder.scene().instances.size() - 1);
}

void addWaterSides(SceneBuilder& builder, const PaintedTerrain& ground) {
    constexpr float kRepeat = 250.0f;
    if (ground.waterLevel <= 0 || std::ranges::find(ground.waterTiles, std::uint8_t{1}) == ground.waterTiles.end()) {
        return;
    }
    const int material = builder.textureMaterial("neighborhood-sides-water");
    Material& look = builder.scene().materials[static_cast<std::size_t>(material)];
    if (look.image < 0) {
        return;
    }
    look.unlit = true;
    const float east = static_cast<float>(ground.columns - 1) * ground.tileSize, north = static_cast<float>(ground.rows - 1) * ground.tileSize;
    const std::array<std::array<float, 2>, 4> corners{{{0, 0}, {0, north}, {east, north}, {east, 0}}};
    Primitive p;
    p.material = material;
    for (std::uint32_t side = 0; side < 4; ++side) {
        const bool alongX = side % 2 == 1;
        const float inward = side < 2 ? 1.0f : -1.0f;
        for (const auto& at : {corners[side], corners[(side + 1) % 4]}) {
            for (const float z : {ground.waterLevel, 0.0f}) {
                p.positions.insert(p.positions.end(), {at[0], at[1], z});
                p.normals.insert(p.normals.end(), {alongX ? 0 : inward, alongX ? -inward : 0, 0});
                p.uvs.insert(p.uvs.end(), {(alongX ? at[0] : at[1]) / kRepeat, z / kRepeat});
            }
        }
        const std::uint32_t a = side * 4;
        p.indices.insert(p.indices.end(), {a, a + 1, a + 3, a, a + 3, a + 2});
    }
    Surfaces surfaces;
    surfaces.emplace(material, std::move(p));
    if (Instance* placed = builder.place(builder.addMesh("water sides", std::move(surfaces)), "water sides", Transform{})) {
        placed->neighborhoodOnly = true;
    }
}

// The tiles under roads, which the paints keep their distance from: 1 under a road, row by row.
std::vector<std::uint8_t> roadTilesOf(const nhood::Terrain& t, const std::vector<nhood::RoadTile>& roads) {
    const std::uint32_t tilesX = t.columns - 1, tilesY = t.rows - 1;
    std::vector<std::uint8_t> tiles(static_cast<std::size_t>(tilesX) * tilesY, 0);
    for (const auto& road : roads) {
        const auto x = static_cast<std::int64_t>(std::lround(road.bounds[0] / kTile));
        const auto y = static_cast<std::int64_t>(std::lround(road.bounds[1] / kTile));
        if (x >= 0 && y >= 0 && x < tilesX && y < tilesY) {
            tiles[static_cast<std::size_t>(y) * tilesX + static_cast<std::size_t>(x)] = 1;
        }
    }
    return tiles;
}

// One alpha map per paint layer, `alphaSize` square, each vertex's weight for its paints.
std::vector<std::uint8_t> alphaMaps(const nhood::Terrain& t, const TerrainPaints& painted, const std::map<std::uint8_t, std::size_t>& layerOf,
                                    std::uint32_t alphaSize) {
    const std::size_t mapBytes = static_cast<std::size_t>(alphaSize) * alphaSize;
    std::vector<std::uint8_t> alphas(layerOf.size() * mapBytes, 0);
    for (std::uint32_t y = 0; y < t.rows; ++y) {
        for (std::uint32_t x = 0; x < t.columns; ++x) {
            const auto& v = painted.vertices[static_cast<std::size_t>(y) * t.columns + x];
            for (int i = 0; i < 3 && v.id[i] != 0; ++i) {
                const auto layer = layerOf.find(v.id[i]);
                if (layer != layerOf.end()) {
                    alphas[layer->second * mapBytes + static_cast<std::size_t>(y) * alphaSize + x] = static_cast<std::uint8_t>(v.weight[i]);
                }
            }
        }
    }
    return alphas;
}

nhood::Terrain drawnTerrain(const nhood::Terrain& t, std::span<const BeachLot> beachLots) {
    nhood::Terrain drawn = t;
    deepenAroundBeachLots(drawn.heights, drawn.columns, drawn.rows, drawn.seaLevel, beachLots);
    return drawn;
}

float heightOfMesh(const Mesh& mesh) {
    constexpr float kUsual = 10;
    float low = std::numeric_limits<float>::infinity(), high = -low;
    for (const auto& part : mesh.primitives) {
        for (std::size_t i = 2; i < part.positions.size(); i += 3) {
            low = std::min(low, part.positions[i]);
            high = std::max(high, part.positions[i]);
        }
    }
    return high >= low ? high - low : kUsual;
}

// The tiles the water sheet covers: those with a corner under the sea level, row by row.
std::vector<std::uint8_t> waterTilesOf(const nhood::Terrain& t) {
    std::vector<std::uint8_t> tiles(static_cast<std::size_t>(t.columns - 1) * (t.rows - 1), 0);
    for (std::uint32_t y = 0; y + 1 < t.rows; ++y) {
        for (std::uint32_t x = 0; x + 1 < t.columns; ++x) {
            bool wet = false;
            for (std::uint32_t dy = 0; dy < 2; ++dy) {
                for (std::uint32_t dx = 0; dx < 2; ++dx) {
                    wet = wet || t.heights[static_cast<std::size_t>(y + dy) * t.columns + x + dx] < t.seaLevel;
                }
            }
            tiles[static_cast<std::size_t>(y) * (t.columns - 1) + x] = wet ? 1 : 0;
        }
    }
    return tiles;
}

} // namespace

std::array<std::int64_t, 4> effectTiles(const nhood::LotDescription& lot) {
    const unsigned k = (static_cast<unsigned>(lot.facing) - lot.ownFacing + 4) & 3;
    const bool turned = (k & 1) != 0;
    const std::int64_t x = lot.x, y = lot.y;
    std::array<std::int64_t, 4> rect{x, y, x + (turned ? lot.depth : lot.width), y + (turned ? lot.width : lot.depth)};
    for (unsigned side = 0; side < 4; ++side) {
        if (lot.roadSides & (1u << side)) {
            switch ((side + k) & 3) {
            case 0: ++rect[0]; break;
            case 1: --rect[3]; break;
            case 2: --rect[2]; break;
            default: ++rect[1]; break;
            }
        }
    }
    return rect;
}

std::array<float, 4> groundBesideRoads(const LotFootprint& lot) {
    const auto at = [&](std::size_t i) { return static_cast<float>(lot.highlightTiles[i]) * kTile; };
    const std::array<float, 4> box{std::max(at(0), lot.x0), std::max(at(1), lot.y0), std::min(at(2), lot.x1), std::min(at(3), lot.y1)};
    return box[0] < box[2] && box[1] < box[3] ? box : std::array<float, 4>{lot.x0, lot.y0, lot.x1, lot.y1};
}

NeighborhoodSceneStats addNeighborhood(SceneBuilder& builder, const std::filesystem::path& hoodPackage,
                                       const nhood::PaintRules& rules, const NeighborhoodLight& light,
                                       const std::map<std::string, std::string>& roadTextures, float imposterZOffset,
                                       const std::map<std::uint32_t, content::NeighborhoodObjectType>& objectTypes,
                                       std::optional<std::uint32_t> variantSeed, const ImposterFolders& kept) {
    dbpf::Package package{hoodPackage};
    const std::filesystem::path neighborhood = hoodPackage.parent_path();
    std::optional<nhood::Terrain> terrain;
    std::optional<nhood::SavedCamera> camera;
    nhood::Objects objects;
    std::vector<nhood::LotDescription> lots;
    NeighborhoodSceneStats stats;
    for (const auto& e : package.entries()) {
        if (e.key.type == nhood::kTerrainType && !terrain) {
            terrain = nhood::parseTerrain(package.read(e));
        } else if (e.key.type == nhood::kSavedCameraType && !camera) {
            camera = nhood::parseSavedCamera(package.read(e));
        } else if (e.key.type == nhood::kObjectsType) {
            objects = nhood::parseObjects(package.read(e));
        } else if (e.key == weather::kNeighborhoodKey) {
            try {
                stats.weather = weather::parse(package.read(e));
                stats.season = seasonLook(stats.weather);
            } catch (const std::exception& ex) {
                builder.assets().warnings.push_back("weather: " + std::string(ex.what()));
            }
        } else if (e.key.type == nhood::kLotDescriptionType) {
            try {
                lots.push_back(nhood::parseLotDescription(package.read(e)));
            } catch (const std::exception& ex) {
                builder.assets().warnings.push_back("lot description: " + std::string(ex.what()));
            }
        }
    }
    if (!terrain || terrain->columns < 2 || terrain->rows < 2) {
        throw std::runtime_error("the neighborhood has no terrain");
    }
    // The game's own neighborhoods are 128 tiles across. Anything over 1024 is a broken file.
    constexpr std::uint32_t kMaxCorners = 1025;
    if (terrain->columns > kMaxCorners || terrain->rows > kMaxCorners) {
        throw std::runtime_error("the neighborhood's terrain is too large");
    }
    const auto& t = *terrain;
    builder.setSeason(stats.season);
    stats.width = t.width;
    stats.height = t.height;
    stats.seaLevel = t.seaLevel;
    if (t.columns == t.width + 1 && t.rows == t.height + 1 && t.heights.size() == std::size_t{t.columns} * t.rows) {
        stats.cornerHeights = t.heights;
    }
    stats.terrainType = t.type;
    stats.camera = camera;

    // The paints, then one alpha map per paint the terrain uses.
    const auto painted = paintTerrain(t, rules, kTile, roadTilesOf(t, objects.roads));
    PaintedTerrain out;
    out.columns = t.columns;
    out.rows = t.rows;
    out.tileSize = kTile;
    if (builder.smoothLotSkirts()) {
        for (const auto& lot : lots) {
            if (const auto beach = beachLot(lotFootprint(lot), kTile)) {
                out.beachLots.push_back(*beach);
            }
        }
    }
    const nhood::Terrain drawn = drawnTerrain(t, out.beachLots);
    out.heights = drawn.heights;
    out.normals = out.beachLots.empty() ? painted.normals : terrainNormals(drawn, kTile);
    // Square maps covering both sides (the game's terrains are square, a broken file needn't be).
    out.alphaSize = powerAbove(std::max(t.columns, t.rows) - 1);
    std::map<std::uint8_t, std::size_t> layerOf;
    for (const auto& v : painted.vertices) {
        for (int i = 0; i < 3 && v.id[i] != 0; ++i) {
            layerOf.emplace(v.id[i], 0);
        }
    }
    std::size_t layer = 0;
    for (auto& [id, index] : layerOf) {
        index = layer++;
        out.paintIds.push_back(id);
    }
    out.alphas = alphaMaps(t, painted, layerOf, out.alphaSize);

    layOutSnow(builder, out, stats.season);

    // The paint textures: a paint with two or more variants names them "<texture>-NN".
    std::vector<std::vector<std::uint8_t>> variantTextures(layerOf.size());
    for (const auto& [id, index] : layerOf) {
        const auto info = rules.paints.find(id);
        if (info == rules.paints.end()) {
            continue;
        }
        const int variants = std::max(1, info->second.variants);
        for (int v = 0; v < variants; ++v) {
            std::string name = info->second.texture;
            if (variants >= 2) {
                char suffix[8];
                std::snprintf(suffix, sizeof suffix, "-%02d", v);
                name += suffix;
            }
            std::optional<Image> snowy;
            name = seasonPaintName(name, stats.season, [&](const std::string& n) { return (snowy = builder.assets().texture(n)).has_value(); });
            // Layers are picked by a byte, so there are at most 256.
            if (out.textures.size() > UINT8_MAX) {
                builder.assets().warnings.push_back("too many neighborhood paint textures, skipped: " + name);
                break;
            }
            auto image = snowy ? std::move(snowy) : builder.assets().texture(name);
            if (!image) {
                builder.assets().warnings.push_back("neighborhood paint texture missing: " + name);
                continue;
            }
            if (!out.textures.empty() && (image->width != out.textures[0].width || image->height != out.textures[0].height)) {
                *image = resized(*image, out.textures[0].width, out.textures[0].height);
            }
            variantTextures[index].push_back(static_cast<std::uint8_t>(out.textures.size()));
            out.textures.push_back(std::move(*image));
        }
    }

    // The variant grid: a random byte per cell, new on every load as in the game. Each paint shows
    // the variant that byte picks.
    out.cellTiles = static_cast<std::uint32_t>(std::max(1, rules.textureVariantGridSize));
    out.cellsX = (t.columns - 1 + out.cellTiles - 1) / out.cellTiles;
    out.cellsY = (t.rows - 1 + out.cellTiles - 1) / out.cellTiles;
    GameRandom random{variantSeed ? *variantSeed : std::random_device{}()};
    std::vector<std::uint8_t> cellBytes(static_cast<std::size_t>(out.cellsX) * out.cellsY);
    for (auto& b : cellBytes) {
        b = static_cast<std::uint8_t>(random.below(256));
    }
    out.cellTextures.assign(layerOf.size() * cellBytes.size(), 0);
    for (std::size_t l = 0; l < layerOf.size(); ++l) {
        const auto& choices = variantTextures[l];
        for (std::size_t c = 0; c < cellBytes.size(); ++c) {
            out.cellTextures[l * cellBytes.size() + c] = choices.empty() ? 0 : choices[cellBytes[c] % choices.size()];
        }
    }
    // The water: a tile gets the water sheet when a corner of it is under the water level.
    out.waterLevel = t.seaLevel;
    out.waterTiles = waterTilesOf(drawn);
    auto& assets = builder.assets();
    if (auto ripples = assets.texture("neighborhood-water-1")) {
        out.ripples = std::move(*ripples);
    }
    if (auto gradient = assets.texture("neighborhood-underwater-gradient")) {
        out.underwaterGradient = std::move(*gradient);
    }
    out.sky = assets.textureFaces("neighborhood-sky2-envcube");

    // The roads, each piece showing the texture its material names.
    std::map<std::uint32_t, std::uint32_t> textureOf;  // by piece
    for (const auto& road : objects.roads) {
        const float x = road.center[0] / kTile, y = road.center[1] / kTile;
        if (x >= 0 && y >= 0 && x < static_cast<float>(t.width) && y < static_cast<float>(t.height)) {
            stats.roads.push_back({static_cast<int>(x), static_cast<int>(y), road.sides});
        }
        auto known = textureOf.find(road.piece);
        if (known == textureOf.end()) {
            char name[96];
            std::snprintf(name, sizeof name, "neighborhood-roads-%s-%08x", t.type.c_str(), road.piece);
            const auto texture = roadTextures.find(name);
            auto image = texture == roadTextures.end() ? std::nullopt : assets.texture(texture->second);
            if (!image) {
                assets.warnings.push_back(std::string("neighborhood road texture missing for ") + name);
                textureOf[road.piece] = UINT32_MAX;
                continue;
            }
            if (!out.roadTextures.empty() && (image->width != out.roadTextures[0].width || image->height != out.roadTextures[0].height)) {
                *image = resized(*image, out.roadTextures[0].width, out.roadTextures[0].height);
            }
            known = textureOf.emplace(road.piece, static_cast<std::uint32_t>(out.roadTextures.size())).first;
            out.roadTextures.push_back(std::move(*image));
        }
        if (known->second != UINT32_MAX) {
            out.roads.push_back({road.corners, known->second, road.piece});
        }
    }

    // The lots, as their imposters.
    out.imposterLift = imposterZOffset;
    stats.imposterZOffset = imposterZOffset;
    const std::string hood = neighborhood.filename().string();
    stats.lots = lots.size();
    std::vector<ImposterObject> imposterObjects;
    std::vector<std::uint32_t> imposterObjectLots;  // each object's lot
    std::map<std::uint8_t, int> highlightMaterials, placeholderMaterials;
    std::vector<std::uint8_t> lotTypes;  // each footprint's lot type
    for (const auto& lot : lots) {
        stats.lotFootprints.push_back(lotFootprint(lot));
        lotTypes.push_back(lot.type);
        const auto file = neighborhood / "Lots" / (hood + "_Lot" + std::to_string(lot.id) + ".package");
        if ((lot.flags & nhood::kApartmentFlag) != 0 || !std::filesystem::is_regular_file(file)) {
            continue;
        }
        try {
            float top = -std::numeric_limits<float>::infinity();
            NeighborhoodSceneStats::ImposterLot shown{lot, file};
            shown.redraw = !kept.redrawn.empty() && imposterOutdated(kept.redrawn, file);
            const auto key = imposterCacheKey(file, stats.season);
            const auto readFrom = [&](const std::filesystem::path& folder) -> std::optional<DrawnImposter> {
                auto read = key && !folder.empty() ? readImposterCache(imposterCacheFile(folder, file), *key) : std::nullopt;
                return read && read->layout.has_value() == shown.redraw ? std::move(read) : std::nullopt;
            };
            auto keptDrawing = readFrom(kept.high);
            shown.high = keptDrawing.has_value();
            if (!keptDrawing && shown.redraw) {
                keptDrawing = readFrom(kept.redrawn);
            }
            shown.drawn = keptDrawing && shown.redraw;
            std::vector<std::string> problems;
            const bool added = addImposter(out, file, lot, imposterZOffset, problems, &top, keptDrawing ? &*keptDrawing : nullptr, &imposterObjects);
            for (auto& problem : problems) {
                assets.warnings.push_back(std::move(problem));
            }
            if (added) {
                ++stats.imposters;
                stats.lotFootprints.back().hasImposter = true;
                imposterObjectLots.resize(imposterObjects.size(), lot.id);
                // An imposter with no usable vertex keeps the lot's own height.
                if (std::isfinite(top)) {
                    stats.lotFootprints.back().top = top;
                    stats.lotFootprints.back().effectAnchor[2] = top + kEffectAboveLot;
                }
            } else {
                stats.lotFootprints.back().placeholder =
                    addLotHighlight(builder, out, stats.lotFootprints.back(), placeholderMaterial(builder, placeholderMaterials, lot.type), 0);
                shown.empty = true;
            }
            stats.imposterLots.push_back(std::move(shown));
        } catch (const std::exception& ex) {
            assets.warnings.push_back(file.filename().string() + ": " + ex.what());
        }
    }
    dropSunkenGround(out);
    addWaterSides(builder, out);
    // Each lot's highlight, hidden until the mouse is over it. It follows the lot's imposter, so it is
    // made once every imposter is in.
    for (std::size_t i = 0; i < stats.lotFootprints.size() && i < lotTypes.size(); ++i) {
        auto& footprint = stats.lotFootprints[i];
        footprint.highlight = addLotHighlight(builder, out, footprint, highlightMaterial(builder, highlightMaterials, lotTypes[i]), kGroundHighlightLift);
    }
    builder.scene().terrain = std::move(out);

    // The objects the lots' imposters carry as models (trees, stairs, chimneys...), with their colours.
    std::map<int, int> detailedTrees;  // each tree's mesh and its detailed one
    std::map<std::uint32_t, float> objectTops;
    for (std::size_t k = 0; k < imposterObjects.size() && k < imposterObjectLots.size(); ++k) {
        ImposterObject object = imposterObjects[k];
        object.model = builder.seasonModel(object.model);
        object.overrides = builder.seasonMaterials(std::move(object.overrides));
        const int mesh = builder.model(object.model, object.overrides);
        if (Instance* placed = builder.place(mesh, object.model, object.place)) {
            placed->litOutdoors = true;
            placed->imposterLot = imposterObjectLots[k];
            if (const auto top = topOfInstance(builder.scene(), *placed)) {
                auto& highest = objectTops.try_emplace(imposterObjectLots[k], *top).first->second;
                highest = std::max(highest, *top);
            }
            const auto [known, added] = detailedTrees.try_emplace(mesh, -1);
            if (added) {
                known->second = detailedLotTree(builder, object.model, mesh, object.overrides);
            }
            placed->detailMesh = known->second;
            builder.markSeasonal(*placed, object.overrides);
            ++stats.imposterObjectsShown;
        }
    }
    stats.imposterObjects = imposterObjects.size();
    for (auto& footprint : stats.lotFootprints) {
        if (const auto top = objectTops.find(footprint.id); top != objectTops.end()) {
            footprint.effectAnchor[2] = std::max(footprint.effectAnchor[2], top->second + kEffectAboveLot);
        }
    }

    // The plants and decorations: their catalog entry's model, standing at their position, turned by
    // their angle. Entries of the "effects" section (surf, birds, wild flowers...) are also kept for
    // their effects, which play at their model's slots.
    builder.setDrawShadows(true);
    std::map<int, std::vector<int>> looks;  // each plant's mesh and the looks of its kind
    std::map<int, int> softened;
    std::map<int, float> heightOf;
    const auto shade = [&](int mesh, const std::array<float, 4>& covers) {
        const auto [known, added] = heightOf.try_emplace(mesh, 0.0f);
        if (added) {
            known->second = heightOfMesh(builder.scene().meshes[static_cast<std::size_t>(mesh)]);
        }
        if (const auto box = plantShade(covers, known->second)) {
            builder.scene().terrain->plantShades.push_back(*box);
        }
    };
    std::map<std::string, bool> withEffectsList;
    std::vector<std::size_t> cubeAt;
    auto placeAll = [&](const std::vector<nhood::PlacedObject>& list, bool effects) {
        std::size_t shown = 0;
        for (const auto& item : list) {
            const auto type = objectTypes.find(item.type);
            if (type == objectTypes.end() || type->second.model.empty()) {
                continue;
            }
            if (!std::isfinite(item.angle) || !std::all_of(item.position.begin(), item.position.end(), [](float v) { return std::isfinite(v); })) {
                diag::warnOnce("neighborhood: a plant or decoration with a broken place is left out");
                continue;
            }
            const std::string model = builder.seasonModel(type->second.model);
            const int mesh = builder.model(model, {});
            const float angle = item.angle * 3.14159265358979f / 180.0f;
            // Over water the model shows as the small rock the game draws there.
            const bool plays = effects && type->second.sort == "effects";
            if (plays) {
                stats.effectDecorations.push_back({type->second.model, {item.position, angle}, std::nullopt, {}, {}});
            }
            if (Instance* placed = builder.place(mesh, model, Transform::at(item.position[0], item.position[1], item.position[2], angle))) {
                placed->ground = item.bounds;
                if (!effects) {
                    shade(mesh, item.bounds);
                }
                // Lit by the lighting state's lights as outdoor objects on a lot are, and mirrored
                // in the water as the game mirrors them.
                placed->litOutdoors = true;
                placed->seaReflected = true;
                const auto [known, added] = looks.try_emplace(mesh);
                if (added) {
                    known->second = plantLooks(builder, model, mesh, detailedPlant(builder, model, mesh), softened);
                }
                placed->detailMesh = known->second[plantLookAt(item.position, known->second.size())];
                builder.markSeasonal(*placed, {});
                if (plays) {
                    stats.effectDecorations.back().instance = builder.scene().instances.size() - 1;
                }
                const auto [listed, isNew] = withEffectsList.try_emplace(type->second.model, false);
                if (isNew) {
                    listed->second = hasEffectsList(assets, type->second.model);
                }
                if (listed->second) {
                    cubeAt.push_back(builder.scene().instances.size() - 1);
                }
                ++shown;
            }
        }
        return shown;
    };
    stats.plants = objects.flora.size();
    for (const auto& plant : objects.flora) {
        stats.plantPlaces.push_back(plant.position);
    }
    stats.plantsShown = placeAll(objects.flora, false);
    auto& ground = *builder.scene().terrain;
    ground.lightMap = neighborhoodLightMap(ground.columns, ground.rows, ground.heights, ground.normals, ground.tileSize, light, ground.plantShades);
    stats.decorations = objects.decorations.size();
    stats.decorationsShown = placeAll(objects.decorations, true);
    if (stats.season.snow && stats.season.accumulation > 0) {
        SnowImages images;
        images.noise = builder.image("snow-object-noise");
        Scene& scene = builder.scene();
        for (const std::size_t i : snowOnProps(scene, 0, scene.instances.size(), {stats.season.accumulation, false, false}, images)) {
            scene.instances[i].snow.neighborhood = true;
        }
    }
    stats.effectCubes.setMesh(builder.model(EffectCubes::kModel, {}));
    for (const std::size_t i : cubeAt) {
        stats.effectCubes.mark(builder.scene(), i, true);
    }

    // The bridges: each piece's model at its tile's centre, turned by its rotation.
    for (const auto& bridge : objects.bridges) {
        const auto& q = bridge.rotation;
        const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (!std::isfinite(length) || std::abs(length - 1) > 0.01f ||
            !std::all_of(bridge.road.center.begin(), bridge.road.center.end(), [](float v) { return std::isfinite(v); })) {
            diag::warnOnce("neighborhood: a bridge piece with a broken place is left out");
            continue;
        }
        char name[32];
        std::snprintf(name, sizeof name, "%04x-bridge", bridge.road.piece >> 16);
        const int mesh = builder.model(name, {});
        if (mesh < 0) {
            diag::warnOnce(std::string("neighborhood: bridge piece ") + name + " is missing");
            continue;
        }
        if (Instance* placed = builder.place(mesh, name, Transform::of(bridge.road.center, q))) {
            // Lit by the same lights as the trees and decorations, by day and at night.
            placed->litOutdoors = true;
            placed->seaReflected = true;
            ++stats.bridgesShown;
        }
    }

    return stats;
}

TerrainPaints neighborhoodPaints(const nhood::Terrain& terrain, const std::vector<nhood::RoadTile>& roads, const nhood::PaintRules& rules) {
    if (terrain.columns < 2 || terrain.rows < 2 || terrain.heights.size() != static_cast<std::size_t>(terrain.columns) * terrain.rows) {
        return {};
    }
    return paintTerrain(terrain, rules, kTile, roadTilesOf(terrain, roads));
}

std::optional<GroundRepaint> repaintGround(const PaintedTerrain& built, const nhood::Terrain& t, const std::vector<nhood::RoadTile>& roads,
                                           const nhood::PaintRules& rules, const NeighborhoodLight& light) {
    if (t.columns != built.columns || t.rows != built.rows || t.columns < 2 || t.rows < 2 ||
        t.heights.size() != static_cast<std::size_t>(t.columns) * t.rows || built.alphaSize == 0) {
        return std::nullopt;
    }
    const auto painted = paintTerrain(t, rules, kTile, roadTilesOf(t, roads));
    // The layers keep their places, as the paint textures and the variant grid are kept.
    std::map<std::uint8_t, std::size_t> layerOf;
    for (std::size_t i = 0; i < built.paintIds.size(); ++i) {
        layerOf.emplace(built.paintIds[i], i);
    }
    for (const auto& v : painted.vertices) {
        for (int i = 0; i < 3 && v.id[i] != 0; ++i) {
            if (!layerOf.contains(v.id[i])) {
                return std::nullopt;
            }
        }
    }
    std::map<std::uint32_t, std::uint32_t> textureOf;  // by piece
    for (const auto& quad : built.roads) {
        textureOf.emplace(quad.piece, quad.texture);
    }
    GroundRepaint out;
    for (const auto& road : roads) {
        const auto texture = textureOf.find(road.piece);
        if (texture == textureOf.end()) {
            return std::nullopt;
        }
        out.roads.push_back({road.corners, texture->second, road.piece});
    }
    nhood::Terrain drawn = drawnTerrain(t, built.beachLots);
    out.normals = built.beachLots.empty() ? painted.normals : terrainNormals(drawn, kTile);
    out.alphas = alphaMaps(t, painted, layerOf, built.alphaSize);
    out.lightMap = neighborhoodLightMap(t.columns, t.rows, drawn.heights, out.normals, kTile, light, built.plantShades);
    out.waterTiles = waterTilesOf(drawn);
    out.heights = std::move(drawn.heights);
    return out;
}

LotFootprint lotFootprint(const nhood::LotDescription& lot) {
    // The tiles it covers: its width along x unless placed a quarter turn from how it was built.
    const bool turned = ((static_cast<unsigned>(lot.facing) - lot.ownFacing) & 1) != 0;
    const float w = static_cast<float>(turned ? lot.depth : lot.width), d = static_cast<float>(turned ? lot.width : lot.depth);
    // The lot goes where its imposter does (without the imposter's lift): turned by its placed facing
    // less its built facing, then moved onto its tiles.
    const unsigned k = (static_cast<unsigned>(lot.facing) - lot.ownFacing + 4) & 3;
    const float lw = static_cast<float>(lot.width), ld = static_cast<float>(lot.depth);
    const float offsets[4][2] = {{0, 0}, {0, lw}, {lw, ld}, {ld, 0}};
    const Transform place = Transform::at((static_cast<float>(lot.x) + offsets[k][0]) * kTile, (static_cast<float>(lot.y) + offsets[k][1]) * kTile,
                                          lot.elevation, -static_cast<float>(k) * 1.5707963267948966f);
    LotFootprint f{lot.id, static_cast<float>(lot.x) * kTile, static_cast<float>(lot.y) * kTile, (static_cast<float>(lot.x) + w) * kTile,
                   (static_cast<float>(lot.y) + d) * kTile, lot.elevation, lot.elevation, place, lot.texture};
    constexpr std::uint32_t kBeachLot = 0x80;
    if ((lot.flags & kBeachLot) != 0) {
        f.beachSide = lot.ownFacing;
    }
    const auto rect = effectTiles(lot);
    f.highlightTiles = rect;
    f.effectAnchor = {static_cast<float>(rect[0] + rect[2]) * kTile / 2, static_cast<float>(rect[1] + rect[3]) * kTile / 2, lot.elevation + kEffectAboveLot};
    constexpr std::uint8_t kApartmentLot = 9;
    if (lot.type == kApartmentLot) {
        f.building = lot.building;
    }
    constexpr std::uint8_t kApartmentBuilding = 8;
    if (lot.type == kApartmentBuilding) {
        auto& apartments = f.apartments.emplace();
        for (const auto& tenant : lot.tenants) {
            apartments.push_back(tenant.lot);
        }
    }
    return f;
}

std::optional<float> topOfInstance(const Scene& scene, const Instance& instance) {
    std::optional<float> top;
    if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
        return top;
    }
    const auto& m = instance.transform.m;
    for (const auto& part : scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
        for (std::size_t i = 0; i + 2 < part.positions.size(); i += 3) {
            const float z = m[8] * part.positions[i] + m[9] * part.positions[i + 1] + m[10] * part.positions[i + 2] + m[11];
            if (std::isfinite(z)) {
                top = std::max(top.value_or(z), z);
            }
        }
    }
    return top;
}

std::optional<float> placeImposterObjects(SceneBuilder& builder, const std::vector<ImposterObject>& objects, std::uint32_t lot) {
    std::optional<float> highest;
    for (const auto& object : objects) {
        const std::string model = builder.seasonModel(object.model);
        const int mesh = builder.model(model, builder.seasonMaterials(object.overrides));
        if (Instance* placed = builder.place(mesh, model, object.place)) {
            placed->litOutdoors = true;
            placed->imposterLot = lot;
            if (const auto top = topOfInstance(builder.scene(), *placed)) {
                highest = std::max(highest.value_or(*top), *top);
            }
            builder.markSeasonal(*placed, object.overrides);
        }
    }
    return highest;
}

AddedLot addPlacedLot(SceneBuilder& builder, PaintedTerrain& parts, const PaintedTerrain& ground, const std::filesystem::path& file,
                      const nhood::LotDescription& lot, float imposterZOffset, std::vector<std::string>& warnings) {
    AddedLot added{lotFootprint(lot), std::nullopt};
    auto& f = added.footprint;
    std::vector<ImposterObject> objects;
    // An apartment's own lot shows no imposter, as in addNeighborhood.
    std::map<std::uint8_t, int> placeholderMaterials, highlightMaterials;
    if ((lot.flags & nhood::kApartmentFlag) == 0 && std::filesystem::is_regular_file(file)) {
        try {
            float top = -std::numeric_limits<float>::infinity();
            if (addImposter(parts, file, lot, imposterZOffset, warnings, &top, nullptr, &objects)) {
                f.hasImposter = true;
                if (std::isfinite(top)) {
                    f.top = top;
                    f.effectAnchor[2] = top + kEffectAboveLot;
                }
            } else {
                f.placeholder = addLotHighlight(builder, ground, f, placeholderMaterial(builder, placeholderMaterials, lot.type), 0);
            }
            added.imposter = NeighborhoodSceneStats::ImposterLot{lot, file};
            added.imposter->empty = !f.hasImposter;
        } catch (const std::exception& ex) {
            warnings.push_back(file.filename().string() + ": " + ex.what());
        }
    }
    // The highlight follows the imposter's ground, so it is made over the ground with the imposter in.
    PaintedTerrain with;
    with.columns = ground.columns;
    with.rows = ground.rows;
    with.heights = ground.heights;
    with.normals = ground.normals;
    with.imposters = parts.imposters;
    f.highlight = addLotHighlight(builder, with, f, highlightMaterial(builder, highlightMaterials, lot.type), kGroundHighlightLift);
    if (const auto top = placeImposterObjects(builder, objects, lot.id)) {
        f.effectAnchor[2] = std::max(f.effectAnchor[2], *top + kEffectAboveLot);
    }
    return added;
}

Mesh lotHighlightMesh(const PaintedTerrain& ground, const LotFootprint& lot, int material, bool placeholder) {
    Mesh mesh;
    mesh.name = "lot highlight";
    if (auto p = placeholder ? lotHighlight(ground.columns, ground.rows, ground.heights, ground.normals, lot, material, 0)
                             : lotHighlight(ground, lot, material, kGroundHighlightLift)) {
        mesh.primitives.push_back(std::move(*p));
    }
    return mesh;
}

std::optional<Primitive> friendLotHighlight(const PaintedTerrain& ground, const LotFootprint& lot, int material) {
    LotFootprint whole = lot;
    const auto tile = [](float at) { return static_cast<std::int64_t>(std::lround(at / kTile)); };
    whole.highlightTiles = {tile(lot.x0), tile(lot.y0), tile(lot.x1), tile(lot.y1)};
    return lotHighlight(ground, whole, material, 0);
}

std::vector<OutlineTile> lotOutlineTiles(const LotFootprint& lot) {
    const auto [x0, y0, x1, y1] = lot.highlightTiles;
    std::vector<OutlineTile> out;
    if (x1 <= x0 || y1 <= y0) {
        return out;
    }
    const std::int64_t lastX = x1 - 1, lastY = y1 - 1;
    using enum OutlinePiece;
    if (lastX > x0 && lastY > y0) {
        out = {{x0, y0, Corner1}, {x0, lastY, Corner4}, {lastX, lastY, Corner3}, {lastX, y0, Corner2}};
    } else if (lastX > x0) {
        out = {{x0, y0, Short4}, {lastX, lastY, Short2}};
    } else {
        out = {{x0, y0, Short1}, {lastX, lastY, Short3}};
    }
    for (std::int64_t y = y0 + 1; y < lastY; ++y) {
        out.push_back({x0, y, Edge4});
    }
    for (std::int64_t x = x0 + 1; x < lastX; ++x) {
        out.push_back({x, lastY, Edge3});
    }
    for (std::int64_t y = y0 + 1; y < lastY; ++y) {
        out.push_back({lastX, y, Edge2});
    }
    for (std::int64_t x = x0 + 1; x < lastX; ++x) {
        out.push_back({x, y0, Edge1});
    }
    return out;
}

void addLotOutline(const PaintedTerrain& ground, const LotFootprint& lot, std::array<Primitive, kOutlinePieces>& pieces) {
    constexpr float kOutlineLift = 1.5f;
    const auto [x0, y0, x1, y1] = lot.highlightTiles;
    const std::size_t corners = static_cast<std::size_t>(ground.columns) * ground.rows;
    if (x0 < 0 || y0 < 0 || x1 >= ground.columns || y1 >= ground.rows || ground.heights.size() < corners || ground.normals.size() < corners * 3) {
        return;
    }
    for (const auto& tile : lotOutlineTiles(lot)) {
        Primitive& p = pieces[static_cast<std::size_t>(tile.piece)];
        const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
        for (const auto& [dx, dy] : {std::array{0, 0}, std::array{0, 1}, std::array{1, 1}, std::array{1, 0}}) {
            const std::size_t corner = static_cast<std::size_t>(tile.y + dy) * ground.columns + static_cast<std::size_t>(tile.x + dx);
            p.positions.insert(p.positions.end(), {static_cast<float>(tile.x + dx) * kTile, static_cast<float>(tile.y + dy) * kTile,
                                                   ground.heights[corner] + kOutlineLift});
            p.normals.insert(p.normals.end(), {ground.normals[corner * 3], ground.normals[corner * 3 + 1], ground.normals[corner * 3 + 2]});
            p.uvs.insert(p.uvs.end(), {static_cast<float>(dx), static_cast<float>(dy)});
        }
        p.indices.insert(p.indices.end(), {first, first + 2, first + 1, first, first + 3, first + 2});
    }
}

bool tooNearHoodGround(std::span<const float> corners, std::uint32_t width, std::uint32_t height, const std::array<float, 3>& point) {
    const std::size_t columns = std::size_t{width} + 1;
    if (corners.size() != columns * (std::size_t{height} + 1) || !std::isfinite(point[0]) || !std::isfinite(point[1])) {
        return false;
    }
    // The corner at the point's tile and the next one, each way, kept on the map.
    const auto around = [](float at, std::uint32_t tiles) {
        const float first = std::floor(at / kTile);
        const auto onMap = [tiles](float corner) { return static_cast<std::size_t>(std::clamp(corner, 0.0f, static_cast<float>(tiles))); };
        return std::array<std::size_t, 2>{onMap(first), onMap(first + 1)};
    };
    const auto xs = around(point[0], width), ys = around(point[1], height);
    float highest = -std::numeric_limits<float>::max();
    for (std::size_t y = ys[0]; y <= ys[1]; ++y) {
        for (std::size_t x = xs[0]; x <= xs[1]; ++x) {
            highest = std::max(highest, std::clamp(corners[y * columns + x], -200.0f, 10000.0f));
        }
    }
    return highest + 50 > point[2];
}

} // namespace ts2::scene
