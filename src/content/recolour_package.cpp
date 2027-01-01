#include "content/recolour_package.hpp"

#include "content/recolour_name.hpp"
#include "formats/hash.hpp"
#include "formats/long_path.hpp"
#include "formats/propset.hpp"
#include "formats/rcol.hpp"
#include "formats/scenegraph.hpp"
#include "parse_float.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kMaterialOverride = 0x4C697E5A, kMaterial = 0x49596978, kTexture = 0x1C4A276C, kLargeLevel = 0xED534136;
constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
// Custom materials and textures lie in this group, and are named with it.
constexpr std::uint32_t kCustomGroup = 0x1C050000;
constexpr std::string_view kCustomPrefix = "##0x1C050000!";
constexpr std::string_view kModelEnding = "_cres";
constexpr const char* kBaseTexture = "stdMatBaseTextureName";
constexpr const char* kDiffuse = "stdMatDiffCoef";
constexpr std::uint32_t kLit = 1, kDirty = 2;
constexpr std::size_t kMostSubsets = 8, kMostLinked = 16, kMostNameLength = 64;
constexpr std::size_t kMostTextureBytes = std::size_t{128} << 20;  // of one subset's looks, against broken files

// In the order the game looks for them.
constexpr std::array<std::string_view, 4> kEndings{"_dirty", "_clean", "_lit", "_unlit"};

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string endingOf(std::string_view material) {
    const std::string name = lower(material);
    const auto found = std::find_if(kEndings.begin(), kEndings.end(), [&](std::string_view e) { return name.find(e) != std::string::npos; });
    return found != kEndings.end() ? std::string(*found) : std::string();
}

std::uint32_t flagsOf(std::string_view ending) {
    return ending == "_lit" ? kLit : ending == "_dirty" ? kDirty : 0;
}

std::string_view bareName(std::string_view name) {
    const std::size_t mark = name.find('!');
    return name.starts_with('#') && mark != std::string_view::npos ? name.substr(mark + 1) : name;
}

bool sameName(std::string_view a, std::string_view b) {
    return lower(bareName(a)) == lower(bareName(b));
}

// The game splits a material's name at "_".
std::string piece(std::string_view name) {
    std::string out = lower(bareName(name).substr(0, kMostNameLength));
    std::replace_if(out.begin(), out.end(), [](unsigned char c) { return c >= 0x80 || (std::isalnum(c) == 0 && c != '-'); }, '-');
    return out;
}

std::string modelPiece(std::string_view model) {
    std::string bare = lower(bareName(model));
    if (bare.ends_with(kModelEnding)) {
        bare.resize(bare.size() - kModelEnding.size());
    }
    return piece(bare);
}

bool sameTexture(const RecolourState& a, const RecolourState& b) {
    return sameName(a.textureName, b.textureName) && a.texture == b.texture;
}

rcol::Resource readMaterialResource(std::span<const std::uint8_t> txmt) {
    rcol::Resource resource = rcol::read(txmt);
    if (resource.blocks.size() != 1 || !std::holds_alternative<rcol::Material>(resource.blocks[0])) {
        throw std::runtime_error("a recolour's material isn't one material");
    }
    return resource;
}

rcol::Material& materialOf(rcol::Resource& resource) {
    return std::get<rcol::Material>(resource.blocks[0]);
}

std::string* property(rcol::Material& material, std::string_view name) {
    const auto found = std::find_if(material.properties.begin(), material.properties.end(), [&](const auto& p) { return p.first == name; });
    return found != material.properties.end() ? &found->second : nullptr;
}

class PackageMaker {
public:
    PackageMaker(std::string_view token, std::uint32_t firstInstance, bool unsaved, std::string_view textureEnding)
        : token_(lower(token)), textureEnding_(textureEnding), nextOverride_(firstInstance), overrideType_(unsaved ? kUnsavedMaterial : kMaterialOverride) {}

    void add(const RecolourSubset& subset) {
        if (subset.states.empty()) {
            throw std::runtime_error("a recolour has no look to write");
        }
        const std::string family = familyOf(subset);
        for (const RecolourState& state : subset.states) {
            const std::string name = named(subset, piece(subset.subset), state);
            addMaterial(name, state);
            addOverride(subset, state, name, family);
        }
    }

