// Not in the original game: the objects' part of bounce light, a grid over the lot of the light lot
// objects send and how solid each cell is, which the scene shader traces cones through.

#include "scene/lit_ground.hpp"
#include "scene/lot_scene.hpp"

#include "scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>

namespace ts2::scene::litground {

namespace {

constexpr float kCell = 1.0f / LitGround::kPerTile;  // a cell's size, half a tile, as the lit ground's texels
// Cells up from the lowest floor: 24 tiles, past any lot's roofs.
constexpr int kMostCellsUp = 48;
// Lots past this many cells (a 64 by 64 lot has under 800,000) get no grid.
constexpr std::size_t kMostCells = 2u << 20;
// Past this many sample points along a triangle's side, a broken file's huge triangle stops.
constexpr int kMostSteps = 64;
// The largest cells are 16 times the smallest, 8 tiles.
constexpr int kMostLevels = 5;
// Tiles within which a lamp's light lights both sides of a surface.
constexpr float kGlowReach = 0.5f;
// How much of a surface's light goes every way, whatever it faces (see cellOf).
constexpr float kEveryWay = 0.1f;

// A texture's colour where it shows, and how much of it shows (its alpha's average).
struct Look {
    Color color{1, 1, 1};
    float cover = 1;
};

// Adds a DXT block's sixteen colours, each weighed by its alpha, to `sum`, and their alphas to `alpha`.
void addBlock(const std::uint8_t* block, std::uint32_t format, double (&sum)[3], double& alpha) {
    const std::uint8_t* colors = format == kDxt1 ? block : block + 8;
    auto unpack = [](unsigned v) {
        return Color{static_cast<float>((v >> 11) & 31) / 31, static_cast<float>((v >> 5) & 63) / 63, static_cast<float>(v & 31) / 31};
    };
    const unsigned c0 = colors[0] | (colors[1] << 8), c1 = colors[2] | (colors[3] << 8);
    const Color a = unpack(c0), b = unpack(c1);
    const bool four = format != kDxt1 || c0 > c1;
    Color palette[4];
    palette[0] = a;
    palette[1] = b;
    for (std::size_t k = 0; k < 3; ++k) {
        palette[2][k] = four ? (2 * a[k] + b[k]) / 3 : (a[k] + b[k]) / 2;
        palette[3][k] = four ? (a[k] + 2 * b[k]) / 3 : 0.0f;
    }
    // A DXT5 block's alpha: two ends and the steps between them (six steps and the two extremes when
    // the first end is the smaller).
    float alphas[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    if (format == kDxt5) {
        const float a0 = block[0] / 255.0f, a1 = block[1] / 255.0f;
        alphas[0] = a0;
        alphas[1] = a1;
        for (int k = 2; k < 8; ++k) {
            alphas[k] = block[0] > block[1] ? ((8 - k) * a0 + (k - 1) * a1) / 7 : (k < 6 ? ((6 - k) * a0 + (k - 1) * a1) / 5 : (k == 6 ? 0.0f : 1.0f));
        }
    }
    std::uint64_t alphaBits = 0;
    for (int k = 0; k < 6; ++k) alphaBits |= static_cast<std::uint64_t>(block[2 + k]) << (8 * k);
    for (int i = 0; i < 16; ++i) {
        const unsigned index = (colors[4 + i / 4] >> ((i % 4) * 2)) & 3;
        float texelAlpha = 1;
        if (format == kDxt1) {
            texelAlpha = !four && index == 3 ? 0.0f : 1.0f;
        } else if (format == kDxt3) {
            texelAlpha = ((block[i / 2] >> ((i % 2) * 4)) & 15) / 15.0f;
        } else {
            texelAlpha = alphas[(alphaBits >> (3 * i)) & 7];
        }
        for (std::size_t k = 0; k < 3; ++k) sum[k] += palette[index][k] * texelAlpha;
        alpha += texelAlpha;
    }
}

// An image's look from a level at most 64 texels across, its colour weighed by alpha so what a
// cut-out texture leaves out plays no part. White and whole when it holds none.
Look lookOf(const Image& image) {
    double sum[3] = {0, 0, 0}, alpha = 0;
    std::size_t texels = 0;
    if (image.blockFormat != 0 && !image.blockLevels.empty()) {
        std::uint32_t w = image.width;
        std::size_t level = 0;
        while (level + 1 < image.blockLevels.size() && w > 64) {
            w = std::max(1u, w / 2);
            ++level;
        }
        const auto& data = image.blockLevels[level];
        const std::size_t size = image.blockFormat == kDxt1 ? 8 : 16;
        for (std::size_t at = 0; at + size <= data.size(); at += size) {
            addBlock(data.data() + at, image.blockFormat, sum, alpha);
            texels += 16;
        }
    } else {
        const std::vector<std::uint8_t>* pixels = &image.rgba;
        std::uint32_t w = image.width;
        for (const auto& smaller : image.smallerLevels) {
            if (w <= 64) break;
            w = std::max(1u, w / 2);
            pixels = &smaller;
        }
        for (std::size_t i = 0; i + 3 < pixels->size(); i += 4) {
            const double a = (*pixels)[i + 3] / 255.0;
            for (std::size_t k = 0; k < 3; ++k) sum[k] += (*pixels)[i + k] / 255.0 * a;
            alpha += a;
            ++texels;
        }
    }
    if (texels == 0 || alpha <= 0) {
        return {};
    }
    return {{static_cast<float>(sum[0] / alpha), static_cast<float>(sum[1] / alpha), static_cast<float>(sum[2] / alpha)},
            static_cast<float>(alpha / static_cast<double>(texels))};
}

// The game's light on an object's surface facing `n` at `p` (both in the scene's frame), as the
// scene's vertex shader works it out: the ambient plus each light by how much the surface faces it
// and how much of it gets there. The sun's lights are dimmed by `sun`.
Color lightAt(const ObjectLighting& lighting, const float* p, const float* n, float sun) {
    Color sum = lighting.ambient;
    const std::size_t count = std::min<std::size_t>(lighting.lights.size(), 8);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& l = lighting.lights[i];
        float toward[3] = {l.direction[0], l.direction[1], l.direction[2]};
        float reach = l.sun ? sun : 1.0f;
        if (l.point) {
            float v[3] = {l.position[0] - p[0], l.position[1] - p[1], l.position[2] - p[2]};
            const float d2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            const float length = std::sqrt(std::max(d2, 1e-12f));
            for (int k = 0; k < 3; ++k) toward[k] = v[k] / length;
            reach = d2 <= l.range ? 1 / (1 + l.falloff * d2) : 0.0f;
            // A lamp's own light from within half a tile lights both sides of its shade, which glows.
            if (d2 < kGlowReach * kGlowReach) {
                const float facing = std::fabs(n[0] * toward[0] + n[1] * toward[1] + n[2] * toward[2]) * reach;
                for (int k = 0; k < 3; ++k) sum[k] += facing * l.color[k];
                continue;
            }
            if (l.spot) {
                const float along = toward[0] * l.direction[0] + toward[1] * l.direction[1] + toward[2] * l.direction[2];
                const float span = l.coneInner - l.coneOuter;
                reach *= span > 1e-6f ? std::clamp((along - l.coneOuter) / span, 0.0f, 1.0f) : (along >= l.coneInner ? 1.0f : 0.0f);
            }
        }
        const float facing = std::max(0.0f, n[0] * toward[0] + n[1] * toward[1] + n[2] * toward[2]) * reach;
        for (int k = 0; k < 3; ++k) sum[k] += facing * l.color[k];
    }
    return sum;
}

// The six ways a cell's light is kept, as LitGround::Grid orders them.
constexpr float kFaces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

struct Accumulated {
    float light[6][3] = {};  // toward each of kFaces, summed over the points by how much they face it
    float facing[6] = {};    // how much the points face each way, summed
    float count = 0;
    float area = 0;  // the surface in the cell, in square tiles
};

using Cell = std::array<std::array<float, 4>, 6>;

// What a cell holds by its slot: -1 nothing, -2 a floor or wall (solid, sending nothing here as the
// lit ground holds their light), otherwise an index into `sums`.
Cell cellOf(std::int32_t slot, const std::vector<Accumulated>& sums) {
    Cell c{};
    if (slot == -2) {
        for (auto& face : c) face[3] = 1;
    } else if (slot >= 0) {
        const auto& s = sums[static_cast<std::size_t>(slot)];
        // As solid as the surface in it would be laid flat across it, so a thin pole blocks little.
        const float solid = std::min(1.0f, s.area / (kCell * kCell));
        // Each way, the light of the surfaces facing it, and a little of all of them, so a way nothing
        // faces still shows what the cell holds.
        for (std::size_t f = 0; f < 6; ++f) {
            const float weight = s.facing[f] + kEveryWay * s.count;
            c[f] = {s.light[f][0] / weight, s.light[f][1] / weight, s.light[f][2] / weight, solid};
        }
    }
    return c;
}

std::uint32_t pack(const std::array<float, 4>& c) {
    auto byte = [](float v) { return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    return byte(c[0] / 4 + 0.5f) | (byte(c[1] / 4 + 0.5f) << 8) | (byte(c[2] / 4 + 0.5f) << 16) | (byte(c[3]) << 24);
}

// The next level of the cells `cellAt` gives (a level nx by ny by nz, nothing past its edges), each
// standing for the eight below it. Each way's light is laid front to back, as seen by what it reaches:
// of each pair of cells along that way, the one nearer the viewer hides the other by how solid it is,
// so a wall still hides what is behind it at every size. Then the four pairs are averaged.
template <class CellAt>
std::vector<Cell> halve(const CellAt& cellAt, int nx, int ny, int nz) {
    const int mx = (nx + 1) / 2, my = (ny + 1) / 2, mz = (nz + 1) / 2;
    std::vector<Cell> next(static_cast<std::size_t>(mx) * static_cast<std::size_t>(my) * static_cast<std::size_t>(mz));
    Cell children[8];
    for (int z = 0; z < mz; ++z) {
        for (int y = 0; y < my; ++y) {
            for (int x = 0; x < mx; ++x) {
                for (int k = 0; k < 8; ++k) {
                    const int sx = x * 2 + (k & 1), sy = y * 2 + ((k >> 1) & 1), sz = z * 2 + (k >> 2);
                    children[k] = sx < nx && sy < ny && sz < nz
                                      ? cellAt((static_cast<std::size_t>(sz) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(sy)) * static_cast<std::size_t>(nx) +
                                               static_cast<std::size_t>(sx))
                                      : Cell{};
                }
                Cell& out = next[(static_cast<std::size_t>(z) * static_cast<std::size_t>(my) + static_cast<std::size_t>(y)) * static_cast<std::size_t>(mx) +
                                 static_cast<std::size_t>(x)];
                for (std::size_t f = 0; f < 6; ++f) {
                    const int axis = static_cast<int>(f / 2), bit = 1 << axis;
                    // Light going the positive way is seen from that side, where the higher child is.
                    const bool positive = f % 2 == 0;
                    float sum[3] = {0, 0, 0}, solid = 0;
                    for (int k = 0; k < 8; ++k) {
                        if (k & bit) continue;
                        const auto& front = children[positive ? k | bit : k][f];
                        const auto& back = children[positive ? k : k | bit][f];
                        for (std::size_t c3 = 0; c3 < 3; ++c3) sum[c3] += front[c3] * front[3] + (1 - front[3]) * back[c3] * back[3];
                        solid += front[3] + (1 - front[3]) * back[3];
                    }
                    out[f] = solid > 0 ? std::array<float, 4>{sum[0] / solid, sum[1] / solid, sum[2] / solid, solid / 4} : std::array<float, 4>{0, 0, 0, 0};
                }
            }
        }
    }
    return next;
}

} // namespace

ObjectSamples gatherObjects(const Scene& scene, const Transform& toLot) {
    ObjectSamples out;
    out.lightings = scene.lightSets;
    const int daylight = scene.objectLighting ? static_cast<int>(out.lightings.size()) : -1;
    if (scene.objectLighting) {
        out.lightings.push_back(*scene.objectLighting);
    }
    std::map<int, Look> imageLooks;
    std::map<std::pair<int, std::size_t>, std::size_t> shapes;  // by mesh and primitive, into out.shapes
    // Sale colours don't change what an object gives off. A rug's is a second model over it, left out here.
    const auto seeThrough = [](const Instance& instance) {
        return instance.shapeColor && ((!instance.whiteAmbient && !instance.shapeSolid) || instance.shadowFacts.type == kRugType);
    };
    // Doors and windows (object types 8 and 9) are left out: they stand in their walls and would
    // light them. So are fences and deck rails (tested above their box, as fences are): thin and
    // mostly gaps, they would light themselves.
    for (const Instance& instance : scene.instances) {
        if (instance.part != Part::Object || instance.objectType == 8 || instance.objectType == 9 || instance.sunTest == SunTest::AboveBox || instance.hidden ||
            instance.lightGroup == LightGroup::Sims || instance.neighborHouse || instance.imposterLot || instance.refusedLook || seeThrough(instance) ||
            instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
            continue;
        }
        const auto& primitives = scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives;
        for (std::size_t pi = 0; pi < primitives.size(); ++pi) {
            const Primitive& p = primitives[pi];
            if (p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size() || p.indices.empty()) continue;
            const Material& m = scene.materials[static_cast<std::size_t>(p.material)];
            if (m.alpha != AlphaMode::Opaque && m.alpha != AlphaMode::Mask) continue;
            ObjectSamples::Part part;
            part.color = {m.color[0], m.color[1], m.color[2]};
            if (m.image >= 0 && static_cast<std::size_t>(m.image) < scene.images.size()) {
                auto found = imageLooks.find(m.image);
                if (found == imageLooks.end()) found = imageLooks.emplace(m.image, lookOf(scene.images[static_cast<std::size_t>(m.image)])).first;
                for (std::size_t k = 0; k < 3; ++k) part.color[k] *= found->second.color[k];
                // A cut-out surface covers only where its texture shows.
                if (m.alpha == AlphaMode::Mask) part.cover = found->second.cover;
            }
            int set = instance.lightSet;
            if (pi < instance.partLightSets.size()) set = instance.partLightSets[pi];
            part.lighting = set >= 0 && static_cast<std::size_t>(set) < scene.lightSets.size() ? set : daylight;
            part.daylight = part.lighting == daylight;
            if (part.lighting < 0) continue;
            part.sun = pi < instance.sun.size() ? instance.sun[pi] : 1.0f;
            part.unlit = m.unlit;
            part.place = instance.transform.m;
            part.toLot = toLot.m;
            const auto key = std::make_pair(instance.mesh, pi);
            auto shape = shapes.find(key);
            if (shape == shapes.end()) {
                auto copy = std::make_shared<ObjectSamples::Shape>();
                copy->positions = p.positions;
                if (p.normals.size() == p.positions.size()) copy->normals = p.normals;
                copy->indices = p.indices;
                shape = shapes.emplace(key, out.shapes.size()).first;
                out.shapes.push_back(std::move(copy));
            }
            part.shape = shape->second;
            out.parts.push_back(part);
        }
    }
    return out;
}

std::shared_ptr<const LitGround::Grid> fillGrid(const LitGround& lit, const ObjectSamples& objects) {
    if (lit.levels <= 0 || lit.width <= 0 || lit.height <= 0) {
        return nullptr;
    }
    // The grid starts at the lowest floor.
    float low = 1e30f;
    for (const auto& t : lit.texels) {
        if (t[3] > LitGround::kNone) low = std::min(low, t[3]);
    }
    if (low > 1e29f) {
        return nullptr;
    }
    auto grid = std::make_shared<LitGround::Grid>();
    LitGround::Grid& g = *grid;
    g.origin = {0, 0, low - kCell};
    g.cell = kCell;
    g.nx = lit.width;
    g.ny = lit.height;
    g.nz = kMostCellsUp;
    const std::size_t total = static_cast<std::size_t>(g.nx) * static_cast<std::size_t>(g.ny) * static_cast<std::size_t>(g.nz);
    if (total > kMostCells) {
        return nullptr;
    }
    // Most cells stay empty, so only those an object reaches get sums.
    std::vector<std::int32_t> slots(total, -1);
    std::vector<Accumulated> sums;
    auto indexAt = [&](const float* lot) -> std::ptrdiff_t {
        const int x = static_cast<int>(std::floor((lot[0] - g.origin[0]) * (1 / kCell)));
        const int y = static_cast<int>(std::floor((lot[1] - g.origin[1]) * (1 / kCell)));
        const int z = static_cast<int>(std::floor((lot[2] - g.origin[2]) * (1 / kCell)));
        if (x < 0 || y < 0 || z < 0 || x >= g.nx || y >= g.ny || z >= g.nz) return -1;
        return static_cast<std::ptrdiff_t>((static_cast<std::size_t>(z) * static_cast<std::size_t>(g.ny) + static_cast<std::size_t>(y)) * static_cast<std::size_t>(g.nx) +
                                           static_cast<std::size_t>(x));
    };
    auto markSolid = [&](const float* lot) {
        if (const auto i = indexAt(lot); i >= 0 && slots[static_cast<std::size_t>(i)] == -1) slots[static_cast<std::size_t>(i)] = -2;
    };
    auto add = [&](const float* lot, const float (&sent)[6][3], const float (&toward)[6], float area) {
        const auto i = indexAt(lot);
        if (i < 0) return;
        auto& slot = slots[static_cast<std::size_t>(i)];
        // A wall's or floor's cell stays theirs: an object set into a wall (stairs against it) would
        // otherwise light the cells on the wall's far side too.
        if (slot == -2) return;
        if (slot < 0) {
            slot = static_cast<std::int32_t>(sums.size());
            sums.emplace_back();
        }
        auto& s = sums[static_cast<std::size_t>(slot)];
        for (int f = 0; f < 6; ++f) {
            for (int k = 0; k < 3; ++k) s.light[f][k] += sent[f][k];
            s.facing[f] += toward[f];
        }
        s.count += 1;
        s.area += area;
    };

    // Floors: the cell just under each texel's floor.
    for (int level = 0; level < lit.levels; ++level) {
        for (int v = 0; v < lit.height; ++v) {
            for (int u = 0; u < lit.width; ++u) {
                const float h = lit.texels[(static_cast<std::size_t>(level) * lit.height + static_cast<std::size_t>(v)) * lit.width + static_cast<std::size_t>(u)][3];
                if (h <= LitGround::kNone) continue;
                const float at[3] = {(u + 0.5f) * kCell, (v + 0.5f) * kCell, h - 0.01f};
                markSolid(at);
            }
        }
    }
    // Walls: the cells on both sides of each, from its bottom to its top.
    if (!lit.walls.empty()) {
        const int across = lit.width / LitGround::kPerTile + 1, along = lit.height / LitGround::kPerTile + 1;
        const std::size_t perLevel = static_cast<std::size_t>(across) * static_cast<std::size_t>(along) * 2;
        for (int level = 0; level < lit.levels; ++level) {
            for (int side = 0; side < 2; ++side) {
                for (int y = 0; y < along; ++y) {
                    for (int x = 0; x < across; ++x) {
                        const std::size_t i = (static_cast<std::size_t>(level) * perLevel + (side ? perLevel / 2 : 0) +
                                               static_cast<std::size_t>(y) * static_cast<std::size_t>(across) + static_cast<std::size_t>(x)) * LitGround::kWallTexels;
                        if (i >= lit.walls.size() || lit.walls[i][2] < 0.5f) continue;
                        for (float z = lit.walls[i][0] + kCell / 2; z < lit.walls[i][1]; z += kCell) {
                            for (int k = 0; k < LitGround::kPerTile; ++k) {
                                for (const float off : {-kCell / 2, kCell / 2}) {
                                    const float along1 = (k + 0.5f) * kCell;
                                    const float at[3] = {side == 0 ? x + along1 : x + off, side == 0 ? y + off : y + along1, z};
                                    markSolid(at);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Objects: their triangles, each lit as the game lights it at its middle and filled in with
    // points closer together than half a cell (one point for a smaller triangle).
    std::vector<float> world, lot, normals;
    for (const auto& part : objects.parts) {
        if (part.shape >= objects.shapes.size() || part.lighting < 0 || static_cast<std::size_t>(part.lighting) >= objects.lightings.size()) continue;
        const auto& shape = *objects.shapes[part.shape];
        const ObjectLighting& lighting = objects.lightings[static_cast<std::size_t>(part.lighting)];
        const Transform place{part.place}, toLot{part.toLot};
        const Transform toLotHere = toLot * place;
        // Each vertex placed once: in the scene and in the lot, and its normal in the scene.
        const std::size_t vertices = shape.positions.size() / 3;
        const bool hasNormals = shape.normals.size() == shape.positions.size();
        world.assign(shape.positions.begin(), shape.positions.end());
        lot.assign(shape.positions.begin(), shape.positions.end());
        for (std::size_t v = 0; v < vertices; ++v) {
            place.apply(&world[v * 3], true);
            toLotHere.apply(&lot[v * 3], true);
        }
        if (hasNormals) {
            normals.assign(shape.normals.begin(), shape.normals.end());
            for (std::size_t v = 0; v < vertices; ++v) place.apply(&normals[v * 3], false);
        }
        for (std::size_t t = 0; t + 2 < shape.indices.size(); t += 3) {
            const std::uint32_t idx[3] = {shape.indices[t], shape.indices[t + 1], shape.indices[t + 2]};
            if (idx[0] >= vertices || idx[1] >= vertices || idx[2] >= vertices) continue;
            const float* w[3] = {&world[idx[0] * 3], &world[idx[1] * 3], &world[idx[2] * 3]};
            const float* l[3] = {&lot[idx[0] * 3], &lot[idx[1] * 3], &lot[idx[2] * 3]};
            // The surface's facing: its vertices' normals where it has them, else its own.
            float n[3] = {0, 0, 0};
            if (hasNormals) {
                for (int k = 0; k < 3; ++k) {
                    for (std::size_t c = 0; c < 3; ++c) n[c] += normals[idx[k] * 3 + c];
                }
            } else {
                const float a[3] = {w[1][0] - w[0][0], w[1][1] - w[0][1], w[1][2] - w[0][2]};
                const float b[3] = {w[2][0] - w[0][0], w[2][1] - w[0][1], w[2][2] - w[0][2]};
                n[0] = a[1] * b[2] - a[2] * b[1];
                n[1] = a[2] * b[0] - a[0] * b[2];
                n[2] = a[0] * b[1] - a[1] * b[0];
            }
            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length < 1e-8f) continue;
            for (float& c : n) c /= length;
            const float middle[3] = {(w[0][0] + w[1][0] + w[2][0]) / 3, (w[0][1] + w[1][1] + w[2][1]) / 3, (w[0][2] + w[1][2] + w[2][2]) / 3};
            // An unlit surface shows its texture times the light unlit textures take.
            const Color light = part.unlit ? lighting.textureLight : lightAt(lighting, middle, n, part.sun);
            float facing[3] = {n[0], n[1], n[2]};
            toLot.apply(facing, false);
            float sent[6][3], toward[6];
            for (int f = 0; f < 6; ++f) {
                // A little of every surface goes every way (see cellOf).
                toward[f] = std::max(0.0f, facing[0] * kFaces[f][0] + facing[1] * kFaces[f][1] + facing[2] * kFaces[f][2]);
                for (std::size_t c = 0; c < 3; ++c) sent[f][c] = std::min(2.0f, light[c] * part.color[c]) * (toward[f] + kEveryWay);
            }
            float side = 0;
            for (int k = 0; k < 3; ++k) {
                const float* a = l[k];
                const float* b = l[(k + 1) % 3];
                side = std::max(side, (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
            }
            side = std::sqrt(side);
            const float e1[3] = {l[1][0] - l[0][0], l[1][1] - l[0][1], l[1][2] - l[0][2]}, e2[3] = {l[2][0] - l[0][0], l[2][1] - l[0][1], l[2][2] - l[0][2]};
            const float cross[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float area = 0.5f * std::sqrt(cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]) * part.cover;
            const float middleInLot[3] = {(l[0][0] + l[1][0] + l[2][0]) / 3, (l[0][1] + l[1][1] + l[2][1]) / 3, (l[0][2] + l[1][2] + l[2][2]) / 3};
            // A part lit by the daylight while it stands in a room has no light of the room's to send
            // (stairs, which no room lights), so it only blocks.
            const bool blockOnly = part.daylight && indoorAt(lit, middleInLot[0], middleInLot[1], middleInLot[2]);
            if (side < kCell / 2) {
                if (blockOnly) {
                    markSolid(middleInLot);
                } else {
                    add(middleInLot, sent, toward, area);
                }
                continue;
            }
            const int steps = std::clamp(static_cast<int>(std::ceil(side / (kCell / 2))), 1, kMostSteps);
            // Each point stands for an even share of the triangle.
            const float share = area / static_cast<float>((steps + 1) * (steps + 2) / 2);
            for (int i = 0; i <= steps; ++i) {
                for (int j = 0; i + j <= steps; ++j) {
                    const float u = static_cast<float>(i) / steps, v = static_cast<float>(j) / steps, r = 1 - u - v;
                    const float at[3] = {l[0][0] * r + l[1][0] * u + l[2][0] * v, l[0][1] * r + l[1][1] * u + l[2][1] * v, l[0][2] * r + l[1][2] * u + l[2][2] * v};
                    if (blockOnly) {
                        markSolid(at);
                    } else {
                        add(at, sent, toward, share);
                    }
                }
            }
        }
    }

    // Level 0 straight from the sums, then each level half the size of the one before. For each of
    // the six ways the packed light and how solid the cell is (see LitGround::Grid).
    g.cells.assign(total * 6, 0);
    // Each touched cell as level 0 holds it, by its slot.
    std::vector<Cell> touched(sums.size());
    Cell solidCell{};
    for (auto& face : solidCell) face[3] = 1;
    for (std::size_t i = 0; i < total; ++i) {
        if (slots[i] == -1) continue;
        Cell c = cellOf(slots[i], sums);
        // An object sends how much it differs from the average light around it, which the floors'
        // bounce and the room's light already bring: a dark one takes light away.
        if (slots[i] >= 0) {
            const std::size_t x = i % static_cast<std::size_t>(g.nx), y = i / static_cast<std::size_t>(g.nx) % static_cast<std::size_t>(g.ny);
            const std::size_t z = i / (static_cast<std::size_t>(g.nx) * static_cast<std::size_t>(g.ny));
            const Color around = averageAt(lit, g.origin[0] + (static_cast<float>(x) + 0.5f) * kCell, g.origin[1] + (static_cast<float>(y) + 0.5f) * kCell,
                                           g.origin[2] + (static_cast<float>(z) + 0.5f) * kCell);
            for (auto& face : c) {
                for (std::size_t k = 0; k < 3; ++k) face[k] -= around[k];
            }
            touched[static_cast<std::size_t>(slots[i])] = c;
        }
        for (std::size_t f = 0; f < 6; ++f) g.cells[i * 6 + f] = pack(c[f]);
    }
    int nx = g.nx, ny = g.ny, nz = g.nz;
    std::vector<Cell> level;
    g.levels = 1;
    while (g.levels < kMostLevels && nx > 1 && ny > 1 && nz > 1) {
        if (g.levels == 1) {
            level = halve([&](std::size_t i) { return slots[i] == -1 ? Cell{} : slots[i] == -2 ? solidCell : touched[static_cast<std::size_t>(slots[i])]; }, nx, ny, nz);
        } else {
            level = halve([&](std::size_t i) { return level[i]; }, nx, ny, nz);
        }
        nx = (nx + 1) / 2;
        ny = (ny + 1) / 2;
        nz = (nz + 1) / 2;
        for (const auto& c : level) {
            for (const auto& face : c) g.cells.push_back(pack(face));
        }
        ++g.levels;
    }
    return grid;
}

void addObjects(LitGround& lit, const Scene& scene, const Transform& toLot) {
    lit.grid = fillGrid(lit, gatherObjects(scene, toLot));
}

} // namespace ts2::scene::litground
