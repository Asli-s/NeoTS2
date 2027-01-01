#include "test_support.hpp"
#include "test_resources.hpp"

#include "content/downloads.hpp"
#include "content/material_shine.hpp"
#include "content/recolour_catalog.hpp"
#include "content/recolour_name.hpp"
#include "content/recolour_package.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/resource_types.hpp"
#include "formats/dxt_encode.hpp"
#include "formats/rcol.hpp"
#include "formats/scenegraph.hpp"
#include "formats/texture_writer.hpp"
#include "scene/builder.hpp"
#include "sim/recolour_rows.hpp"

namespace {

namespace fs = std::filesystem;
namespace texture = ts2::texture;
using ts2::content::RecolourState;
using ts2::content::RecolourSubset;
using ts2::content::Shine;
using ts2::content::ShineChange;
using ts2::content::shineName;
using ts2::content::shineOf;
using ts2::content::withShine;
using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kLifo = 0xED534136, kMmat = 0x4C697E5A;
constexpr std::uint32_t kDxt1 = 4, kDxt3 = 5, kDxt5 = 8;
constexpr const char* kToken = "0A1B2C3D";
constexpr std::uint32_t kFirst = 0x12345678;

template <class F>
bool throws(const F& run) {
    try {
        run();
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

Bytes noise(std::size_t count, std::uint32_t seed) {
    std::mt19937 random(seed);
    Bytes out(count);
    for (std::uint8_t& b : out) {
        b = static_cast<std::uint8_t>(random());
    }
    return out;
}

texture::Levels noisyTexture(std::uint32_t side, std::uint32_t format, std::uint32_t seed = 1) {
    texture::Levels out{side, side, format, {}, 0x12345678, 3.0f};
    for (std::uint32_t s = side; s > 0; s /= 2) {
        out.levels.push_back(noise(ts2::scenegraph::textureBytes(s, s, format), seed + s));
    }
    return out;
}

Bytes blocksFrom(const Bytes& level, std::size_t blockBytes, std::size_t block) {
    const auto at = level.begin() + static_cast<std::ptrdiff_t>(block * blockBytes);
    return {at, at + static_cast<std::ptrdiff_t>(blockBytes)};
}

void texturesAreWrittenAsRead() {
    for (const std::uint32_t format : {1u, 2u, 3u, kDxt1, kDxt3, 6u, kDxt5}) {
        texture::Levels made = noisyTexture(16, format);
        CHECK(texture::readLevels(texture::write("a_txtr", made)) == made);
        made.word = 0;
        made.bumpHeight = 1.0f;
        Bytes file = testres::blockTexture("a_txtr", 16, 16, format, made.levels);
        constexpr std::ptrdiff_t kClassId = 16 + 1 + 10;
        std::copy_n(Bytes{0x6C, 0x27, 0x4A, 0x1C}.begin(), 4, file.begin() + kClassId);
        CHECK(texture::write("a_txtr", texture::readLevels(file)) == file);
    }
    const auto image = ts2::scenegraph::parseImage(texture::write("a_txtr", noisyTexture(8, kDxt3)));
    CHECK(image.name == "a_txtr" && image.width == 8 && image.format == kDxt3 && image.mips.size() == 4 && image.bumpAmplitude == 3.0f);
    CHECK(texture::write(std::string(200, 'n'), noisyTexture(4, 1)).size() > 200);
}

testres::Bytes textureStart(std::uint32_t width, std::uint32_t height, std::uint32_t format, std::uint32_t levels, std::uint32_t faces = 1) {
    testres::Bytes b;
    testres::container(b, {}, {testres::kTxtr});
    testres::blockHeader(b, "cImageData", 9);
    testres::sgResource(b, "a_txtr");
    for (const std::uint32_t v : {width, height, format, levels, 0x3F800000u, faces, 0u}) {
        b.u32(v);
    }
    b.text("");
    return b;
}

Bytes textureWithLargeLevel(const Bytes& small) {
    testres::Bytes b = textureStart(8, 8, kDxt1, 2);
    b.u32(2);
    b.u8(0);
    b.u32(static_cast<std::uint32_t>(small.size()));
    b.bytes(small);
    b.u8(1);
    b.text("large_lifo");
    b.u32(7);
    b.f32(10);
    return b.out;
}

Bytes largeLevel(const Bytes& pixels) {
    testres::Bytes b;
    testres::container(b, {}, {kLifo});
    testres::blockHeader(b, "cLevelInfo", 1);
    testres::sgResource(b, "large_lifo");
    b.u32(8);
    b.u32(8);
    b.u32(0);
    b.u32(static_cast<std::uint32_t>(pixels.size()));
    b.bytes(pixels);
    return b.out;
}

void largeLevelsAreFollowed() {
    const Bytes large = noise(32, 5), small = noise(8, 6);
    const Bytes file = textureWithLargeLevel(small);
    const auto whole = texture::readLevels(file, [&](const std::string& name) { return name == "large_lifo" ? std::optional(largeLevel(large)) : std::nullopt; });
    CHECK(whole.width == 8 && whole.levels == std::vector<Bytes>({large, small}) && whole.word == 7);
    const auto rest = texture::readLevels(file);
    CHECK(rest.width == 4 && rest.height == 4 && rest.levels == std::vector<Bytes>{small});
}

void brokenTexturesAreRefused() {
    CHECK(throws([] { (void)texture::readLevels({}); }));
    const Bytes good = texture::write("a_txtr", noisyTexture(8, kDxt1));
    for (std::size_t size = 0; size < good.size(); ++size) {
        try {
            const auto read = texture::readLevels(std::span(good).first(size));
            CHECK(read.levels.size() == 4);
        } catch (const std::exception&) {
            continue;
        }
    }
    testres::Bytes huge = textureStart(4096, 4, kDxt1, 1);
    huge.u32(0);
    huge.u32(0);
    huge.f32(1);
    CHECK(throws([&] { (void)texture::readLevels(huge.out); }));
    testres::Bytes cube = textureStart(4, 4, kDxt1, 1, 2);
    for (int face = 0; face < 2; ++face) {
        cube.u32(1);
        cube.u8(0);
        cube.u32(8);
        cube.bytes(noise(8, 1));
        cube.u32(0);
        cube.f32(1);
    }
    CHECK(throws([&] { (void)texture::readLevels(cube.out); }));

    texture::Levels t = noisyTexture(8, kDxt1);
    t.levels[1].pop_back();
    CHECK(throws([&] { (void)texture::write("a", t); }));
    CHECK(throws([] { (void)texture::write("a", {}); }));
    texture::Levels many = noisyTexture(8, kDxt1);
    many.levels.resize(40, Bytes(8));
    CHECK(throws([&] { (void)texture::write("a", many); }));
    t = noisyTexture(8, kDxt1);
    const Bytes pixels = texture::levelPixels(t, 0);
    CHECK(throws([&] { texture::replaceLevel(t, 0, pixels, std::span(pixels).first(8)); }));
    CHECK(throws([&] { texture::replaceColours(t, std::span(pixels).first(8)); }));
    texture::Levels alpha = noisyTexture(8, 3);
    const Bytes black = texture::levelPixels(alpha, 0);
    CHECK(!texture::storesColours(3) && throws([&] { texture::replaceLevel(alpha, 0, black, black); }));
}

void onlyChangedBlocksAreCompressedAgain() {
    for (const std::uint32_t format : {kDxt1, kDxt3, kDxt5}) {
        const std::size_t blockBytes = format == kDxt1 ? 8 : 16;
        texture::Levels t = noisyTexture(8, format);
        t.levels[0][blockBytes * 3 - 8] = 0xFF;
        t.levels[0][blockBytes * 3 - 7] = 0xFF;
        t.levels[0][blockBytes * 3 - 6] = t.levels[0][blockBytes * 3 - 5] = 0;
        const texture::Levels stored = t;
        const Bytes before = texture::levelPixels(t, 0);
        texture::replaceLevel(t, 0, before, before);
        CHECK(t == stored);
        Bytes after = before;
        for (std::size_t y = 4; y < 8; ++y) {
            for (std::size_t x = 0; x < 4; ++x) {
                std::copy_n(Bytes{200, 40, 10}.begin(), 3, after.begin() + static_cast<std::ptrdiff_t>((y * 8 + x) * 4));
            }
        }
        texture::replaceLevel(t, 0, before, after);
        for (const std::size_t block : {0u, 1u, 3u}) {
            CHECK(blocksFrom(t.levels[0], blockBytes, block) == blocksFrom(stored.levels[0], blockBytes, block));
        }
        const Bytes now = texture::levelPixels(t, 0);
        int most = 0;
        for (std::size_t i = 0; i < now.size(); ++i) {
            most = std::max(most, std::abs(int{now[i]} - after[i]));
        }
        CHECK(most <= 6);
        if (format != kDxt1) {
            const Bytes had = blocksFrom(stored.levels[0], blockBytes, 2), has = blocksFrom(t.levels[0], blockBytes, 2);
            CHECK(std::equal(had.begin(), had.begin() + 8, has.begin()) && had != has);
        }
        CHECK(std::equal(t.levels.begin() + 1, t.levels.end(), stored.levels.begin() + 1));
    }
}

void changedAlphaIsStored() {
    for (const std::uint32_t format : {kDxt3, kDxt5}) {
        texture::Levels t{4, 4, format, {Bytes(16)}};
        const Bytes before = texture::levelPixels(t, 0);
        Bytes after(64, 255);
        for (std::size_t i = 0; i < 16; ++i) {
            after[i * 4 + 3] = i < 8 ? 0 : 204;
        }
        texture::replaceLevel(t, 0, before, after);
        CHECK(texture::levelPixels(t, 0) == after);
    }
}

void clearPixelsStayClear() {
    ts2::dxt::Block block;
    for (std::size_t i = 0; i < 16; ++i) {
        const Bytes pixel = i % 3 == 0 ? Bytes{9, 9, 9, 0} : i % 3 == 1 ? Bytes{255, 0, 0, 255} : Bytes{0, 0, 255, 255};
        std::copy(pixel.begin(), pixel.end(), block.begin() + static_cast<std::ptrdiff_t>(i * 4));
    }
    const auto stored = ts2::dxt::compressColours(block, true);
    const Bytes shown = ts2::scenegraph::decodeRgba(stored, 4, 4, kDxt1);
    for (std::size_t i = 0; i < 16; ++i) {
        const Bytes pixel(shown.begin() + static_cast<std::ptrdiff_t>(i * 4), shown.begin() + static_cast<std::ptrdiff_t>(i * 4 + 4));
        CHECK(pixel == (i % 3 == 0 ? Bytes{0, 0, 0, 0} : i % 3 == 1 ? Bytes{255, 0, 0, 255} : Bytes{0, 0, 255, 255}));
    }
    const Bytes clear = ts2::scenegraph::decodeRgba(ts2::dxt::compressColours(ts2::dxt::Block{}, true), 4, 4, kDxt1);
    CHECK(std::all_of(clear.begin(), clear.end(), [](std::uint8_t v) { return v == 0; }));
    const Bytes solid = ts2::scenegraph::decodeRgba(ts2::dxt::compressColours(ts2::dxt::Block{}, false), 4, 4, kDxt1);
    CHECK(solid[3] == 255);
}

void newColoursReachEveryLevel() {
    for (const std::uint32_t format : {1u, 2u, kDxt1, kDxt3, kDxt5}) {
        texture::Levels t{32, 32, format, {}};
        for (std::uint32_t s = 32; s > 0; s /= 2) {
            t.levels.emplace_back(ts2::scenegraph::textureBytes(s, s, format));
        }
        const texture::Levels stored = t;
        Bytes after = texture::levelPixels(t, 0);
        const Bytes alpha = after;
        for (std::size_t y = 0; y < 32; ++y) {
            for (std::size_t x = 0; x < 16; ++x) {
                after[(y * 32 + x) * 4] = 255;
                after[(y * 32 + x) * 4 + 3] = 77;
            }
        }
        texture::replaceColours(t, after);
        for (std::size_t level = 0; level < 5; ++level) {
            const std::size_t side = 32u >> level;
            const Bytes now = texture::levelPixels(t, level);
            for (std::size_t i = 0; i < side * side; ++i) {
                CHECK(now[i * 4] == (i % side < side / 2 ? 255 : 0) && now[i * 4 + 3] == alpha[3]);
            }
        }
        CHECK(t.levels[5] != stored.levels[5]);
    }
    texture::Levels holes{8, 8, kDxt1, {Bytes{0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, Bytes(8, 0)}};
    for (int i = 0; i < 3; ++i) {
        holes.levels[0].insert(holes.levels[0].end(), 8, 0);
    }
    const texture::Levels stored = holes;
    Bytes after = texture::levelPixels(holes, 0);
    after[0] = 255;
    texture::replaceColours(holes, after);
    CHECK(holes == stored);
}

Bytes materialBytes(const std::string& name, const std::string& textureName, const std::string& diffuse = "0.8,0.8,0.8") {
    std::vector<std::string> textures{"shine"};
    std::vector<std::pair<std::string, std::string>> properties{{"stdMatDiffCoef", diffuse}, {"stdMatEnvCubeTextureName", "shine"}};
    if (!textureName.empty()) {
        properties.insert(properties.begin(), {{"stdMatBaseTextureEnabled", "true"}, {"stdMatBaseTextureName", textureName}});
        textures.insert(textures.begin(), textureName);
    }
    return testres::material(name, "StandardMaterial", properties, textures);
}

RecolourState look(const std::string& material, const std::string& ending, std::uint32_t flags, int row, const texture::Levels& levels) {
    return {material, flags, row, materialBytes(material, material), material, levels, ending};
}

struct Files {
    std::map<std::pair<std::uint32_t, std::string>, Bytes> held;
    void material(const std::string& name, const std::string& textureName, const std::string& diffuse = "0.8,0.8,0.8") {
        held[{testres::kTxmt, name + "_txmt"}] = materialBytes(name, textureName, diffuse);
    }
    void texture(const std::string& name, const texture::Levels& levels) { held[{testres::kTxtr, name + "_txtr"}] = texture::write(name + "_txtr", levels); }
    ts2::content::ResourceSource source() const {
        return [this](std::uint32_t type, const std::string& name) {
            const auto found = held.find({type, name});
            return found != held.end() ? std::optional(found->second) : std::nullopt;
        };
    }
};

struct TestFolder {
    fs::path path = fs::temp_directory_path() / ("neots2-recolour-test-" + std::to_string(std::random_device{}()));
    TestFolder() = default;
    TestFolder(const TestFolder&) = delete;
    TestFolder& operator=(const TestFolder&) = delete;
    ~TestFolder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

std::optional<Bytes> resourceNamed(const fs::path& file, std::uint32_t type, const std::string& name) {
    const std::size_t bang = name.find('!');
    const auto key = ts2::hash::scenegraphKey(bang != std::string::npos ? name.substr(bang + 1) : name);
    ts2::dbpf::Package package{file};
    for (const auto& e : package.entries()) {
        if (e.key == ts2::dbpf::ResourceKey{type, 0x1C050000, key.instance, key.instanceHigh}) {
            return package.read(e);
        }
    }
    return std::nullopt;
}

void filesAreNamedPlainly() {
    using ts2::content::recolourFileName;
    CHECK(recolourFileName("Sofa - \"Loft\" by Lofty/Designs... - Navy Blue") == "Sofa - Loft by Lofty Designs - Navy Blue");
    CHECK(recolourFileName("  .../- ").empty() && recolourFileName("\xC3\x9C" "ber Stra\xC3\x9F" "e") == "Uber Strasse");
    CHECK(recolourFileName(std::string(500, 'a')).size() == 80);
    CHECK(recolourFileName("I\xC5\x9F\xC4\xB1k \xC5\x81\xC3\xB3" "d\xC5\xBA \xC5\xBF\xE3\x81\x82\xC3") == "Isik Lodz s");
    for (const char* name : {"con", "NUL", "Com1", "LPT9"}) {
        CHECK(recolourFileName(name) == std::string(name) + " Recolor" && recolourFileName(recolourFileName(name)) == recolourFileName(name));
    }
    CHECK(recolourFileName("Console") == "Console" && recolourFileName("com10") == "com10");
}

void longItemsGetShortNames() {
    using ts2::content::suggestedRecolourName;
    CHECK(suggestedRecolourName("Simple Sink", "Navy Blue") == "Simple Sink - Navy Blue");
    CHECK(suggestedRecolourName("Simple Sink from Krampft Industries", "Black") == "Simple Sink - Black");
    CHECK(suggestedRecolourName("Independent Expressionist Easel", "Dark Green") == "Expressionist Easel - Dark Green");
    CHECK(suggestedRecolourName("Big Rough and Comfy Double Bed", "Light Yellow") == "Comfy Double Bed - Light Yellow");
    CHECK(suggestedRecolourName("Simple Sink from Krampft Industries", "Dark Brown") == "Simple Sink - Dark Brown");
    CHECK(suggestedRecolourName("Mediocre Medieval Loveseat", "Dark Brown") == "Medieval Loveseat - Dark Brown");
    CHECK(suggestedRecolourName(std::string(60, 'x'), "Red") == std::string(28, 'x') + " - Red");
    CHECK(suggestedRecolourName("...", "Red") == "Recolor - Red" && suggestedRecolourName("", "") == "Recolor");
    CHECK(ts2::content::colourName({255, 255, 255}) == "White" && ts2::content::colourName({5, 5, 5}) == "Black");
    CHECK(ts2::content::colourName({0x26, 0x35, 0x6C}) == "Navy Blue" && ts2::content::colourName({0xF3, 0xA3, 0xBE}) == "Pink");
    CHECK(ts2::content::colourName({200, 30, 30}) == "Red" && ts2::content::colourName({0x23, 0x70, 0x6E}) == "Teal");
}

void aPlainRecolourIsWritten() {
    const TestFolder folder;
    const texture::Levels levels = noisyTexture(16, kDxt3);
    const RecolourSubset subset{"chairplain_cres", "seat_top", 0x1234ABCD, {look("chair_seat_red", "", 0, -1, levels)}, {}};
    const auto image = ts2::content::makeRecolourPackage(std::span(&subset, 1), kToken, kFirst);
    const fs::path file = ts2::content::writeRecolourPackage(folder.path / "Downloads", "Plain Chair - Red", image);
    CHECK(file.filename() == "Plain Chair - Red.package" && fs::exists(file));
    CHECK(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator()) == 1);

    const auto materials = ts2::content::packageRecolours(file);
    CHECK(materials.size() == 1);
    if (materials.size() != 1) {
        return;
    }
    const auto& m = materials[0];
    CHECK(m.model == "chairplain_cres" && m.subset == "seat_top" && m.name == "##0x1C050000!chairplain-0a1b2c3d_seat-top_recolour");
    CHECK(m.objectGuid == 0x1234ABCD && !m.isDefault && m.stateFlags == 0 && m.instance == kFirst && m.custom == file);
    CHECK(m.family.size() == 36 && m.family.starts_with("0a1b2c3d-") && m.family[14] == '4');

    const auto txmt = resourceNamed(file, testres::kTxmt, m.name + "_txmt");
    CHECK(txmt.has_value());
    const auto material = ts2::scenegraph::parseMaterial(txmt.value_or(Bytes{}));
    const std::string own = "chairplain-0a1b2c3d_seat-top_recolour";
    CHECK(material.name == own + "_txmt" && material.description == own && material.properties.at("stdMatDiffCoef") == "0.8,0.8,0.8");
    CHECK(material.properties.at("stdMatBaseTextureName") == m.name && material.textures == std::vector<std::string>({m.name, "shine"}));
    const auto txtr = resourceNamed(file, testres::kTxtr, m.name + "_txtr");
    CHECK(txtr && *txtr == texture::write(own + "_txtr", levels));
}

void theFieldsFollowTheGamesOrder() {
    const RecolourSubset subset{"chair_cres", "seat", 5, {look("a", "_dirty", 2, 3, noisyTexture(4, 1))}, {}};
    const auto image = ts2::content::makeRecolourPackage(std::span(&subset, 1), kToken, kFirst);
    std::vector<std::string> names;
    std::optional<std::vector<ts2::propset::Property>> properties;
    for (const auto& r : image.resources) {
        if (r.key.type == kMmat) {
            CHECK(r.key.group == 0xFFFFFFFF && r.key.instanceHigh == 0);
            const auto file = ts2::dbpf::writeImage(image);
            const TestFolder folder;
            fs::create_directories(folder.path);
            const fs::path at = folder.path / "a.package";
            std::ofstream(at, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
            ts2::dbpf::Package package{at};
            for (const auto& e : package.entries()) {
                if (e.key.type == kMmat) {
                    properties = ts2::propset::readBinary(package.read(e));
                }
            }
        }
    }
    CHECK(properties.has_value());
    for (const auto& p : properties.value_or(std::vector<ts2::propset::Property>{})) {
        names.push_back(p.name);
        CHECK(p.name != "objectStateIndex" || (p.type == ts2::propset::kIntType && p.word == 3));
        CHECK(p.name != "materialStateFlags" || p.word == 2);
    }
    CHECK(names == std::vector<std::string>({"creator", "defaultMaterial", "family", "flags", "materialStateFlags", "modelName", "name", "objectGUID",
                                             "objectStateIndex", "subsetName", "type"}));
}

void aLampTakesItsLooksAndItsFrame() {
    const TestFolder folder;
    const texture::Levels glass = noisyTexture(8, kDxt1, 1), lit = noisyTexture(8, kDxt1, 2), iron = noisyTexture(8, kDxt5, 3);
    Files files;
    for (const char* ending : {"_unlit", "_lit"}) {
        files.material(std::string("lamp_shade_red") + ending, std::string("lamp_shade_red") + ending);
        files.material(std::string("lamp_frame_red") + ending, "lamp_frame");
    }
    files.texture("lamp_shade_red_unlit", glass);
    files.texture("lamp_shade_red_lit", lit);
    files.texture("lamp_frame", iron);
    const std::vector<std::string> rows{"lamp_bulb_lit", "lamp_shade_white_lit", "lamp_shade_white_unlit", "lamp_frame_white_lit"};
    ts2::content::RecolourCatalog catalog;
    catalog.add({"lamp_cres", "shade", "lamp_shade_red_lit", "f", 2, 1, false, 77, {}});
    catalog.add({"lamp_cres", "shade", "lamp_shade_red_unlit", "f", 1, 0, false, 77, {}});
    const ts2::content::WornSubset worn{"Lamp", "Shade", 77, "lamp_shade_red_lit", rows, {{"frame", "lamp_frame_white_lit"}, {"gone", "missing"}, {"Shade", "lamp_frame"}}};
    const auto subset = ts2::content::gatherRecolourSubset(catalog, worn, files.source(), ts2::sim::recolourRow);
    CHECK(subset && subset->states.size() == 2 && subset->linked.size() == 1);
    if (!subset || subset->states.size() != 2 || subset->linked.size() != 1) {
        return;
    }
    CHECK(subset->model == "lamp_cres" && subset->subset == "shade" && subset->guid == 77);
    CHECK(subset->states[0].material == "lamp_shade_red_unlit" && subset->states[0].stateIndex == 2 && subset->states[0].stateFlags == 0);
    CHECK(subset->states[1].material == "lamp_shade_red_lit" && subset->states[1].stateIndex == 1 && subset->states[1].stateFlags == 1);
    CHECK(subset->states[0].texture == glass && subset->states[1].texture == lit);
    CHECK(subset->linked[0].states[1].material == "lamp_frame_red_lit" && subset->linked[0].states[0].texture == iron);

    const auto image = ts2::content::makeRecolourPackage(std::span(&*subset, 1), kToken, kFirst);
    CHECK(std::ranges::count(image.resources, testres::kTxmt, [](const auto& r) { return r.key.type; }) == 4);
    CHECK(std::ranges::count(image.resources, testres::kTxtr, [](const auto& r) { return r.key.type; }) == 3);
    const fs::path file = ts2::content::writeRecolourPackage(folder.path, "lamp", image);
    for (auto& m : ts2::content::packageRecolours(file)) {
        catalog.add(std::move(m));
    }
    const std::string start = "##0x1C050000!lamp-0a1b2c3d_";
    const auto* unlit = catalog.find("lamp", "shade", start + "shade_recolour_unlit");
    const auto* shining = catalog.find("lamp", "shade", start + "shade_recolour_lit");
    CHECK(unlit != nullptr && shining != nullptr && unlit->family == shining->family && catalog.family("lamp", unlit->family).size() == 2);

    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, rows);
    SmallWorld w;
    ts2::sim::SimObject& lamp = *w.world.find(3);
    lamp.group = kObjectGroup;
    w.world.setLinkedGroups([](const ts2::sim::SimObject&, const std::string&) {
        return std::vector<ts2::sim::World::LinkedGroup>{{"frame", "lamp_frame_white_lit"}};
    });
    CHECK(ts2::sim::applyRecolour(code, lamp, catalog, "lamp_cres", "shade", start + "shade_recolour_unlit"));
    CHECK(lamp.materialNames == std::vector<std::string>({"", "", start + "shade_recolour_lit", start + "shade_recolour_unlit"}));
    ts2::sim::putMaterial(w.world, lamp, {"shade", start + "shade_recolour_lit"}, true);
    CHECK(lamp.materialChanges.size() == 2);
    for (const auto& change : lamp.materialChanges) {
        const auto txmt = resourceNamed(file, testres::kTxmt, change.material + "_txmt");
        CHECK(txmt.has_value());
        const auto material = ts2::scenegraph::parseMaterial(txmt.value_or(Bytes{}));
        CHECK(resourceNamed(file, testres::kTxtr, material.properties.at("stdMatBaseTextureName") + "_txtr").has_value());
    }
}

void otherDesignsComeFromTheCatalog() {
    Files files;
    ts2::content::RecolourCatalog catalog;
    std::uint32_t instance = 0;
    const auto add = [&](const std::string& name, const std::string& subset, std::uint32_t flags, const texture::Levels& levels, const fs::path& custom = {}) {
        files.material(name, name);
        files.texture(name, levels);
        catalog.add({"sofa_cres", subset, name, name, ++instance, flags, false, 5, custom});
    };
    const texture::Levels red = noisyTexture(8, kDxt1, 1), blue = noisyTexture(8, kDxt1, 2), green = noisyTexture(8, kDxt1, 3);
    add("mine", "top", 0, green, "mine.package");
    add("##0x1C050000!sofa-0a1b2c3d_top_recolour", "top", 0, noisyTexture(8, kDxt1, 7), "made.package");
    add("sofa_red", "top", 0, red);
    add("sofa_blue", "top", 0, blue);
    add("sofa_blue_again", "top", 0, blue);
    add("sofa_blue_dirty", "top", 2, noisyTexture(8, kDxt1, 4));
    add("sofa_large", "top", 0, noisyTexture(16, kDxt1, 5));
    add("sofa_legs", "legs", 0, noisyTexture(8, kDxt1, 6));
    const ts2::content::WornSubset worn{"Sofa", "Top", 5, "sofa_red", {}, {}};
    const auto subset = ts2::content::gatherRecolourSubset(catalog, worn, files.source(), ts2::sim::recolourRow);
    CHECK(subset.has_value());
    if (subset) {
        using Designs = std::vector<ts2::content::OtherDesign>;
        CHECK(ts2::content::otherDesigns(catalog, worn, subset->states[0], files.source()) == Designs({{"sofa_blue", blue}, {"mine", green}}));
        auto made = subset->states[0];
        made.textureName += ts2::content::originMark({ts2::content::designNumber("##0x1C050000!Mine"), {2, 1}});
        CHECK(ts2::content::otherDesigns(catalog, worn, made, files.source()) == Designs({{"mine", green}, {"sofa_blue", blue}}));
        const auto origin = ts2::content::originOf(made.textureName);
        CHECK(origin && origin->design == ts2::content::designNumber("mine") && origin->colours == std::vector<std::size_t>({2, 1}));
        CHECK(!ts2::content::originOf("sofa_red") && !ts2::content::originOf("-f1234567-2") && !ts2::content::originOf("a-f12345678-") && !ts2::content::originOf("a-f12345678-20"));
    }
}

void recolourRowsMatchInAnyLetterCase() {
    const std::vector<std::string> rows{"showervalue_surfaces_clean", "showervalue_Surfaces_Dirty", "showerValue"};
    CHECK(ts2::sim::recolourRow(rows, "showerValue_cres", "surfaces", "##0x1c050000!mine_Dirty") == 1u);
    CHECK(ts2::sim::recolourRow(rows, "showerValue_cres", "Surfaces", "mine_clean") == 0u);
    CHECK(ts2::sim::recolourRow(rows, "showerValue", "surfaces", "mine_clean") == 2u);
    CHECK(!ts2::sim::recolourRow(rows, "showerValue_cres", "curtain", "mine_clean"));
}

void missingLooksComeFromTheObject() {
    Files files;
    const texture::Levels clean = noisyTexture(8, kDxt1, 1), dirty = noisyTexture(8, kDxt1, 2);
    files.material("mine", "mine");
    files.texture("mine", clean);
    files.material("sink_bowl_white_dirty", "##0x1c050000!dirt");
    files.texture("dirt", dirty);
    files.material("sink_pipe_clean", "pipe");
    files.material("sink_pipe_dirty", "nothing");
    files.texture("pipe", clean);
    const std::vector<std::string> rows{"sink_bowl_white_clean", "sink_bowl_white_dirty", "sink_pipe_old_clean", "sink_pipe_old_dirty"};
    const ts2::content::RecolourCatalog none;
    const auto bowl = ts2::content::gatherRecolourSubset(none, {"Sink", "Bowl", 9, "mine", rows, {}}, files.source(), ts2::sim::recolourRow);
    CHECK(bowl && bowl->model == "sink_cres" && bowl->subset == "bowl" && bowl->states.size() == 2);
    CHECK(bowl && bowl->states.size() == 2 && bowl->states[0].ending == "_clean" && bowl->states[0].stateIndex == 0 && bowl->states[0].texture == clean);
    CHECK(bowl && bowl->states.size() == 2 && bowl->states[1].ending == "_dirty" && bowl->states[1].stateFlags == 2 && bowl->states[1].stateIndex == 1 &&
          bowl->states[1].texture == dirty);

    const auto pipe = ts2::content::gatherRecolourSubset(none, {"sink_cres", "pipe", 9, "sink_pipe_clean", rows, {}}, files.source(), ts2::sim::recolourRow);
    CHECK(pipe && pipe->states.size() == 2 && pipe->states[1].material == "sink_pipe_dirty" && pipe->states[1].texture.levels.empty());
    const auto image = ts2::content::makeRecolourPackage(std::span(&*pipe, 1), kToken, kFirst);
    CHECK(std::ranges::count(image.resources, testres::kTxmt, [](const auto& r) { return r.key.type; }) == 2);
    CHECK(std::ranges::count(image.resources, testres::kTxtr, [](const auto& r) { return r.key.type; }) == 1);

    const auto lit = ts2::content::gatherRecolourSubset(none, {"Glow", "tube", 9, "sink_pipe_clean", {}, {}}, files.source(), ts2::sim::recolourRow);
    CHECK(lit && lit->model == "glow_cres" && lit->states.size() == 1 && lit->states[0].stateIndex == -1);
    CHECK(!ts2::content::gatherRecolourSubset(none, {"sink", "pipe", 9, "sink_pipe_dirty", {}, {}}, files.source(), ts2::sim::recolourRow));
    CHECK(!ts2::content::gatherRecolourSubset(none, {"sink", "pipe", 9, "unknown", {}, {}}, files.source(), ts2::sim::recolourRow));
}

void aTintGoesIntoThePixels() {
    Files files;
    texture::Levels grey{1, 1, 1, {{100, 100, 100, 50}}};
    files.texture("cloth", grey);
    files.material("tinted", "cloth", "0.4,0.8,0.2");
    files.material("grey", "cloth", "0.5,0.5,0.5");
    files.material("odd", "cloth", "0.4,nan,");
    const auto gather = [&](const char* material) {
        return ts2::content::gatherRecolourSubset({}, {"rug", "top", 1, material, {}, {}}, files.source(), ts2::sim::recolourRow);
    };
    const auto tinted = gather("tinted"), plain = gather("grey"), odd = gather("odd");
    CHECK(tinted && tinted->states[0].texture.levels[0] == Bytes({25, 100, 50, 50}));
    CHECK(tinted && ts2::scenegraph::parseMaterial(tinted->states[0].txmt).properties.at("stdMatDiffCoef") == "0.8,0.8,0.8");
    CHECK(plain && plain->states[0].texture == grey && plain->states[0].txmt == materialBytes("grey", "cloth", "0.5,0.5,0.5"));
    CHECK(odd && odd->states[0].texture == grey);
    CHECK(tinted && plain && tinted->states[0].tinted && !plain->states[0].tinted);
}

void onlyDrawnTexturesTakeColours() {
    using ts2::scenegraph::drawsBaseTexture;
    CHECK(drawsBaseTexture("StandardMaterial", "true") && !drawsBaseTexture("StandardMaterial", "false") && !drawsBaseTexture("StandardMaterial", ""));
    CHECK(drawsBaseTexture("PhongTexture", "") && drawsBaseTexture("UnlitTextureAlpha", "false") && !drawsBaseTexture("PhongAlpha", "true"));
    Files files;
    files.texture("cloth", noisyTexture(4, 1));
    const std::vector<std::pair<std::string, std::string>> off{{"stdMatBaseTextureEnabled", "false"}, {"stdMatBaseTextureName", "cloth"}};
    files.held[{testres::kTxmt, "off_txmt"}] = testres::material("off", "StandardMaterial", off, {"cloth"});
    files.held[{testres::kTxmt, "old_txmt"}] = testres::material("old", "PhongTexture", off, {"cloth"});
    const auto gather = [&](const char* material) {
        return ts2::content::gatherRecolourSubset({}, {"rug", "top", 1, material, {}, {}}, files.source(), ts2::sim::recolourRow);
    };
    CHECK(!gather("off") && gather("old"));
}

void aSharedPartIsWrittenOnce() {
    const auto red = noisyTexture(4, 1, 1), blue = noisyTexture(4, 1, 2), green = noisyTexture(4, 1, 3);
    const auto state = [&](const char* name, const texture::Levels& levels) { return std::vector{look(name, "", 0, -1, levels)}; };
    const RecolourSubset subsets[] = {{"a_cres", "seat", 1, state("s", red), {{"frame", state("f", blue)}, {"back", state("b", green)}}},
                                      {"a_cres", "back", 1, state("b", blue), {{"frame", state("f", green)}}}};
    const TestFolder folder;
    const fs::path file = ts2::content::writeRecolourPackage(folder.path, "a", ts2::content::makeRecolourPackage(subsets, kToken, kFirst));
    const auto shown = [&](const std::string& group) {
        const auto txmt = resourceNamed(file, testres::kTxmt, "a-0a1b2c3d_" + group + "_recolour_txmt");
        const auto name = ts2::scenegraph::parseMaterial(txmt.value_or(Bytes{})).properties.at("stdMatBaseTextureName");
        return texture::readLevels(resourceNamed(file, testres::kTxtr, name + "_txtr").value_or(Bytes{}));
    };
    CHECK(shown("seat") == red && shown("frame") == blue && shown("back") == blue);
    CHECK(std::ranges::count(ts2::dbpf::Package{file}.entries(), testres::kTxmt, [](const auto& e) { return e.key.type; }) == 3);
}

void looksShareATextureOnlyWhileItIsTheSame() {
    RecolourSubset subset{"lamp_cres", "shade", 1, {look("same", "_unlit", 0, 0, noisyTexture(4, 1)), look("same", "_lit", 1, 1, noisyTexture(4, 1))}, {}};
    const auto textures = [&] {
        const auto image = ts2::content::makeRecolourPackage(std::span(&subset, 1), kToken, kFirst);
        return std::ranges::count(image.resources, testres::kTxtr, [](const auto& r) { return r.key.type; });
    };
    CHECK(textures() == 1);
    ++subset.states[1].texture.levels[0][0];
    CHECK(textures() == 2);
}

void brokenRecoloursAreRefused() {
    const auto made = [](const RecolourSubset& subset, std::string_view token) { return ts2::content::makeRecolourPackage(std::span(&subset, 1), token, kFirst); };
    const RecolourSubset good{"a_cres", "b", 1, {look("m", "", 0, -1, noisyTexture(4, 1))}, {}};
    CHECK(throws([] { (void)ts2::content::makeRecolourPackage({}, kToken, kFirst); }));
    for (const char* token : {"", "0a1b2c3", "0a1b2c3d4", "0a1b2c3g", "../../aa"}) {
        CHECK(throws([&] { (void)made(good, token); }));
    }
    RecolourSubset bad = good;
    bad.states.clear();
    CHECK(throws([&] { (void)made(bad, kToken); }));
    bad = good;
    bad.states[0].txmt.resize(20);
    CHECK(throws([&] { (void)made(bad, kToken); }));
    bad = good;
    bad.states[0].txmt = materialBytes("m", "");
    CHECK(throws([&] { (void)made(bad, kToken); }));
    bad = good;
    bad.states[0].texture.levels[0].pop_back();
    CHECK(throws([&] { (void)made(bad, kToken); }));
    bad = good;
    bad.linked.push_back({"c", {}});
    CHECK(throws([&] { (void)made(bad, kToken); }));

    const RecolourSubset two[] = {good, {"a_cres", "c", 1, good.states, {}}};
    const auto image = ts2::content::makeRecolourPackage(two, kToken, kFirst);
    CHECK(std::ranges::count(image.resources, kMmat, [](const auto& r) { return r.key.type; }) == 2);
}

void anExistingFileIsKept() {
    const TestFolder folder;
    const RecolourSubset subset{"a_cres", "b", 1, {look("m", "", 0, -1, noisyTexture(4, 1))}, {}};
    const auto image = ts2::content::makeRecolourPackage(std::span(&subset, 1), kToken, kFirst);
    fs::create_directories(folder.path);
    const fs::path there = folder.path / "a.package";
    std::ofstream(there) << "mine";
    CHECK(ts2::content::writeRecolourPackage(folder.path, "a", image).filename() == "a 2.package");
    CHECK(ts2::content::writeRecolourPackage(folder.path, "a", image).filename() == "a 3.package");
    CHECK(fs::file_size(there) == 4 && std::distance(fs::directory_iterator(folder.path), fs::directory_iterator()) == 3);
    CHECK(throws([&] { (void)ts2::content::writeRecolourPackage(there, "a", image); }));
    for (const char* name : {"", "..", "b.c", "../d", "e:"}) {
        CHECK(throws([&] { (void)ts2::content::writeRecolourPackage(folder.path, name, image); }));
    }
    CHECK(ts2::content::packageRecolours(there).empty() && ts2::content::packageRecolours(folder.path / "none.package").empty());
}

void aWrittenRecolourStaysUntilDeleted() {
    static const TestFolder folder;
    const RecolourSubset subset{"stool_cres", "wood", 42, {look("m", "", 0, -1, noisyTexture(4, 1))}, {}};
    const auto image = ts2::content::makeRecolourPackage(std::span(&subset, 1), kToken, kFirst);
    ts2::content::useDownloads({});
    CHECK(ts2::content::loadRecolourCatalog({}).materials("stool").empty());
    const fs::path file = ts2::content::writeRecolourPackage(folder.path, "stool", image);
    CHECK(!ts2::content::deleteDownload(file) && fs::exists(file));
    const auto version = ts2::content::downloadsVersion();
    ts2::content::addWrittenDownload(file);
    const auto written = ts2::content::downloadsVersion();
    ts2::content::addWrittenDownload(file);
    CHECK(written != version && ts2::content::downloadsVersion() != written);
    CHECK(std::ranges::count(ts2::content::writtenDownloads(), file) == 1);
    const auto catalog = ts2::content::loadRecolourCatalog({});
    CHECK(catalog.materials("stool").size() == 1 && catalog.customModels("wood").contains("stool"));

    const auto root = testres::gameFolder("neots2-recolour-assets-test", testres::squareModel("square"));
    {
        ts2::scene::Assets before(root);
        CHECK(before.byName(testres::kTxmt, "##0x1C050000!stool-0a1b2c3d_wood_recolour_txmt").has_value());
    }
    CHECK(ts2::content::deleteDownload(file) && !fs::exists(file) && ts2::content::downloadDeleted(file));
    CHECK(!ts2::content::deleteDownload(file) && ts2::content::writtenDownloads().empty());
    CHECK(ts2::content::loadRecolourCatalog({}).materials("stool").empty());
    ts2::content::useDownloads({});
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

void unsavedRecoloursShareAFile() {
    const TestFolder folder;
    const fs::path file = folder.path / ts2::content::kUnsavedRecoloursFile;
    const RecolourSubset subset{"stool_cres", "wood", 42, {look("m", "_clean", 0, -1, noisyTexture(4, 1)), look("n", "_dirty", 2, -1, noisyTexture(4, 1, 2))}, {}};
    const auto made = [&](const char* token, bool unsaved) { return ts2::content::makeRecolourPackage(std::span(&subset, 1), token, kFirst, unsaved); };
    CHECK(throws([&] { (void)ts2::content::addUnsavedRecolour(file, made("0a1b2c40", false)); }) && !fs::exists(file));
    CHECK(ts2::content::addUnsavedRecolour(file, made("0a1b2c40", true)) == kFirst);
    {
        ts2::dbpf::Package open(file);
        auto entries = open.entries();
        std::erase_if(entries, [](const auto& e) { return e.key.type == ts2::types::kDirectory; });
        const auto held = [&] {
            std::vector<Bytes> out;
            for (const auto& e : entries) {
                out.push_back(open.readRaw(e));
            }
            return out;
        };
        const auto before = held();
        CHECK(before.size() >= 6);
        CHECK(ts2::content::addUnsavedRecolour(file, made("0a1b2c41", true)) == kFirst + 2);
        CHECK(held() == before);
        open.close();
        CHECK(held() == before);
    }
    CHECK(std::distance(fs::directory_iterator(folder.path), fs::directory_iterator()) == 1);

    const auto materials = ts2::content::packageRecolours(file);
    CHECK(materials.size() == 4 && std::ranges::all_of(materials, &ts2::content::RecolourMaterial::unsaved));
    ts2::content::RecolourCatalog catalog;
    for (const auto& m : materials) {
        CHECK(resourceNamed(file, testres::kTxmt, m.name + "_txmt").has_value());
        catalog.add(m);
    }
    CHECK(catalog.customModels("wood").empty() && !materials.empty() && catalog.find("stool", "wood", materials[0].name) != nullptr);
    ts2::content::DesignSubset wood{"wood", {}, "stool", 42, "stool_wood", {}};
    CHECK(ts2::content::recolourStrips(catalog, std::span(&wood, 1)).empty());
    wood.unsaved = {"##0x1C050000!stool-0a1b2c41_wood_recolour_clean", "##0x1C050000!stool-0a1b2c41_wood_recolour_dirty"};
    const auto strips = ts2::content::recolourStrips(catalog, std::span(&wood, 1));
    CHECK(strips.size() == 1 && strips[0].choices.size() == 2 && strips[0].choices[0].own && strips[0].choices[1].unsaved);

    std::ofstream(file, std::ios::binary | std::ios::trunc) << "none";
    CHECK(throws([&] { (void)ts2::content::addUnsavedRecolour(file, made("0a1b2c42", true)); }) && fs::file_size(file) == 4);
}

void unsavedRecoloursInOneFileAreToldApart() {
    ts2::content::RecolourChoice one, other;
    one.custom = other.custom = std::filesystem::path("folder") / ts2::content::kUnsavedRecoloursFile;
    one.material = "##0x1C050000!sink-0a1b2c3d_sink_recolour_clean";
    other.material = "##0x1C050000!sink-1a1b2c3d_sink_recolour_clean";
    one.unsaved = other.unsaved = true;
    CHECK(ts2::content::recolourPlace(one) != ts2::content::recolourPlace(other) && ts2::content::isUnsavedPlace(ts2::content::recolourPlace(one)));
    one.unsaved = false;
    CHECK(ts2::content::recolourPlace(one) == one.custom && !ts2::content::isUnsavedPlace(one.custom) && !ts2::content::isUnsavedPlace({}));
}

void aRecolourIsChangedInItsFile() {
    const TestFolder folder;
    const auto of = [](const char* subset, std::uint32_t seed) {
        return RecolourSubset{"stool_cres", subset, 42, {look("m", "_clean", 0, -1, noisyTexture(4, 1, seed)), look("n", "_dirty", 2, -1, noisyTexture(4, 1, seed + 1))}, {}};
    };
    const RecolourSubset both[] = {of("wood", 1), of("seat", 5)};
    const fs::path file = ts2::content::writeRecolourPackage(folder.path, "stool", ts2::content::makeRecolourPackage(both, kToken, kFirst));
    const auto textureOf = [&](const std::string& material) {
        const auto txmt = resourceNamed(file, testres::kTxmt, material + "_txmt");
        const auto name = txmt ? ts2::scenegraph::parseMaterial(*txmt).properties.at("stdMatBaseTextureName") : std::string();
        return std::pair(name, resourceNamed(file, testres::kTxtr, name + "_txtr"));
    };
    const std::string wood = std::string("##0x1C050000!stool-") + kToken + "_wood_recolour_clean", seat = std::string("##0x1C050000!stool-") + kToken + "_seat_recolour_clean";
    CHECK(ts2::content::recolourToken(wood) == "0a1b2c3d" && ts2::content::recolourToken("stool_wood").empty());
    CHECK(ts2::content::recolourToken("_recolour").empty() && ts2::content::recolourToken("##0x1C050000!stool-0a1b2c3g_wood_recolour").empty());
    const auto before = ts2::content::packageRecolours(file);
    const auto hadWood = textureOf(wood), hadSeat = textureOf(seat);
    const RecolourSubset changed = of("wood", 9);
    for (const char* ending : {"-00000001", "-00000002"}) {
        ts2::content::changeRecolourPackage(file, ts2::content::makeRecolourPackage(std::span(&changed, 1), kToken, 7, false, ending));
    }
    const auto after = ts2::content::packageRecolours(file);
    CHECK(before.size() == 4 && after.size() == 4);
    for (const auto& m : before) {
        CHECK(std::ranges::any_of(after, [&](const auto& n) { return n.name == m.name && n.family == m.family && n.instance == m.instance; }));
    }
    const auto nowWood = textureOf(wood);
    CHECK(nowWood.second && nowWood.first != hadWood.first && nowWood.second != hadWood.second && textureOf(seat) == hadSeat);
    CHECK(!resourceNamed(file, testres::kTxtr, hadWood.first + "_txtr"));
    ts2::dbpf::Package open(file);
    CHECK(std::ranges::count(open.entries(), testres::kTxtr, [](const auto& e) { return e.key.type; }) == 4);
    open.close();
    const auto size = fs::file_size(file);
    std::ofstream(folder.path / "broken.package") << "none";
    CHECK(throws([&] { ts2::content::changeRecolourPackage(folder.path / "broken.package", ts2::content::makeRecolourPackage(both, kToken, 7)); }));
    CHECK(fs::file_size(file) == size && fs::file_size(folder.path / "broken.package") == 4);
}

void plainColoursGetATexture() {
    Files files;
    const std::vector<std::pair<std::string, std::string>> brown{{"stdMatDiffCoef", "0.4,0.2,0.1"}};
    files.held[{testres::kTxmt, "wood_txmt"}] = testres::material("wood", "Phong", brown);
    files.held[{testres::kTxmt, "none_txmt"}] = testres::material("none", "Null", brown);
    const auto gather = [&](const char* material) {
        return ts2::content::gatherRecolourSubset({}, {"stairs", "steps", 1, material, {}, {}}, files.source(), ts2::sim::recolourRow);
    };
    const auto wood = gather("wood");
    CHECK(wood && !gather("none"));
    if (!wood) {
        return;
    }
    const auto& state = wood->states[0];
    CHECK(state.tinted && state.texture.width == 8 && state.texture.levels.size() == 4 && state.texture.levels[3] == Bytes({64, 128, 255, 255}));
    const auto material = ts2::scenegraph::parseMaterial(state.txmt);
    CHECK(material.type == "PhongTexture" && material.properties.at("stdMatDiffCoef") == "0.4,0.4,0.4");
    const auto image = ts2::content::makeRecolourPackage(std::span(&*wood, 1), kToken, kFirst);
    CHECK(std::ranges::count(image.resources, testres::kTxtr, [](const auto& r) { return r.key.type; }) == 1);

    files.held[{testres::kTxmt, "glass_txmt"}] = testres::material(
        "glass", "StandardMaterial",
        {{"stdMatDiffCoef", "0.2,0.4,0.4"}, {"stdMatAlphaBlendMode", "blend"}, {"stdMatUntexturedDiffAlpha", "0.5"}, {"stdMatAlphaMultiplier", "0.8"}});
    files.held[{testres::kTxmt, "pane_txmt"}] = testres::material("pane", "PhongAlpha", {{"stdMatDiffCoef", "0.2,0.4,0.4,0.25"}});
    const auto glass = gather("glass"), pane = gather("pane");
    CHECK(glass && pane);
    if (glass && pane) {
        const auto clear = ts2::scenegraph::parseMaterial(glass->states[0].txmt), old = ts2::scenegraph::parseMaterial(pane->states[0].txmt);
        CHECK(clear.properties.at("stdMatAlphaMultiplier") == "0.4" && clear.properties.at("stdMatUntexturedDiffAlpha") == "1");
        CHECK(clear.properties.at("stdMatAlphaBlendMode") == "blend" && clear.properties.at("stdMatBaseTextureEnabled") == "true");
        CHECK(old.type == "PhongTextureAlpha" && old.properties.at("stdMatDiffCoef") == "0.4,0.4,0.4,0.25");
    }
}

void aMissingRecolourShowsTheUsualColour() {
    const auto root = testres::gameFolder("neots2-recolour-missing-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto& scene = builder.scene();
        const auto shown = [&](const char* material) {
            const int mesh = builder.model("square", {{material, "square"}});
            CHECK(mesh >= 0 && scene.meshes[static_cast<std::size_t>(mesh)].primitives.size() == 1);
            const int m = mesh < 0 ? -1 : scene.meshes[static_cast<std::size_t>(mesh)].primitives[0].material;
            return m < 0 ? std::string() : scene.materials[static_cast<std::size_t>(m)].name;
        };
        CHECK(shown("##0x1C050000!square-00000000_square_recolour") == "square_material");
        CHECK(shown("##0x6ABC!picture").empty());
    }
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

void openAssetsTakeARecolour() {
    const TestFolder folder;
    const texture::Levels levels = noisyTexture(8, kDxt5);
    const RecolourSubset subset{"stool_cres", "wood", 42, {look("m", "", 0, -1, levels)}, {}};
    const fs::path file = ts2::content::writeRecolourPackage(folder.path, "stool", ts2::content::makeRecolourPackage(std::span(&subset, 1), "0a1b2c3e", kFirst));
    const auto root = testres::gameFolder("neots2-recolour-open-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        const std::string name = "##0x1C050000!stool-0a1b2c3e_wood_recolour";
        CHECK(!assets.byName(testres::kTxmt, name + "_txmt"));
        assets.takeRecolourPackage(file);
        assets.takeRecolourPackage(file);
        CHECK(assets.byName(testres::kTxmt, name + "_txmt").has_value());
        const auto shown = assets.texture(name);
        CHECK(shown && shown->width == 8 && shown->rgba == texture::levelPixels(levels, 0));
    }
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

Bytes steel(const std::string& coef, const std::string& mirror) {
    return testres::material("steel", "StandardMaterial",
                             {{"stdMatBaseTextureName", "steel-clean"}, {"stdMatEnvCubeCoef", mirror}, {"stdMatEnvCubeMode", "reflection"},
                              {"stdMatEnvCubeTextureName", "reflectionsilver-envcube"}, {"stdMatSpecCoef", coef}, {"stdMatSpecPower", "20"}},
                             {"reflectionsilver-envcube", "steel-clean"});
}

bool about(float a, float b) { return std::abs(a - b) < 0.01f; }

void aShineIsReadBack() {
    const Bytes plain = testres::material("cloth", "StandardMaterial", {{"stdMatBaseTextureName", "cloth"}, {"stdMatSpecCoef", "0,0,0"}}, {"cloth"});
    for (const Bytes& from : {plain, steel("0.5,0.5,0.5", "0.2,0.2,0.2")}) {
        for (const float gloss : {0.0f, 0.1f, 0.5f, 1.0f}) {
            for (const float mirror : {0.0f, 0.1f, 0.5f, 1.0f}) {
                const auto back = shineOf(withShine(from, {gloss, mirror}));
                CHECK(back && about(back->gloss, gloss) && about(back->mirror, mirror));
            }
        }
    }
    CHECK(shineOf(plain) == Shine{});
    for (const char* coef : {"0.45,0.45,0.45", "0.45, 0.45, 0.45"}) {
        const auto own = shineOf(steel(coef, "0.65,0.65,0.65"));
        CHECK(own && about(own->gloss, 0.5f) && own->mirror == 1);
    }
    CHECK(shineName({}) == "Matte" && shineName({0.5f, 0}) == "Glossy" && shineName({0, 0.2f}) == "Glossy" && shineName({0, 1}) == "Metallic");
}

void aShineChangesWhatTheGameReads() {
    using ts2::scene::envCubeSettings, ts2::scene::specularSettings;
    const auto read = [](const ShineChange& change) { return ts2::scenegraph::parseMaterial(withShine(steel("0.5,0.5,0.5", "0.2,0.2,0.2"), change)); };
    const auto matte = read({0.0f, 0.0f}), glossy = read({0.4f, 0.0f}), glass = read({1.0f, std::nullopt}), metal = read({std::nullopt, 1.0f});
    CHECK(!specularSettings(matte) && !envCubeSettings(matte));
    CHECK(specularSettings(glossy) && !envCubeSettings(glossy));
    const auto own = specularSettings(ts2::scenegraph::parseMaterial(steel("0.5,0.5,0.5", "0,0,0")));
    const auto soft = specularSettings(glossy), sharp = specularSettings(glass), kept = specularSettings(metal);
    const auto keptMirror = envCubeSettings(glass), mirror = envCubeSettings(metal);
    CHECK(soft && sharp && sharp->power > soft->power && keptMirror && keptMirror->coef[1] == 0.2f);
    CHECK(own && kept && kept->power == own->power && kept->coef == own->coef);
    CHECK(mirror && mirror->texture == "reflectionsilver-envcube" && mirror->coef[1] == 0.65f);

    const auto again = envCubeSettings(ts2::scenegraph::parseMaterial(withShine(withShine(steel("0,0,0", "1,1,1"), {0.0f, 0.0f}), {1.0f, 1.0f})));
    CHECK(again && again->texture == "reflectionkitchenhighcontrast-envcube");
    const auto resource = ts2::rcol::read(withShine(testres::material("cloth", "StandardMaterial", {{"stdMatBaseTextureName", "cloth"}}, {"cloth"}), {1.0f, 1.0f}));
    const auto& made = std::get<ts2::rcol::Material>(resource.blocks[0]);
    CHECK(std::ranges::is_sorted(made.properties, {}, [](const auto& p) { return p.first; }));
    CHECK(made.textures == std::vector<std::string>({"cloth", "reflectionkitchenhighcontrast-envcube"}));
}

void aNameListedTwiceTakesTheShine() {
    const Bytes twice = testres::material("twice", "StandardMaterial", {{"stdMatSpecCoef", "0,0,0"}, {"stdMatSpecCoef", "0.45,0.45,0.45"}, {"stdMatSpecPower", "20"}});
    CHECK(about(shineOf(twice).value_or(Shine{}).gloss, 0.5f));
    CHECK(!ts2::scene::specularSettings(ts2::scenegraph::parseMaterial(withShine(twice, {0.0f, std::nullopt}))));
}

void customTexturesAreKnown() {
    RecolourState look;
    for (const char* name : {"##0x1C050000!stool-red", "##0x1c050000!stool-red"}) {
        look.textureName = name;
        CHECK(ts2::content::hasCustomTexture(look));
    }
    for (const char* name : {"", "stool-red", "##0x1C0532FA!stool-red"}) {
        look.textureName = name;
        CHECK(!ts2::content::hasCustomTexture(look));
    }
}

void onlyStandardMaterialsTakeAShine() {
    const Bytes water = testres::material("water", "PoolWater", {{"stdMatSpecCoef", "1,1,1"}, {"stdMatSpecPower", "20"}}), broken{1, 2, 3};
    for (const Bytes& bytes : {water, broken, Bytes()}) {
        CHECK(!shineOf(bytes) && throws([&] { (void)withShine(bytes, {1.0f, 1.0f}); }));
    }
    const Bytes odd = testres::material("odd", "StandardMaterial", {{"stdMatSpecCoef", "nan,inf"}, {"stdMatSpecPower", "x"}});
    CHECK(shineOf(odd) == Shine{});
    for (const float place : {std::numeric_limits<float>::quiet_NaN(), -5.0f}) {
        CHECK(shineOf(withShine(odd, {place, place})) == Shine{});
    }
    CHECK(shineOf(withShine(odd, {9.0f, 9.0f})) == (Shine{1, 1}));
}

} // namespace

std::vector<Test> recolourPackageTests() {
    return {
        {"textures are written as read", texturesAreWrittenAsRead},
        {"a texture's large levels are followed", largeLevelsAreFollowed},
        {"broken textures are refused", brokenTexturesAreRefused},
        {"only changed DXT blocks are compressed again", onlyChangedBlocksAreCompressedAgain},
        {"changed alpha is stored", changedAlphaIsStored},
        {"clear DXT1 pixels stay clear", clearPixelsStayClear},
        {"new colours reach every level of a texture", newColoursReachEveryLevel},
        {"recolour files are named plainly", filesAreNamedPlainly},
        {"long items get short recolour names", longItemsGetShortNames},
        {"a plain recolour is written", aPlainRecolourIsWritten},
        {"a recolour's fields follow the game's order", theFieldsFollowTheGamesOrder},
        {"a lamp's recolour takes its looks and its frame", aLampTakesItsLooksAndItsFrame},
        {"a subset's other designs come from the catalog", otherDesignsComeFromTheCatalog},
        {"looks a colour lacks come from the object", missingLooksComeFromTheObject},
        {"recolour rows match in any letter case", recolourRowsMatchInAnyLetterCase},
        {"a material's tint goes into the pixels", aTintGoesIntoThePixels},
        {"only drawn textures take colours", onlyDrawnTexturesTakeColours},
        {"a part two subsets share is written once", aSharedPartIsWrittenOnce},
        {"looks share a texture only while it is the same", looksShareATextureOnlyWhileItIsTheSame},
        {"broken recolours are refused", brokenRecoloursAreRefused},
        {"an existing recolour file is kept", anExistingFileIsKept},
        {"a written recolour stays until deleted", aWrittenRecolourStaysUntilDeleted},
        {"unsaved recolours share a file", unsavedRecoloursShareAFile},
        {"unsaved recolours in one file are told apart", unsavedRecoloursInOneFileAreToldApart},
        {"a recolour is changed in its file", aRecolourIsChangedInItsFile},
        {"plain colours get a texture", plainColoursGetATexture},
        {"a missing recolour shows the usual colour", aMissingRecolourShowsTheUsualColour},
        {"open assets take a written recolour", openAssetsTakeARecolour},
        {"a material's shine is read back", aShineIsReadBack},
        {"a shine changes what the game reads", aShineChangesWhatTheGameReads},
        {"a setting listed twice takes the shine", aNameListedTwiceTakesTheShine},
        {"custom textures are known by their name", customTexturesAreKnown},
        {"only standard materials take a shine", onlyStandardMaterialsTakeAShine},
    };
}