    void addLinked(const RecolourSubset& subset) {
        for (const RecolourSubset::Linked& linked : subset.linked) {
            if (linked.states.size() != subset.states.size()) {
                throw std::runtime_error("a linked part lacks a look");
            }
            for (std::size_t i = 0; i < subset.states.size(); ++i) {
                // The game puts the linked group's own name in place of the subset's.
                const std::string name = named(subset, lower(linked.subset), subset.states[i]);
                if (!materials_.contains(name)) {
                    addMaterial(name, linked.states[i]);
                }
            }
        }
    }

    dbpf::PackageImage take() {
        for (std::size_t i = 0; i < image_.resources.size(); ++i) {
            image_.dataOrder.push_back(i);
        }
        image_.directoryIndexPosition = image_.resources.size();
        image_.directoryDataPosition = image_.dataOrder.size();
        return std::move(image_);
    }

private:
    std::string named(const RecolourSubset& subset, const std::string& group, const RecolourState& state) const {
        return modelPiece(subset.model) + "-" + token_ + "_" + group + "_recolour" + state.ending;
    }

    // All materials of one family are one choice in the Design tool, so each subset needs its own.
    std::string familyOf(const RecolourSubset& subset) const {
        const std::string name = token_ + lower(subset.model) + "/" + lower(subset.subset);
        const std::uint32_t a = hash::crc32(name), b = hash::crc32(name + "/2"), c = hash::crc32(name + "/3");
        return std::format("{}-{:04x}-4{:03x}-{:04x}-{:08x}{:04x}", token_, a >> 16, a & 0xFFF, 0x8000 | (b & 0x3FFF), c, b >> 16);
    }

    void addScenegraph(std::uint32_t type, const std::string& name, std::span<const std::uint8_t> bytes) {
        const hash::ScenegraphKey key = hash::scenegraphKey(name);
        image_.resources.push_back(dbpf::storeResource({type, kCustomGroup, key.instance, key.instanceHigh}, bytes));
    }

    std::string addTexture(const std::string& name, const RecolourState& state) {
        for (const auto& [had, written] : textures_) {
            if (sameTexture(*had, state)) {
                return written;
            }
        }
        addScenegraph(kTexture, name + "_txtr", texture::write(name + "_txtr", state.texture));
        textures_.emplace_back(&state, name);
        return name;
    }

    void addMaterial(const std::string& name, const RecolourState& state) {
        rcol::Resource resource = readMaterialResource(state.txmt);
        rcol::Material& material = materialOf(resource);
        material.name.name = name + "_txmt";
        material.description = name;
        if (!state.texture.levels.empty()) {
            std::string* base = property(material, kBaseTexture);
            if (base == nullptr) {
                throw std::runtime_error("a recolour's material has no texture to change");
            }
            const std::string old = *base, now = std::string(kCustomPrefix) + addTexture(name + textureEnding_ + state.origin, state);
            std::replace_if(material.textures.begin(), material.textures.end(), [&](const std::string& t) { return sameName(t, old); }, now);
            *base = now;
        }
        addScenegraph(kMaterial, name + "_txmt", rcol::write(resource));
        materials_.insert(name);
    }

    void addOverride(const RecolourSubset& subset, const RecolourState& state, const std::string& name, const std::string& family) {
        const auto text = [](const char* key, std::string value) { return propset::Property{propset::kStringType, key, 0, std::move(value), {}}; };
        const auto number = [](const char* key, std::uint32_t value) { return propset::Property{propset::kUintType, key, value, {}, {}}; };
        const auto bytes = propset::writeBinary({
            text("creator", "00000000-0000-0000-0000-000000000000"),
            {propset::kBoolType, "defaultMaterial", 0, {}, {}},
            text("family", family),
            number("flags", 0),
            number("materialStateFlags", state.stateFlags),
            text("modelName", subset.model),
            text("name", std::string(kCustomPrefix) + name),
            number("objectGUID", subset.guid),
            {propset::kIntType, "objectStateIndex", static_cast<std::uint32_t>(state.stateIndex), {}, {}},
            text("subsetName", subset.subset),
            text("type", "modelMaterial"),
        });
        image_.resources.push_back(dbpf::storeResource({overrideType_, kOwnGroup, nextOverride_++, 0}, bytes));
    }

    std::string token_, textureEnding_;
    dbpf::PackageImage image_;
    std::uint32_t nextOverride_, overrideType_;
    std::vector<std::pair<const RecolourState*, std::string>> textures_;
    std::set<std::string> materials_;
};

bool isToken(std::string_view token) {
    return token.size() == 8 && std::all_of(token.begin(), token.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
}

std::optional<std::array<float, 3>> colourOf(std::string_view text) {
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        std::size_t length = 0;
        const auto value = parseLeadingFloat(text, &length);
        if (!value || !std::isfinite(*value) || *value < 0 || (i + 1 < out.size() && (length >= text.size() || text[length] != ','))) {
            return std::nullopt;
        }
        out[i] = *value;
        text.remove_prefix(std::min(length + 1, text.size()));
    }
    return out;
}

bool moveTintToTexture(rcol::Material& material, texture::Levels& texture) {
    std::string* diffuse = property(material, kDiffuse);
    const auto tint = diffuse != nullptr ? colourOf(*diffuse) : std::nullopt;
    if (!tint) {
        return false;
    }
    const float most = std::max({(*tint)[0], (*tint)[1], (*tint)[2]});
    if ((*tint)[0] == (*tint)[1] && (*tint)[1] == (*tint)[2]) {
        return false;
    }
    std::vector<std::uint8_t> pixels = texture::levelPixels(texture, 0);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if (i % 4 != 3) {
            pixels[i] = static_cast<std::uint8_t>(std::lround(pixels[i] * (*tint)[i % 4] / most));
        }
    }
    texture::replaceColours(texture, pixels);
    // An old material type's fourth number is how see-through it is.
    std::size_t end = 0;
    for (int comma = 0; comma < 3 && end != std::string::npos; ++comma) {
        end = diffuse->find(',', comma == 0 ? 0 : end + 1);
    }
    const std::string alpha = end != std::string::npos ? diffuse->substr(end) : std::string();
    *diffuse = std::format("{0:.6g},{0:.6g},{0:.6g}", most) + alpha;
    return true;
}

void setProperty(rcol::Material& material, const char* name, const std::string& value) {
    if (std::string* had = property(material, name)) {
        *had = value;
    } else {
        material.properties.emplace_back(name, value);
    }
}

// Only a material without a texture, such as window glass, takes its alpha from stdMatUntexturedDiffAlpha.
void keepUntexturedAlpha(rcol::Material& material) {
    std::string* own = property(material, "stdMatUntexturedDiffAlpha");
    const auto alpha = own != nullptr ? parseLeadingFloat(*own) : std::nullopt;
    if (!alpha || !std::isfinite(*alpha)) {
        return;
    }
    const std::string* scale = property(material, "stdMatAlphaMultiplier");
    const auto before = scale != nullptr ? parseLeadingFloat(*scale) : std::nullopt;
    setProperty(material, "stdMatAlphaMultiplier", std::format("{:.6g}", *alpha * before.value_or(1.0f)));
    setProperty(material, "stdMatUntexturedDiffAlpha", "1");
}

std::optional<std::vector<std::uint8_t>> textureBytes(const ResourceSource& source, const std::string& name) {
    if (auto found = source(kTexture, name + "_txtr")) {
        return found;
    }
    // As the game does, a texture its own group lacks is looked up without it.
    const std::string bare(bareName(name));
    return bare != name ? source(kTexture, bare + "_txtr") : std::nullopt;
}

bool givePlainTexture(rcol::Material& material, RecolourState& state) {
    constexpr std::uint32_t kRaw = 1, kSide = 8;
    static constexpr std::pair<std::string_view, std::string_view> kTypes[] = {
        {"StandardMaterial", "StandardMaterial"}, {"Phong", "PhongTexture"}, {"PhongAlpha", "PhongTextureAlpha"}};
    const auto type = std::ranges::find(kTypes, material.type, [](const auto& t) { return t.first; });
    const std::string* diffuse = property(material, kDiffuse);
    if (type == std::end(kTypes) || diffuse == nullptr || !colourOf(*diffuse)) {
        return false;
    }
    material.type = type->second;
    state.textureName = piece(state.material) + "-plain";
    setProperty(material, kBaseTexture, state.textureName);
    setProperty(material, "stdMatBaseTextureEnabled", "true");
    keepUntexturedAlpha(material);
    material.textures.push_back(state.textureName);
    state.texture = {.width = kSide, .height = kSide, .format = kRaw};
    for (std::size_t side = kSide; side > 0; side /= 2) {
        state.texture.levels.emplace_back(side * side * 4, std::uint8_t{255});
    }
    (void)moveTintToTexture(material, state.texture);
    state.tinted = true;
    return true;
}

std::size_t bytesOf(const texture::Levels& levels) {
    std::size_t bytes = 0;
    for (const auto& level : levels.levels) {
        bytes += level.size();
    }
    return bytes;
}

std::optional<RecolourState> readLook(const ResourceSource& source, const std::string& name, std::size_t& room) {
    RecolourState out;
    out.material = name;
    try {
        const auto txmt = source(kMaterial, name + "_txmt");
        if (!txmt) {
            return std::nullopt;
        }
        rcol::Resource resource = readMaterialResource(*txmt);
        out.txmt = *txmt;
        rcol::Material& material = materialOf(resource);
        const std::string *base = property(material, kBaseTexture), *enabled = property(material, "stdMatBaseTextureEnabled");
        const bool drawn = scenegraph::drawsBaseTexture(material.type, enabled != nullptr ? *enabled : std::string());
        const auto bytes = drawn && base != nullptr && !base->empty() ? textureBytes(source, *base) : std::nullopt;
        if (!bytes) {
            if (!drawn && givePlainTexture(material, out)) {
                out.txmt = rcol::write(resource);
            }
            return out;
        }
        texture::Levels levels = texture::readLevels(*bytes, [&](const std::string& large) { return source(kLargeLevel, large); });
        const std::size_t size = bytesOf(levels);
        if (!texture::storesColours(levels.format) || size > room) {
            return out;
        }
        out.tinted = moveTintToTexture(material, levels);
        out.txmt = rcol::write(resource);
        out.textureName = *base;
        out.texture = std::move(levels);
        room -= size;
    } catch (const std::exception&) {
        if (out.txmt.empty()) {
            return std::nullopt;
        }
    }
    return out;
}

const RecolourMaterial* wornMaterial(const RecolourCatalog& catalog, const WornSubset& worn) {
    if (const RecolourMaterial* found = catalog.find(worn.model, worn.subset, worn.material); found != nullptr || worn.guid == 0) {
        return found;
    }
    for (const RecolourMaterial* m : catalog.materialsOf(worn.guid)) {
        if (lower(m->subset) == lower(worn.subset) && lower(m->name) == lower(worn.material)) {
            return m;
        }
    }
    return nullptr;
}

std::string withModelEnding(const std::string& model) {
    return lower(model).ends_with(kModelEnding) ? model : model + std::string(kModelEnding);
}

struct Look {
    std::string material, ending;
    std::uint32_t flags = 0;
    std::string instead;
};

std::vector<Look> wornLooks(const RecolourCatalog& catalog, const RecolourMaterial* picked, const WornSubset& worn) {
    std::vector<Look> looks;
    if (picked == nullptr) {
        const std::string ending = endingOf(worn.material);
        looks.push_back({worn.material, ending, flagsOf(ending), {}});
        return looks;
    }
    for (const RecolourMaterial* m : catalog.family(picked->model, picked->family)) {
        const std::string ending = endingOf(m->name);
        if (lower(m->subset) == lower(picked->subset) &&
            std::none_of(looks.begin(), looks.end(), [&](const Look& had) { return had.ending == ending; })) {
            looks.push_back({m->name, ending, m->stateFlags, {}});
        }
    }
    return looks;
}

std::string withGroup(const std::string& name, const std::string& group, const std::string& now) {
    const std::string part = "_" + lower(group) + "_";
    const std::size_t at = lower(name).find(part);
    return at != std::string::npos ? name.substr(0, at + 1) + now + name.substr(at + part.size() - 1) : std::string();
}

std::string withEnding(const std::string& name, const std::string& ending) {
    const std::string had = endingOf(name);
    if (had.empty() || ending.empty()) {
        return name;
    }
    std::string out = name;
    return out.replace(lower(name).find(had), had.size(), ending);
}

// A colour without an ending takes that of the usual row, or the game might put it in the row of the dirty
// or lit look.
void addRowLooks(std::vector<Look>& looks, const WornSubset& worn, const std::string& model, const std::string& subset, const RowFinder& rowOf) {
    for (const char* ending : {"_clean", "_unlit", "_dirty", "_lit"}) {
        const auto row = rowOf(worn.rows, model, subset, ending);
        if (!row || *row >= worn.rows.size() || endingOf(worn.rows[*row]) != ending ||
            std::any_of(looks.begin(), looks.end(), [&](const Look& had) { return had.ending == ending; })) {
            continue;
        }
        const auto plain = std::find_if(looks.begin(), looks.end(), [](const Look& had) { return had.ending.empty(); });
        if (flagsOf(ending) == 0 && plain != looks.end()) {
            plain->ending = ending;
        } else {
            looks.push_back({withEnding(looks.front().material, ending), ending, flagsOf(ending), worn.rows[*row]});
        }
    }
    std::stable_sort(looks.begin(), looks.end(), [](const Look& a, const Look& b) { return a.flags < b.flags; });
}

void addLinked(RecolourSubset& out, const WornSubset& worn, const ResourceSource& source, std::size_t& room) {
    for (const WornSubset::Follower& follower : worn.followers) {
        if (out.linked.size() == kMostLinked) {
            return;
        }
        const auto same = [&](const std::string& subset) { return lower(subset) == lower(follower.subset); };
        if (same(out.subset) || std::any_of(out.linked.begin(), out.linked.end(), [&](const auto& had) { return same(had.subset); })) {
            continue;
        }
        RecolourSubset::Linked linked{follower.subset, {}};
        for (const RecolourState& state : out.states) {
            std::optional<RecolourState> look;
            for (const std::string& name : {withGroup(state.material, out.subset, follower.subset), withEnding(follower.material, state.ending), follower.material}) {
                if (!look && !name.empty()) {
                    look = readLook(source, name, room);
                }
            }
            if (!look) {
                break;
            }
            look->ending = state.ending;
            look->stateFlags = state.stateFlags;
            linked.states.push_back(std::move(*look));
        }
        if (linked.states.size() == out.states.size()) {
            out.linked.push_back(std::move(linked));
        }
    }
}

} // namespace

bool hasCustomTexture(const RecolourState& look) { return lower(look.textureName).starts_with(lower(kCustomPrefix)); }

std::optional<RecolourSubset> gatherRecolourSubset(const RecolourCatalog& catalog, const WornSubset& worn, const ResourceSource& source,
                                                   const RowFinder& rowOf) {
    const RecolourMaterial* picked = wornMaterial(catalog, worn);
    RecolourSubset out;
    out.model = picked != nullptr ? picked->model : withModelEnding(worn.model);
    out.subset = picked != nullptr ? picked->subset : worn.subset;
    out.guid = worn.guid;
    out.unsaved = picked != nullptr && picked->unsaved;
    // Lower case, as in nearly all the game's materials, unless the only row that fits names the model in its own spelling.
    if (picked == nullptr && (rowOf(worn.rows, lower(out.model), lower(out.subset), {}) || !rowOf(worn.rows, out.model, out.subset, {}))) {
        out.model = lower(out.model);
        out.subset = lower(out.subset);
    }
    std::vector<Look> looks = wornLooks(catalog, picked, worn);
    addRowLooks(looks, worn, out.model, out.subset, rowOf);
    std::size_t room = kMostTextureBytes;
    for (const Look& look : looks) {
        auto state = readLook(source, look.material, room);
        if (!look.instead.empty() && (!state || endingOf(state->material) != look.ending)) {
            state = readLook(source, look.instead, room);
        }
        if (out.states.empty() && (!state || state->texture.levels.empty())) {
            return std::nullopt;
        }
        if (!state) {
            continue;
        }
        const auto row = rowOf(worn.rows, out.model, out.subset, look.ending);
        state->ending = look.ending;
        state->stateFlags = look.flags;
        state->stateIndex = row ? static_cast<int>(*row) : -1;
        out.states.push_back(std::move(*state));
    }
    if (out.states.empty()) {
        return std::nullopt;
    }
    // The Design tool shows a colour by its usual look, so the first one counts as that even when its name says lit.
    out.states.front().stateFlags = 0;
    addLinked(out, worn, source, room);
    return out;
}

std::uint32_t designNumber(std::string_view material) { return hash::crc32(lower(bareName(material))); }

std::string originMark(const RecolourOrigin& origin) {
    std::string mark = std::format("-f{:08x}-", origin.design);
    for (const std::size_t count : origin.colours) {
        mark += static_cast<char>('0' + std::clamp<std::size_t>(count, 1, 9));
    }
    return mark;
}

std::optional<RecolourOrigin> originOf(std::string_view texture) {
    constexpr std::size_t kDesign = 8, kStart = 2;
    const std::size_t dash = texture.rfind('-');
    if (dash == std::string_view::npos || dash < kDesign + kStart || dash + 1 == texture.size()) {
        return std::nullopt;
    }
    const std::string_view design = texture.substr(dash - kDesign, kDesign), counts = texture.substr(dash + 1);
    if (lower(texture.substr(dash - kDesign - kStart, kStart)) != "-f" || !isToken(design) ||
        !std::ranges::all_of(counts, [](char c) { return c >= '1' && c <= '9'; })) {
        return std::nullopt;
    }
    RecolourOrigin out;
    (void)std::from_chars(design.data(), design.data() + design.size(), out.design, 16);
    for (const char c : counts) {
        out.colours.push_back(static_cast<std::size_t>(c - '0'));
    }
    return out;
}

std::vector<OtherDesign> otherDesigns(const RecolourCatalog& catalog, const WornSubset& worn, const RecolourState& usual, const ResourceSource& source) {
    constexpr std::size_t kMostDesigns = 6, kMostRead = 12;
    const RecolourMaterial* picked = wornMaterial(catalog, worn);
    std::vector<const RecolourMaterial*> materials = catalog.materials(picked != nullptr ? picked->model : worn.model);
    std::set<std::string> names{lower(usual.material)};
    std::erase_if(materials, [&](const RecolourMaterial* m) {
        return lower(m->subset) != lower(worn.subset) || m->stateFlags != 0 || flagsOf(endingOf(m->name)) != 0 || !names.insert(lower(m->name)).second ||
               !recolourToken(m->name).empty();
    });
    std::ranges::stable_partition(materials, [](const RecolourMaterial* m) { return m->custom.empty(); });
    if (const auto origin = originOf(usual.textureName)) {
        std::ranges::stable_partition(materials, [&](const RecolourMaterial* m) { return designNumber(m->name) == origin->design; });
    }
    materials.resize(std::min(materials.size(), kMostRead));
    std::vector<OtherDesign> out;
    std::size_t room = kMostTextureBytes;
    for (const RecolourMaterial* m : materials) {
        auto look = readLook(source, m->name, room);
        if (look && !look->texture.levels.empty() && look->texture.width == usual.texture.width && look->texture.height == usual.texture.height &&
            look->texture != usual.texture && std::ranges::find(out, look->texture, &OtherDesign::texture) == out.end()) {
            out.push_back({m->name, std::move(look->texture)});
        }
        if (out.size() == kMostDesigns) {
            break;
        }
    }
    return out;
}

dbpf::PackageImage makeRecolourPackage(std::span<const RecolourSubset> subsets, std::string_view token, std::uint32_t firstInstance,
                                       bool unsaved, std::string_view textureEnding) {
    if (subsets.empty() || subsets.size() > kMostSubsets || !isToken(token)) {
        throw std::runtime_error("there is no recolour to write");
    }
    PackageMaker maker(token, firstInstance, unsaved, textureEnding);
    for (const RecolourSubset& subset : subsets) {
        maker.add(subset);
    }
    for (const RecolourSubset& subset : subsets) {
        maker.addLinked(subset);
    }
    return maker.take();
}

std::uint32_t recolourInstanceNow() {
    using namespace std::chrono;
    constexpr std::uint32_t kFirst = 0x10000000, kMost = 0x60000000;
    const auto since = duration_cast<seconds>(system_clock::now() - sys_days{year{2020} / 1 / 1}).count();
    return kFirst + static_cast<std::uint32_t>(std::clamp<long long>(since, 0, kMost));
}

namespace {

// Windows doesn't put a file in the place of one that is open, but lets that one move away first.
bool putInPlace(const fs::path& written, const fs::path& target) {
    std::error_code error;
    fs::rename(written, target, error);
    if (!error) {
        return true;
    }
    fs::path old = target;
    old += ".old";
    fs::remove(old, error);
    fs::rename(target, old, error);
    if (error) {
        return false;
    }
    fs::rename(written, target, error);
    std::error_code ignored;
    if (error) {
        fs::rename(old, target, ignored);
        return false;
    }
    fs::remove(old, ignored);
    return true;
}

std::vector<std::uint8_t> readWhole(const fs::path& target) {
    constexpr std::uintmax_t kMostBytes = std::uintmax_t{1} << 30;
    std::error_code error;
    const auto size = fs::file_size(target, error);
    if (error || size > kMostBytes) {
        throw std::runtime_error("the recolours in a file can't be read");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream in(target, std::ios::binary);
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!in) {
        throw std::runtime_error("the recolours in a file can't be read");
    }
    return bytes;
}

void writeOver(const fs::path& target, dbpf::PackageImage& image) {
    // The directory goes last, so that the resources keep the places readers of the old file know.
    image.directoryIndexPosition = image.resources.size();
    image.directoryDataPosition = image.dataOrder.size();
    const std::vector<std::uint8_t> bytes = dbpf::writeImage(image);
    dbpf::verifyImage(bytes, image);
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    fs::path written = target;
    written += ".new";
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out || !putInPlace(written, target)) {
        fs::remove(written, error);
        throw std::runtime_error("the recolours in a file can't be written");
    }
}

using Keys = std::unordered_set<dbpf::ResourceKey, dbpf::ResourceKeyHash>;

struct MaterialsInFile {
    std::map<std::string, std::vector<dbpf::ResourceKey>> overrides;  // by family
    std::unordered_map<dbpf::ResourceKey, Keys, dbpf::ResourceKeyHash> textures;  // of each material
};

MaterialsInFile materialsIn(std::span<const std::uint8_t> bytes) {
    constexpr std::size_t kMostBytes = 1 << 20;
    MaterialsInFile out;
    dbpf::Package package(bytes);
    for (const auto& entry : package.entries()) {
        if ((entry.key.type != kMaterialOverride && entry.key.type != kMaterial) || entry.size > kMostBytes) {
            continue;
        }
        const auto body = package.read(entry);
        if (entry.key.type == kMaterialOverride) {
            out.overrides[lower(propset::parse(body)["family"])].push_back(entry.key);
            continue;
        }
        rcol::Resource resource = readMaterialResource(body);
        rcol::Material& material = materialOf(resource);
        std::vector<std::string> names = material.textures;
        if (const std::string* base = property(material, kBaseTexture)) {
            names.push_back(*base);
        }
        auto& used = out.textures[entry.key];
        for (const std::string& name : names) {
            const hash::ScenegraphKey key = hash::scenegraphKey(std::string(bareName(name)) + "_txtr");
            used.insert({kTexture, kCustomGroup, key.instance, key.instanceHigh});
        }
    }
    return out;
}

} // namespace

std::string recolourToken(std::string_view material) {
    constexpr std::size_t kToken = 8;
    const std::string name = lower(material);
    const std::size_t end = name.rfind("_recolour"), group = end == std::string::npos || end == 0 ? end : name.rfind('_', end - 1);
    if (group == std::string::npos || group <= kToken || name[group - kToken - 1] != '-' || !name.starts_with(lower(kCustomPrefix))) {
        return {};
    }
    const std::string token = name.substr(group - kToken, kToken);
    return isToken(token) ? token : std::string();
}

fs::path recolourPlace(const RecolourChoice& choice) {
    return choice.unsaved ? choice.custom / recolourToken(choice.material) : choice.custom;
}

bool isUnsavedPlace(const fs::path& place) { return place.parent_path().filename() == kUnsavedRecoloursFile; }

void changeRecolourPackage(const fs::path& file, const dbpf::PackageImage& package) {
    const fs::path target = files::longPath(file);
    const auto bytes = readWhole(target), made = dbpf::writeImage(package);
    dbpf::PackageImage all = dbpf::readImage(bytes);
    const MaterialsInFile had = materialsIn(bytes), now = materialsIn(made);

    Keys gone, unused, used;
    std::vector<std::uint32_t> places;
    std::uint32_t next = 0;
    for (const auto& [family, keys] : had.overrides) {
        for (const auto& key : keys) {
            next = std::max(next, key.instance + 1);
            if (now.overrides.contains(family)) {
                gone.insert(key);
                places.push_back(key.instance);
            }
        }
    }
    for (const auto& [material, textures] : had.textures) {
        (now.textures.contains(material) ? unused : used).insert(textures.begin(), textures.end());
    }
    for (const auto& resource : package.resources) {
        if (resource.key.type != kMaterialOverride) {
            gone.insert(resource.key);
        }
    }
    std::ranges::copy_if(unused, std::inserter(gone, gone.end()), [&](const auto& key) { return !used.contains(key); });
    dbpf::removeResources(all, [&](const dbpf::ResourceKey& key) { return gone.contains(key); });

    std::ranges::sort(places);
    std::size_t placed = 0;
    for (auto resource : package.resources) {
        if (resource.key.type == kMaterialOverride) {
            resource.key.instance = placed < places.size() ? places[placed++] : next++;
        }
        all.dataOrder.push_back(all.resources.size());
        all.resources.push_back(std::move(resource));
    }
    writeOver(target, all);
}

std::uint32_t addUnsavedRecolour(const fs::path& file, dbpf::PackageImage package) {
    const fs::path target = files::longPath(file);
    const auto instances = [](const dbpf::PackageImage& image) {
        std::vector<std::uint32_t> out;
        for (const auto& resource : image.resources) {
            if (resource.key.type == kUnsavedMaterial) {
                out.push_back(resource.key.instance);
            }
        }
        return out;
    };
    const auto made = instances(package);
    if (made.empty()) {
        throw std::runtime_error("there is no unsaved recolour to add");
    }
    std::uint32_t first = std::ranges::min(made);
    dbpf::PackageImage all;
    std::error_code error;
    if (fs::exists(target, error)) {
        all = dbpf::readImage(readWhole(target));
        const auto had = instances(all);
        const std::uint32_t next = had.empty() ? 0 : std::ranges::max(had) + 1, later = next > first ? next - first : 0;
        first += later;
        for (auto& resource : package.resources) {
            resource.key.instance += resource.key.type == kUnsavedMaterial ? later : 0;
            all.dataOrder.push_back(all.resources.size());
            all.resources.push_back(std::move(resource));
        }
    } else if (error) {
        throw std::runtime_error("the unsaved recolours can't be read");
    } else {
        all = std::move(package);
    }
    writeOver(target, all);
    return first;
}

fs::path writeRecolourPackage(const fs::path& folder, const std::string& name, const dbpf::PackageImage& package) {
    constexpr int kMostSameNames = 999;
    if (name.empty() || recolourFileName(name) != name) {
        throw std::runtime_error("a recolour's file has no name");
    }
    const std::vector<std::uint8_t> bytes = dbpf::writeImage(package);
    dbpf::verifyImage(bytes, package);
    std::error_code error;
    fs::create_directories(files::longPath(folder), error);
    fs::path file = folder / (name + ".package");
    for (int n = 2; n <= kMostSameNames && fs::exists(files::longPath(file), error); ++n) {
        file = folder / std::format("{} {}.package", name, n);
    }
    fs::path beside = file;
    beside += ".new";
    const fs::path target = files::longPath(file), written = files::longPath(beside);
    if (fs::exists(target, error) || error) {
        throw std::runtime_error("a recolour's file is there already");
    }
    // Written beside the file first, so a full disk can't leave half of one.
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) {
        fs::rename(written, target, error);
    }
    if (!out || error) {
        std::error_code ignored;
        fs::remove(written, ignored);
        throw std::runtime_error("a recolour's file can't be written");
    }
    return file;
}

} // namespace ts2::content
