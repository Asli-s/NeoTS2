#include "scene/assets.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "content/install.hpp"
#include "content/material_scripts.hpp"
#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "scene/sky_looks.hpp"
#include "formats/dbpf.hpp"
#include "formats/texture_float.hpp"
#include "formats/hash.hpp"
#include "formats/namemap.hpp"
#include "formats/objd.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/scenegraph.hpp"
#include "formats/slot.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"
#include "scene/normal_map.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/outfit_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

namespace fs = std::filesystem;
namespace sg = ts2::scenegraph;

namespace ts2::scene {

namespace {
constexpr std::uint32_t kTxmt = 0x49596978;
constexpr std::uint32_t kTxtr = 0x1C4A276C;
constexpr std::uint32_t kCres = 0xE519C933, kShpe = 0xFC6EB1F7, kGmnd = 0x7BA3838C;
constexpr std::uint32_t kLifo = 0xED534136;
constexpr std::uint32_t kPatternProperties = 0xCCA8E925;
constexpr std::uint32_t kFenceProperties = 0x2CB230B8;
constexpr std::uint32_t kRoofProperties = 0xACA8EA06;
constexpr std::uint32_t kBoneNames = 0x90;  // an object's "Model - Bones" string table
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;  // a package's own resources

// `text` read as std::stoul reads it, or nothing where std::stoul would throw: no digits, or
// more than 32 bits. Names and properties come from game files, so a broken one must not throw.
std::optional<std::uint32_t> number(const std::string& text, int base) {
    try {
        const unsigned long long v = std::stoull(text, nullptr, base);
        if (v > 0xFFFFFFFFull) {
            return std::nullopt;
        }
        return static_cast<std::uint32_t>(v);
    } catch (const std::logic_error&) {
        return std::nullopt;
    }
}

std::uint64_t nextAssetsId() {
    static std::atomic<std::uint64_t> last = 0;
    return ++last;
}
} // namespace

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const content::ScriptMaterial* Assets::scriptMaterial(const std::string& name) const {
    const auto it = scriptMaterials_.find(lower(name));
    return it != scriptMaterials_.end() ? &it->second : nullptr;
}

Assets::Assets(const fs::path& install) : id_(nextAssetsId()), scripts_(content::loadBuildScripts(content::findProducts(install))) {
    const auto products = content::findProducts(install);
    skinCatalog_ = skinCatalogPackages(products);
    skinCatalogProducts_ = scene::skinCatalogProducts(products);
    catalogBins_ = catalogBinPackages(products);
    lighting_ = content::readLighting(products);
    products_ = products;
    scriptMaterials_ = content::scriptMaterials(products);
    if (const auto props = content::newestDataFile(products, "Res/Config/globalProps.xml")) {
        pagodaTuning_ = content::pagodaTuning(content::readPropsFile(*props));
    }
    if (const auto ini = content::newestDataFile(products, "Sys/Terrain.ini")) {
        // The shipped file is a few kilobytes. A larger one is not read.
        constexpr std::streamsize kMostIniBytes = 1 << 20;
        std::ifstream in(*ini, std::ios::binary);
        std::string text(static_cast<std::size_t>(kMostIniBytes), '\0');
        in.read(text.data(), kMostIniBytes);
        if (in.gcount() < kMostIniBytes) {
            text.resize(static_cast<std::size_t>(in.gcount()));
            waterAlphaCurve_ = terrainwater::readAlphaCurve(text);
            seabedRules_ = content::readSeabedRules(text);
            cliffRules_ = content::readCliffRules(text);
            paintBrushRules_ = content::readPaintBrushRules(text);
        }
    }
    for (const auto& product : products) {
        for (const auto& bundle : product.objectBundles) {
            readBundleMaterialNames(bundle);
        }
    }
    // First, so that the few resources they share with the object packages stay those packages'.
    for (const auto& overrides : content::overridePackages(products)) {
        if (objects_.addPackage(overrides)) {
            overridePackages_.insert(objects_.packageCount() - 1);
        }
    }
    // The game opens the models' folders after the catalog's, so an added package overrides the objects
    // packages but not the models'.
    content::addAddedPackages(models_, products);
    skinPackages_ = content::catalogPackages(products, "Skins");
    for (const auto& package : content::addedPackages(products)) {
        readMaterialNames(package);
    }
    for (const auto& objects : content::objectLoadOrder(products)) {
        objects_.addPackage(objects);
        const fs::path res = objects.parent_path().parent_path();
        // The base game keeps its models and animations in Res/Sims3D, the packs in Res/3D.
        std::vector<fs::path> packages;
        for (const char* folder : {"Sims3D", "3D"}) {
            std::error_code ec;
            for (fs::directory_iterator it(paths::anyCase(res / folder), ec), end; it != end; it.increment(ec)) {
                if (paths::foldedName(it->path().extension()) == ".package") {
                    packages.push_back(it->path());
                }
            }
        }
        std::sort(packages.begin(), packages.end());
        for (const auto& p : packages) {
            if (added_.insert(p).second) {
                models_.addPackage(p);
                readMaterialNames(p);
            }
        }
    }
    const auto ofLanguage = content::languageModelPackages(products);
    content::addInstallPackages(models_, ofLanguage);
    for (const auto& package : ofLanguage) {
        readMaterialNames(package);
    }
    content::addAddedPackages(objects_, products);
    content::addInstallPackages(catalog_, content::catalogPackages(products, "Patterns"));
    addDownloads();
    readCatalog();
}

std::shared_ptr<const content::Lighting> Assets::lightingFor(const std::optional<std::string>& file) {
    const auto shared = [this] { return std::shared_ptr<const content::Lighting>(std::shared_ptr<const void>{}, &lighting_); };
    if (!file) {
        return shared();
    }
    const auto path = content::lotLightingFile(products_, *file);
    if (!path) {
        return shared();
    }
    // The cheat typed again after the file was edited reads it anew.
    std::error_code error;
    const auto edited = static_cast<std::int64_t>(std::filesystem::last_write_time(*path, error).time_since_epoch().count());
    const std::string name = "lot lighting " + lower(*file) + " " + std::to_string(edited);
    auto kept = derived(name);
    if (!kept) {
        kept = keepDerived(name, std::make_shared<const content::Lighting>(content::readLighting(products_, *path)));
    }
    return std::static_pointer_cast<const content::Lighting>(kept);
}

std::shared_ptr<const void> Assets::derived(const std::string& name) const {
    const std::lock_guard lock(mutex_);
    const auto it = derived_.find(name);
    return it != derived_.end() ? it->second : nullptr;
}

std::shared_ptr<const void> Assets::keepDerived(const std::string& name, std::shared_ptr<const void> value) {
    const std::lock_guard lock(mutex_);
    if (const auto it = derived_.find(name); it != derived_.end()) {
        return it->second;
    }
    if (derived_.size() < kMaxDerived) {
        derived_.emplace(name, value);
    }
    return value;
}

Assets::Character& Assets::character() const {
    return threadCharacters()[id_];
}

std::map<std::uint64_t, Assets::Character>& Assets::threadCharacters() {
    thread_local std::map<std::uint64_t, Character> byId;
    return byId;
}

Assets::~Assets() {
    threadCharacters().erase(id_);
}

void Assets::addDownloads() {
    content::addDownloads(objects_);
    content::addDownloads(catalog_);
    const std::size_t firstMod = models_.packageCount();
    content::addDownloads(models_);
    for (const auto& r : models_.resources()) {
        if (r.package >= firstMod && r.entry.key.type == content::kMaterialScript) {
            try {
                const auto bytes = models_.read(r);
                const std::string_view script(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                censorBlocks_ = content::drawsCensorBlocks(script).value_or(censorBlocks_);
                content::readScriptMaterials(script, scriptMaterials_);
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("downloads: a material script that can't be read is left out: ") + ex.what());
            }
        }
        if (r.package >= firstMod && r.entry.key.type == types::kNameMap && r.entry.key.instance == kTxmt) {
            try {
                for (auto& n : namemap::parse(models_.read(r))) {
                    materialNames_.push_back(std::move(n.name));
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("downloads: a name map that can't be read is left out: ") + ex.what());
            }
        }
    }
}

void Assets::addLotPicture(const content::LotPicture& picture) {
    constexpr std::size_t kMost = 256;
    const std::lock_guard lock(mutex_);
    std::erase_if(lotPictures_, [&](const content::LotPicture& p) { return p.name == picture.name; });
    if (lotPictures_.size() >= kMost) {
        lotPictures_.erase(lotPictures_.begin());
    }
    lotPictures_.push_back(picture);
}

bool Assets::hasLotPicture(const std::string& name) const {
    const std::lock_guard lock(mutex_);
    return std::ranges::any_of(lotPictures_, [&](const content::LotPicture& p) { return p.name == name; });
}

std::optional<std::vector<std::uint8_t>> Assets::byName(std::uint32_t type, const std::string& name) {
    const std::lock_guard lock(mutex_);
    // A lot's own picture, whose material names its texture without a group.
    if (!lotPictures_.empty() && (type == kTxmt || type == kTxtr)) {
        const std::string_view ofLot = content::lotPictureName(name);
        const std::string_view own = ofLot.empty() ? std::string_view(name) : ofLot;
        for (const content::LotPicture& p : lotPictures_) {
            if (own.size() == p.name.size() + 5 && own.starts_with(p.name)) {
                return type == kTxmt ? p.material : p.texture;
            }
        }
    }
    // A group named as "#0x...!" or "##0x...!", the form most custom content uses. What follows the
    // first '!' is the name, even when it names another group itself.
    const std::size_t digits = name.starts_with("##0x") ? 4 : name.starts_with("#0x") ? 3 : 0;
    const std::size_t mark = digits > 0 ? name.find('!', digits) : std::string::npos;
    if (mark != std::string::npos) {
        const auto group = number(name.substr(digits, mark - digits), 16);
        if (!group) {
            return std::nullopt;
        }
        const auto key = hash::scenegraphKey(name.substr(mark + 1));
        // A 0x6F group is the number the game gave a package in the session that saved the file,
        // so it means nothing later. Inside a character file it names the file's own resources, and
        // for an NPC kept in the object packages its object's group (Rod Humble's face mesh).
        const bool sessionGroup = (*group >> 24) == 0x6F && character().localGroup;
        auto found = byKey({type, sessionGroup ? *character().localGroup : *group, key.instance, key.instanceHigh});
        // A Sim copied from a template names the group of the Maxis file it was made in (a college
        // Sim's face is "#0x7f3c3025!age7_0", the group of N005_User00000), which no file has. The
        // game still draws its face, so a group that holds nothing falls back to the file's own.
        if (!found && !sessionGroup && character().localGroup && !character().characterGroup) {
            found = byKey({type, *character().localGroup, key.instance, key.instanceHigh});
        }
        return found;
    }
    const auto key = hash::scenegraphKey(name);
    if (auto found = byKey({type, sg::kScenegraphGroup, key.instance, key.instanceHigh}); found || !character().localGroup) {
        return found;
    }
    return byKey({type, *character().localGroup, key.instance, key.instanceHigh});
}

std::optional<std::vector<std::uint8_t>> Assets::textureByName(const std::string& name) {
    const std::lock_guard lock(mutex_);
    if (auto found = byName(kTxtr, name + "_txtr")) {
        return found;
    }
    // Only a name with its group written in ("#0x...!" or "##0x...!") is looked up again.
    const std::size_t bang = name.find('!');
    if (!(name.starts_with("#0x") || name.starts_with("##0x")) || bang == std::string::npos) {
        return std::nullopt;
    }
    return byName(kTxtr, name.substr(bang + 1) + "_txtr");
}

void Assets::useCharacterFile(const fs::path& file) {
    const std::lock_guard lock(mutex_);
    character().characterGroup.reset();
    if (file.empty()) {
        character().localGroup.reset();
        return;
    }
    character().localGroup = content::localGroupFor(file);
    if (added_.insert(file).second) {
        models_.addPackage(file, *character().localGroup);
    }
}

void Assets::addCharacterPackage(const fs::path& name, std::span<const std::uint8_t> bytes) {
    const std::lock_guard lock(mutex_);
    if (!added_.contains(name)) {
        models_.addPackage(name, bytes, content::localGroupFor(name));
        added_.insert(name);
    }
}

sg::Link Assets::ownLink(const sg::Link& link) const {
    const std::lock_guard lock(mutex_);
    sg::Link own = link;
    if (link.group == kLocalGroup && character().localGroup) {
        own.group = *character().localGroup;
    }
    return own;
}

namespace {

void takePackage(content::ResourceIndex& index, const fs::path& file) {
    if (!index.refreshPackage(file)) {
        index.addPackage(file, content::packageNameGroup(file));
    }
}

} // namespace

void Assets::takeSewnPackage(const fs::path& file) {
    const std::lock_guard lock(mutex_);
    readSkins();
    takePackage(models_, file);
    takePackage(skins_, file);
}

void Assets::takeRecolourPackage(const fs::path& file) {
    const std::lock_guard lock(mutex_);
    takePackage(models_, file);
}

void Assets::refreshCharacterFile(const fs::path& file) {
    const std::lock_guard lock(mutex_);
    models_.refreshPackage(file);
}

void Assets::useCharacterGroup(std::uint32_t group) {
    const std::lock_guard lock(mutex_);
    character().localGroup = group;
    character().characterGroup = group;
}

std::vector<fs::path> Assets::skinPackages() const {
    return skinPackages_;
}

void Assets::readSkins() {
    if (!skinsRead_) {
        skinsRead_ = true;
        content::addInstallPackages(skins_, skinPackages_);
        content::addDownloads(skins_);
    }
}

void Assets::forEachSkinResource(std::uint32_t type, const std::function<void(const std::vector<std::uint8_t>&)>& visit) {
    const std::lock_guard lock(mutex_);
    forEachSkinResource(type, [&](const sg::Link&, const std::vector<std::uint8_t>& bytes) { visit(bytes); });
}

void Assets::forEachSkinResource(std::uint32_t type, const std::function<void(const sg::Link&, const std::vector<std::uint8_t>&)>& visit) {
    const std::lock_guard lock(mutex_);
    readSkins();
    for (const auto& r : skins_.resources()) {
        if (r.entry.key.type != type) {
            continue;
        }
        try {
            visit({r.entry.key.type, r.entry.key.group, r.entry.key.instance, r.entry.key.instanceHigh}, skins_.read(r));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("skins: a resource that can't be read is left out: ") + ex.what());
        }
    }
}

std::optional<std::vector<std::uint8_t>> Assets::skinResource(const sg::Link& link) {
    const std::lock_guard lock(mutex_);
    // An NPC's age data names its own outfit parts by its object's group (Rod Humble's face).
    if (link.group == kLocalGroup || link.group == character().characterGroup) {
        return byKey(link);
    }
    readSkins();
    const auto* r = skins_.find({link.type, link.group, link.instance, link.instanceHigh});
    if (r == nullptr) {
        return std::nullopt;
    }
    return skins_.read(*r);
}

std::uint32_t Assets::packageGroup(const sg::Link& set) {
    const std::lock_guard lock(mutex_);
    if (set.group == kLocalGroup || set.group == character().characterGroup) {
        return set.group;
    }
    readSkins();
    const auto* r = skins_.find({set.type, set.group, set.instance, set.instanceHigh});
    return r != nullptr ? content::packageNameGroup(skins_.packagePath(r->package)) : set.group;
}

std::optional<std::vector<std::uint8_t>> Assets::byKey(const sg::Link& link) {
    const std::lock_guard lock(mutex_);
    dbpf::ResourceKey key;
    key.type = link.type;
    key.group = link.group == kLocalGroup && character().localGroup ? *character().localGroup : link.group;
    key.instance = link.instance;
    key.instanceHigh = link.instanceHigh;
    // A high instance of 0 on either side matches any other. Files may store a resource without the
    // high instance its link gives it (Bella Goth's face shape and material).
    const auto* r = models_.find(key);
    if (r == nullptr && key.instanceHigh == 0) {
        for (const auto& candidate : models_.resources()) {
            const auto& k = candidate.entry.key;
            if (k.type == key.type && k.group == key.group && k.instance == key.instance) {
                r = &candidate;
            }
        }
    } else if (r == nullptr) {
        r = models_.find({key.type, key.group, key.instance, 0});
    }
    if (r == nullptr) {
        // The object packages hold the rest: a character group's looks (an NPC's age data, outfit
        // parts and models), and the models of objects that keep their own, as the Holiday packs'
        // catalog bundles do.
        if (const auto* own = objects_.find(key)) {
            return objects_.read(*own);
        }
        if (key.instanceHigh != 0) {
            key.instanceHigh = 0;
            if (const auto* own = objects_.find(key)) {
                return objects_.read(*own);
            }
        }
        return std::nullopt;
    }
    return models_.read(*r);
}

namespace {

// A texture's mip levels. The largest levels may be kept in separate resources. When one of those
// is missing (broken custom content), the texture starts at the largest level that is there.
class TextureLevels {
public:
    static std::optional<TextureLevels> read(Assets& assets, const std::string& name) {
        try {
            const auto data = assets.textureByName(name);
            if (!data) {
                assets.warnings.push_back("texture " + name + " not found");
                return std::nullopt;
            }
            TextureLevels t(assets, name, sg::parseImage(*data));
            for (std::size_t level = 0; level < t.image_.mips.size(); ++level) {
                if (auto bytes = t.bytes(level); !bytes.empty()) {
                    t.first_ = level;
                    t.firstBytes_ = std::move(bytes);
                    return t;
                }
            }
        } catch (const std::exception& ex) {
            assets.warnings.push_back("texture " + name + ": " + ex.what());
        }
        return std::nullopt;
    }

    // Levels counted from the largest that is there (0).
    std::size_t count() const { return image_.mips.size() - first_; }
    std::uint32_t width(std::size_t level) const { return size(image_.width, first_ + level); }
    std::uint32_t height(std::size_t level) const { return size(image_.height, first_ + level); }

    std::uint32_t format() const { return image_.format; }
    // A bump map's height scale (the game's files all have 10, older versions carry none).
    float amplitude() const { return image_.bumpAmplitude.value_or(10.0f); }

    std::optional<Image> decode(std::size_t level) {
        try {
            const auto data = levelBytes(level);
            if (data.empty()) {
                return std::nullopt;
            }
            const std::uint32_t w = width(level), h = height(level);
            return Image{w, h, sg::decodeRgba(data, w, h, image_.format)};
        } catch (const std::exception& ex) {
            assets_.warnings.push_back("texture " + name_ + ": " + ex.what());
            return std::nullopt;
        }
    }

    // A level's data as stored, the largest level's only once.
    std::vector<std::uint8_t> levelBytes(std::size_t level) {
        return level == 0 ? std::move(firstBytes_) : bytes(first_ + level);
    }

    // Every level of a DXT texture, from the largest down to 1 x 1, each cut to its exact size. When
    // the file's levels stop early, only the largest, as the game keeps only that one and makes the
    // rest itself (scene::makeBlockLevels). Empty for other formats, or when a stored level is
    // missing or short (broken custom content).
    std::vector<std::vector<std::uint8_t>> blockLevels() {
        const std::uint32_t format = image_.format;
        if (format != 4 && format != 5 && format != 8) {
            return {};
        }
        std::vector<std::vector<std::uint8_t>> out;
        for (std::size_t level = 0; level < count(); ++level) {
            const std::uint32_t w = width(level), h = height(level);
            auto data = level == 0 ? firstBytes_ : bytes(first_ + level);
            const std::size_t size = sg::textureBytes(w, h, format);
            if (data.size() < size) {
                return {};
            }
            data.resize(size);
            out.push_back(std::move(data));
            if (w == 1 && h == 1) {
                return out;
            }
        }
        out.resize(1);
        return out;
    }

private:
    TextureLevels(Assets& assets, std::string name, sg::Image image)
        : assets_(assets), name_(std::move(name)), image_(std::move(image)) {}

    // `smaller` steps below the largest level in the file.
    static std::uint32_t size(std::uint32_t s, std::size_t smaller) {
        return smaller >= 32 ? 1u : std::max(1u, s >> smaller);
    }

    // A level's data by steps below the largest in the file. Empty when it isn't there.
    std::vector<std::uint8_t> bytes(std::size_t smaller) {
        const sg::MipLevel& mip = image_.mips[image_.mips.size() - 1 - smaller];
        if (mip.largeMipName.empty()) {
            return mip.data;
        }
        if (const auto lifo = assets_.byName(kLifo, mip.largeMipName)) {
            return sg::parseLevelInfo(*lifo).data;
        }
        assets_.warnings.push_back("large mip " + mip.largeMipName + " not found");
        return {};
    }

    Assets& assets_;
    std::string name_;
    sg::Image image_;
    std::size_t first_ = 0;
    std::vector<std::uint8_t> firstBytes_;
};

bool powerOfTwo(std::uint32_t n) {
    return n != 0 && (n & (n - 1)) == 0;
}

} // namespace

std::optional<Image> Assets::texture(const std::string& name) {
    const std::lock_guard lock(mutex_);
    auto t = TextureLevels::read(*this, name);
    return t ? t->decode(0) : std::nullopt;
}

std::optional<Image> Assets::textureAsStored(const std::string& name, bool pixels) {
    const std::lock_guard lock(mutex_);
    auto t = TextureLevels::read(*this, name);
    if (!t) {
        return std::nullopt;
    }
    auto blocks = t->blockLevels();
    if (!pixels && !blocks.empty()) {
        Image stored{t->width(0), t->height(0)};
        stored.blockFormat = t->format();
        stored.blockLevels = std::move(blocks);
        if (drawnFromBlocks(stored)) {
            return stored;
        }
        blocks = std::move(stored.blockLevels);
    }
    auto image = t->decode(0);
    if (image && !blocks.empty()) {
        image->blockFormat = t->format();
        image->blockLevels = std::move(blocks);
    }
    return image;
}

const OutfitCatalog& Assets::outfitCatalog() {
    const std::lock_guard lock(mutex_);
    std::call_once(outfitCatalogOnce_, [this] {
        outfitCatalog_ = std::make_shared<const OutfitCatalog>(readOutfitCatalog(skinCatalog_, skinCatalogProducts_));
    });
    return *outfitCatalog_;
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> Assets::textureSize(const std::string& name) {
    const std::lock_guard lock(mutex_);
    const auto t = TextureLevels::read(*this, name);
    if (!t) {
        return std::nullopt;
    }
    return std::pair{t->width(0), t->height(0)};
}

std::optional<std::size_t> compositeLayerLevel(std::span<const std::pair<std::uint32_t, std::uint32_t>> levels,
                                              std::uint32_t wantedWidth, std::uint32_t wantedHeight) {
    if (levels.empty()) {
        return std::nullopt;
    }
    const std::uint64_t wanted = std::uint64_t{wantedWidth} * wantedHeight;
    const auto distance = [&](const std::pair<std::uint32_t, std::uint32_t>& size) {
        const std::uint64_t area = std::uint64_t{size.first} * size.second;
        return area > wanted ? area - wanted : wanted - area;
    };
    std::size_t best = 0;
    for (std::size_t level = 1; level < levels.size(); ++level) {
        if (distance(levels[level]) < distance(levels[best])) {
            best = level;
        }
    }
    auto [width, height] = levels[best];
    if (width == wantedWidth && height == wantedHeight) {
        return best;
    }
    if (!powerOfTwo(width) || !powerOfTwo(height)) {
        return std::nullopt;
    }
    while (width != wantedWidth || height != wantedHeight) {
        if (width == 1 && height == 1) {
            return std::nullopt;
        }
        width = (width + 1) / 2;
        height = (height + 1) / 2;
    }
    return best;
}

std::vector<std::vector<FilterTap>> triangleTaps(std::uint32_t from, std::uint32_t to) {
    std::vector<std::vector<FilterTap>> taps(from);
    if (from == 0 || to == 0) {
        return taps;
    }
    constexpr float kSmallest = 9.999999747378752e-06f;  // shares at or below this are dropped
    // The game keeps doubles between steps and stores floats, as here.
    const float target = static_cast<float>(to), source = static_cast<float>(from);
    const double ratio = double{target} / source;
    const float scale = static_cast<float>(ratio);
    const float half = static_cast<float>(0.5 / ratio);
    for (std::uint32_t i = 0; i < from; ++i) {
        float share = 0;
        std::uint32_t current = 0;
        // Each half of the source pixel adds to the target pixels it overlaps, rising across its
        // first half and falling across its second, kept inside the target at its edges.
        for (std::uint32_t part = 0; part < 2; ++part) {
            const float at = static_cast<float>(part + i) - 0.5f;
            const double begin = double{at} * scale;
            const float start = begin < 0.0 ? 0.0f : static_cast<float>(begin);
            const float end = std::min(static_cast<float>(scale + begin), target);
            auto k = static_cast<std::int64_t>(std::floor(start));
            for (float x = static_cast<float>(k); x < end; x = static_cast<float>(k)) {
                float top = 1.0f + x;
                const auto index = static_cast<std::uint32_t>(k < 0 ? k + to : k >= to ? k - to : k);
                if (index != current) {
                    if (share > kSmallest) {
                        taps[i].push_back({current, share});
                    }
                    share = 0;
                    current = index;
                }
                x = std::max(x, start);
                top = std::min(top, end);
                double rise = at < 0.0f ? 1.0 : double{at} + 1.0 < source ? (double{top} + x) * half - at : 0.0;
                if (part != 0) {
                    rise = 1.0 - rise;
                }
                ++k;
                share = static_cast<float>((double{top} - x) * rise + share);
            }
        }
        if (share > kSmallest) {
            taps[i].push_back({current, share});
        }
    }
    return taps;
}

std::vector<float> triangleShrink(std::span<const float> rgba, std::uint32_t fromWidth, std::uint32_t fromHeight,
                                  std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0 || width > fromWidth || height > fromHeight ||
        rgba.size() < std::size_t{fromWidth} * fromHeight * 4) {
        return {};
    }
    const auto across = triangleTaps(fromWidth, width), down = triangleTaps(fromHeight, height);
    std::vector<float> sums(std::size_t{width} * height * 4, 0.0f);
    for (std::uint32_t y = 0; y < fromHeight; ++y) {
        for (std::uint32_t x = 0; x < fromWidth; ++x) {
            const float* pixel = &rgba[(std::size_t{y} * fromWidth + x) * 4];
            for (const FilterTap& row : down[y]) {
                for (const FilterTap& column : across[x]) {
                    const double weight = double{column.share} * row.share;
                    float* sum = &sums[(std::size_t{row.index} * width + column.index) * 4];
                    for (int c = 0; c < 4; ++c) {
                        sum[c] = static_cast<float>(weight * pixel[c] + sum[c]);
                    }
                }
            }
        }
    }
    for (float& sum : sums) {
        sum = std::clamp(sum, 0.0f, 1.0f);
    }
    return sums;
}

Image triangleShrink(const Image& image, std::uint32_t width, std::uint32_t height) {
    if (image.rgba.size() < std::size_t{image.width} * image.height * 4) {
        return image;
    }
    std::vector<float> rgba(std::size_t{image.width} * image.height * 4);
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        rgba[i] = image.rgba[i] / 255.0f;
    }
    const auto sums = triangleShrink(rgba, image.width, image.height, width, height);
    if (sums.empty()) {
        return image;
    }
    Image out{width, height, std::vector<std::uint8_t>(sums.size())};
    for (std::size_t i = 0; i < sums.size(); ++i) {
        out.rgba[i] = static_cast<std::uint8_t>(std::lround(sums[i] * 255.0f));
    }
    return out;
}

namespace {

// The level of `t` a composite layer of this size is made from.
LayerSource layerSource(TextureLevels& t, const std::string& name, std::uint32_t width, std::uint32_t height) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> levels;
    for (std::size_t level = 0; level < t.count(); ++level) {
        levels.emplace_back(t.width(level), t.height(level));
    }
    LayerSource out;
    out.name = name;
    if (const auto level = compositeLayerLevel(levels, width, height)) {
        out.width = t.width(*level);
        out.height = t.height(*level);
        out.format = t.format();
        out.bytes = t.levelBytes(*level);
    }
    return out;
}

} // namespace

std::optional<StoredLevel> layerStored(const LayerSource& source, std::uint32_t width, std::uint32_t height) {
    if (source.bytes.empty()) {
        return std::nullopt;
    }
    if (source.width == width && source.height == height) {
        return StoredLevel{width, height, source.format, source.bytes};
    }
    if (!texfloat::readsFormat(source.format)) {
        return std::nullopt;
    }
    // The game reads the layer in floats, shrinks it and stores it again in its own format.
    const auto shrunk = triangleShrink(texfloat::readImage(source.bytes, source.width, source.height, source.format),
                                       source.width, source.height, width, height);
    auto bytes = shrunk.empty() ? std::vector<std::uint8_t>{} : texfloat::writeImage(shrunk, width, height, source.format);
    if (bytes.empty()) {
        return std::nullopt;
    }
    return StoredLevel{width, height, source.format, std::move(bytes)};
}

std::optional<Image> layerImage(const LayerSource& source, std::uint32_t width, std::uint32_t height, std::vector<std::string>& warnings) {
    if (source.bytes.empty()) {
        return std::nullopt;
    }
    const bool exact = source.width == width && source.height == height;
    if (exact || texfloat::readsFormat(source.format)) {
        const auto shrunk = exact ? std::nullopt : layerStored(source, width, height);
        if (!exact && !shrunk) {
            return std::nullopt;
        }
        try {
            return Image{width, height, sg::decodeRgba(exact ? source.bytes : shrunk->bytes, width, height, source.format)};
        } catch (const std::exception& ex) {
            warnings.push_back("texture " + source.name + ": " + ex.what());
            return std::nullopt;
        }
    }
    // A larger level of a format texfloat doesn't read is shrunk in 8 bits.
    std::optional<Image> image;
    try {
        image = Image{source.width, source.height, sg::decodeRgba(source.bytes, source.width, source.height, source.format)};
    } catch (const std::exception& ex) {
        warnings.push_back("texture " + source.name + ": " + ex.what());
        return std::nullopt;
    }
    if (image->width != width || image->height != height) {
        image = triangleShrink(*image, width, height);
    }
    return image;
}

CompositeSources Assets::compositeSources(const std::vector<std::string>& names, std::size_t sized) {
    const std::lock_guard lock(mutex_);
    std::vector<std::optional<TextureLevels>> read;
    read.reserve(names.size());
    CompositeSources out;
    for (std::size_t i = 0; i < names.size(); ++i) {
        read.push_back(TextureLevels::read(*this, names[i]));
        if (i < sized && read.back()) {
            const std::uint32_t w = read.back()->width(0), h = read.back()->height(0);
            out.width = out.width == 0 ? w : std::min(out.width, w);
            out.height = out.height == 0 ? h : std::min(out.height, h);
        }
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        LayerSource source;
        source.name = names[i];
        if (read[i] && out.width > 0 && out.height > 0) {
            source = layerSource(*read[i], names[i], out.width, out.height);
        }
        out.layers.push_back(std::move(source));
    }
    return out;
}

std::optional<StoredLevel> Assets::layerAsStored(const std::string& name, std::uint32_t width, std::uint32_t height) {
    const std::lock_guard lock(mutex_);
    auto t = TextureLevels::read(*this, name);
    if (!t) {
        return std::nullopt;
    }
    return layerStored(layerSource(*t, name, width, height), width, height);
}

std::optional<Image> Assets::texture(const std::string& name, std::uint32_t width, std::uint32_t height) {
    const std::lock_guard lock(mutex_);
    auto t = TextureLevels::read(*this, name);
    if (!t) {
        return std::nullopt;
    }
    std::vector<std::string> problems;
    auto image = layerImage(layerSource(*t, name, width, height), width, height, problems);
    for (auto& problem : problems) {
        warnings.push_back(std::move(problem));
    }
    return image;
}

std::optional<Image> Assets::normalMap(const std::string& name) {
    const std::lock_guard lock(mutex_);
    auto t = TextureLevels::read(*this, name);
    if (!t) {
        return std::nullopt;
    }
    if (t->format() != 6) {
        return t->decode(0);
    }
    // As the game: each level from that level's own heights. Levels stop at the first missing one,
    // and at 1 x 1.
    std::optional<Image> out;
    try {
        for (std::size_t level = 0; level < t->count(); ++level) {
            const std::uint32_t w = t->width(level), h = t->height(level);
            auto rgba = bumpNormals(t->levelBytes(level), w, h, t->amplitude());
            if (rgba.empty()) {
                break;
            }
            if (!out) {
                out = Image{w, h, std::move(rgba)};
            } else {
                out->smallerLevels.push_back(std::move(rgba));
            }
            if (w == 1 && h == 1) {
                break;
            }
        }
    } catch (const std::exception& ex) {
        warnings.push_back("texture " + name + ": " + ex.what());
    }
    if (!out) {
        warnings.push_back("bump map " + name + ": no heights");
    }
    return out;
}

std::vector<Image> Assets::textureFaces(const std::string& name) {
    const std::lock_guard lock(mutex_);
    std::vector<Image> out;
    try {
        const auto data = textureByName(name);
        if (!data) {
            warnings.push_back("texture " + name + " not found");
            return out;
        }
        const sg::Image img = sg::parseImage(*data);
        for (const auto& face : img.faces) {
            if (face.empty() || !face.back().largeMipName.empty()) {
                warnings.push_back("texture " + name + ": a face without its largest level inline");
                return {};
            }
            out.push_back(Image{img.width, img.height, sg::decodeRgba(face.back().data, img.width, img.height, img.format)});
        }
        if (realisticSky_) {
            recolourRealisticSky(name, out);
        }
    } catch (const std::exception& ex) {
        warnings.push_back("texture " + name + ": " + ex.what());
        out.clear();
    }
    return out;
}

void Assets::readObjectTypes() {
    if (objectTypesRead_) {
        return;
    }
    objectTypesRead_ = true;
    std::vector<const content::ResourceIndex::Resource*> overrides;
    for (const auto& r : objects_.resources()) {
        if (r.entry.key.type != types::kObjectDefinition) {
            continue;
        }
        if (overridePackages_.contains(r.package)) {
            overrides.push_back(&r);
            continue;
        }
        try {
            auto d = objd::parse(objects_.read(r));
            const std::uint32_t guid = d.guid();
            objectTypes_[guid] = {r.entry.key.group, std::move(d)};
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("objects: an object definition that can't be read is left out: ") + ex.what());
        }
    }
    // An override replaces the definition of its GUID, as in the simulation (IndexCodeSource).
    for (const auto* r : overrides) {
        try {
            auto d = objd::parse(objects_.read(*r));
            if (const auto it = objectTypes_.find(d.guid()); it != objectTypes_.end()) {
                it->second = {r->entry.key.group, std::move(d)};
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("objects: an override object definition that can't be read is left out: ") + ex.what());
        }
    }
}

const objd::ObjectDefinition* Assets::objectDefinition(std::uint32_t guid) {
    const std::lock_guard lock(mutex_);
    readObjectTypes();
    const auto type = objectTypes_.find(guid);
    return type == objectTypes_.end() ? nullptr : &type->second.definition;
}

std::string Assets::slotBone(std::uint32_t guid, std::size_t slot) {
    const std::lock_guard lock(mutex_);
    const auto& bones = slotBones(guid);
    return slot < bones.size() ? bones[slot] : std::string();
}

const std::vector<std::string>& Assets::slotBones(std::uint32_t guid) {
    const std::lock_guard lock(mutex_);
    if (const auto it = slotBones_.find(guid); it != slotBones_.end()) {
        return it->second;
    }
    auto& bones = slotBones_[guid];
    readObjectTypes();
    const auto type = objectTypes_.find(guid);
    if (type == objectTypes_.end() || type->second.definition.field(objd::field::kSlotsId) == 0) {
        return bones;
    }
    // The type's SLOT entries name bones through its "Model - Bones" string table.
    const std::uint32_t group = type->second.group, slotsId = type->second.definition.field(objd::field::kSlotsId);
    const auto* slots = objects_.find({types::kSlots, group, slotsId, 0});
    const auto* names = objects_.find({types::kStringTable, group, kBoneNames, 0});
    if (slots == nullptr || names == nullptr) {
        return bones;
    }
    try {
        const slot::Slots parsed = slot::parse(objects_.read(*slots));
        const auto table = str::parse(objects_.read(*names));
        const auto entries = table.forLanguage(1);
        for (const slot::Entry& e : parsed.entries) {
            if (e.type == slot::kContainerSlot) {
                const std::int32_t b = e.bone;
                bones.push_back(b >= 0 && static_cast<std::size_t>(b) < entries.size() ? entries[static_cast<std::size_t>(b)]->value
                                                                                       : std::string());
            }
        }
    } catch (const std::exception&) {
        bones.clear();
    }
    return bones;
}

std::optional<std::string> Assets::objectString(std::uint32_t group, std::uint32_t table, std::size_t entry) {
    const std::lock_guard lock(mutex_);
    const auto* strings = objects_.find({types::kStringTable, group, table, 0});
    if (strings == nullptr) {
        return std::nullopt;
    }
    try {
        const auto parsed = str::parse(objects_.read(*strings));
        const auto entries = parsed.forLanguage(1);
        return entry < entries.size() ? std::optional<std::string>(entries[entry]->value) : std::nullopt;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<std::string> Assets::objectStrings(std::uint32_t group, std::uint32_t table) {
    const std::lock_guard lock(mutex_);
    std::vector<std::string> values;
    const auto* strings = objects_.find({types::kStringTable, group, table, 0});
    if (strings == nullptr) {
        return values;
    }
    try {
        const auto parsed = str::parse(objects_.read(*strings));
        for (const str::Entry* e : parsed.forLanguage(1)) {
            values.push_back(e->value);
        }
    } catch (const std::exception&) {
        values.clear();
    }
    return values;
}

void Assets::setDefinitionField(std::uint32_t guid, std::size_t field, std::uint32_t value) {
    const std::lock_guard lock(mutex_);
    readObjectTypes();
    if (const auto type = objectTypes_.find(guid); type != objectTypes_.end()) {
        type->second.definition.setScriptField(field, value);
        slotBones_.erase(guid);  // read again, as the field may be its slots' id
    }
}

std::optional<std::uint32_t> Assets::objectGroup(std::uint32_t guid) {
    const std::lock_guard lock(mutex_);
    readObjectTypes();
    const auto type = objectTypes_.find(guid);
    return type == objectTypes_.end() ? std::nullopt : std::optional<std::uint32_t>(type->second.group);
}

namespace {

bool isGuidName(const std::string& name) {
    return !name.empty() && name.size() <= 8 && name.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

} // namespace

std::string Assets::patternMaterial(const std::string& name, bool wall) const {
    const std::lock_guard lock(mutex_);
    const auto& scripted = wall ? scripts_.wallPatterns : scripts_.floorPatterns;
    if (const auto it = scripted.find(lower(name)); it != scripted.end()) {
        return it->second;
    }
    if (isGuidName(name)) {
        if (const auto it = patternsByGuid_.find(*number(name, 16));
            it != patternsByGuid_.end()) {
            return it->second;
        }
    }
    return (wall ? "wall_" : "floor_") + name;
}

bool Assets::knowsPattern(const std::string& name, bool wall) const {
    const std::lock_guard lock(mutex_);
    const auto& scripted = wall ? scripts_.wallPatterns : scripts_.floorPatterns;
    return scripted.contains(lower(name)) || (isGuidName(name) && patternsByGuid_.contains(*number(name, 16)));
}

std::optional<Image> Assets::patternTexture(const std::string& name, bool wall) {
    const std::lock_guard lock(mutex_);
    const auto data = byName(kTxmt, patternMaterial(name, wall) + "_txmt");
    if (!data) {
        return std::nullopt;
    }
    try {
        const auto m = sg::parseMaterial(*data);
        const auto it = m.properties.find("stdMatBaseTextureName");
        return it != m.properties.end() && !it->second.empty() ? texture(it->second) : std::nullopt;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("catalog: a covering material that can't be read gets no picture: ") + ex.what());
        return std::nullopt;
    }
}

bool Assets::litByLightMap(const std::string& name, bool wall) {
    const std::lock_guard lock(mutex_);
    const auto data = byName(kTxmt, patternMaterial(name, wall) + "_txmt");
    if (!data) {
        return false;
    }
    try {
        const auto type = sg::parseMaterial(*data).type;
        return type == "Floor" || type == "Wallpaper" || type == "WallpaperBump";
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<Assets::ShapeLists> Assets::shapeLists(const std::string& model) {
    constexpr std::size_t kMostNodes = 256;
    std::vector<ShapeLists> out;
    const auto cres = byName(kCres, model + "_cres");
    if (!cres) {
        return out;
    }
    const auto tree = sg::parseResourceNode(*cres);
    // The shape references in the tree's order, from the root down.
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> stack{0};
    std::set<std::uint32_t> seen;
    while (!stack.empty() && order.size() < kMostNodes) {
        const std::uint32_t at = stack.back();
        stack.pop_back();
        if (at >= tree.nodes.size() || !seen.insert(at).second) {
            continue;
        }
        order.push_back(at);
        const auto& children = tree.nodes[at].children;
        stack.insert(stack.end(), children.rbegin(), children.rend());
    }
    for (const std::uint32_t at : order) {
        const auto& node = tree.nodes[at];
        if (node.kind != sg::SceneNode::Kind::ShapeRef) {
            continue;
        }
        for (const auto l : node.shapeLinks) {
            if (l >= tree.container.links.size() || tree.container.links[l].type != kShpe) {
                continue;
            }
            const auto shpe = byKey(tree.container.links[l]);
            if (!shpe) {
                continue;
            }
            auto shape = std::make_shared<const sg::Shape>(sg::parseShape(*shpe));
            for (std::size_t item = 0; item < shape->geometryNodes.size(); ++item) {
                const auto linked = item < shape->geometryLinks.size() ? shape->geometryLinks[item] : std::nullopt;
                const auto gmnd = !linked ? byName(kGmnd, shape->geometryNodes[item])
                                          : *linked < shape->container.links.size() ? byKey(shape->container.links[*linked]) : std::nullopt;
                if (gmnd) {
                    out.push_back({shape, sg::parseDataLists(*gmnd)});
                }
            }
        }
    }
    return out;
}

std::vector<Assets::DesignSubset> Assets::designSubsets(const std::string& model) {
    const std::lock_guard lock(mutex_);
    constexpr std::size_t kMostSubsets = 2;
    std::vector<DesignSubset> out;
    const auto same = [](const std::string& a, const std::string& b) { return lower(a) == lower(b); };
    try {
        for (const auto& [shape, lists] : shapeLists(model)) {
            const sg::DataValue* enabled = nullptr;
            const sg::DataValue* meshes = nullptr;
            for (const auto& list : lists) {
                if (list.name == "tsDesignModeEnabled") {
                    enabled = &list;
                } else if (list.name == "tsMaterialsMeshName") {
                    meshes = &list;
                }
            }
            if (enabled == nullptr) {
                continue;
            }
            for (const auto& item : enabled->items) {
                const std::string& subset = item.name;
                if (subset.empty() || lower(subset).find("shadow") != std::string::npos ||
                    std::any_of(out.begin(), out.end(), [&](const DesignSubset& d) { return same(d.subset, subset); })) {
                    continue;
                }
                std::string mesh;
                if (meshes != nullptr) {
                    for (const auto& m : meshes->items) {
                        if (same(m.name, subset) && !m.text.empty()) {
                            mesh = lower(m.text).ends_with("_cres") ? m.text : m.text + "_cres";
                            break;
                        }
                    }
                }
                std::string material;
                for (const auto& part : shape->parts) {
                    if (same(part.group, subset)) {
                        material = part.material;
                        break;
                    }
                }
                out.push_back({subset, std::move(mesh), std::move(material)});
                if (out.size() == kMostSubsets) {
                    return out;
                }
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("design: a model that can't be read has no recolourable parts: ") + ex.what());
    }
    return out;
}

std::vector<Assets::PlainSubset> Assets::plainSubsets(const std::string& model) {
    const std::lock_guard lock(mutex_);
    std::vector<PlainSubset> out;
    const auto name = hash::scenegraphKey(model + "_cres");
    const dbpf::ResourceKey key{kCres, sg::kScenegraphGroup, name.instance, name.instanceHigh};
    if (model.starts_with('#') || models_.customPackage(key) || objects_.customPackage(key)) {
        return out;
    }
    try {
        const auto shapes = shapeLists(model);
        std::set<std::string> listed, changing;
        for (const auto& [shape, lists] : shapes) {
            for (const auto& list : lists) {
                changing.insert(lower(list.name));
                if (list.name == "tsDesignModeEnabled") {
                    for (const auto& item : list.items) {
                        listed.insert(lower(item.name));
                    }
                }
            }
        }
        for (const auto& [shape, lists] : shapes) {
            for (const auto& part : shape->parts) {
                std::string subset = lower(part.group);
                if (!subset.empty() && !part.material.empty() && subset.find("shadow") == std::string::npos && listed.insert(subset).second) {
                    const bool changes = changing.contains(subset);
                    out.push_back({std::move(subset), part.material, changes});
                }
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("design: a model that can't be read has no recolourable parts: ") + ex.what());
    }
    return out;
}

std::map<std::string, std::vector<Assets::LinkedSubset>> Assets::linkedSubsets(const std::string& model) {
    const std::lock_guard lock(mutex_);
    constexpr std::size_t kMostLinks = 16;
    std::map<std::string, std::vector<std::string>> names;
    std::map<std::string, std::string> drawn;  // each subset's material, by lowercase subset
    std::map<std::string, std::vector<LinkedSubset>> out;
    try {
        const auto shapes = shapeLists(model);
        for (const auto& [shape, lists] : shapes) {
            for (const auto& part : shape->parts) {
                drawn.emplace(lower(part.group), part.material);
            }
        }
        for (const auto& [shape, lists] : shapes) {
            for (const auto& list : lists) {
                if (list.name != "tsDesignModeSlaveSubsets") {
                    continue;
                }
                for (const auto& item : list.items) {
                    auto& linked = names[lower(item.name)];
                    if (!linked.empty()) {
                        continue;
                    }
                    // "frame, frameInside": names split at commas, spaces trimmed.
                    std::size_t from = 0;
                    while (from <= item.text.size() && linked.size() < kMostLinks) {
                        const std::size_t comma = std::min(item.text.find(',', from), item.text.size());
                        std::string name = item.text.substr(from, comma - from);
                        name.erase(0, name.find_first_not_of(' '));
                        name.erase(name.find_last_not_of(' ') + 1);
                        if (!name.empty()) {
                            linked.push_back(lower(name));
                        }
                        from = comma + 1;
                    }
                }
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("design: a model that can't be read has no linked parts: ") + ex.what());
    }
    for (const auto& [subset, linked] : names) {
        for (const auto& name : linked) {
            if (const auto it = drawn.find(name); it != drawn.end() && !it->second.empty()) {
                out[subset].push_back({name, it->second});
            }
        }
    }
    return out;
}

const Assets::Fence* Assets::fence(std::uint32_t guid) const {
    const std::lock_guard lock(mutex_);
    const auto it = fences_.find(guid);
    return it != fences_.end() ? &it->second : nullptr;
}

const Assets::RoofPattern* Assets::roofPattern(std::uint32_t guid) const {
    const std::lock_guard lock(mutex_);
    const auto it = roofPatterns_.find(guid);
    return it != roofPatterns_.end() ? &it->second : nullptr;
}

void Assets::readMaterialNames(const fs::path& path) {
    try {
        dbpf::Package package{path};
        for (const auto& e : package.entries()) {
            if (e.key.type == types::kNameMap && e.key.instance == kTxmt) {
                for (auto& n : namemap::parse(package.read(e))) {
                    materialNames_.push_back(std::move(n.name));
                }
            }
        }
    } catch (const std::exception& ex) {
        warnings.push_back("name map of " + path.string() + ": " + ex.what());
    }
}

void Assets::readBundleMaterialNames(const fs::path& path) {
    // The Holiday bundles hold a few hundred small materials.
    constexpr std::size_t kMostMaterialBytes = 1 << 20;
    try {
        dbpf::Package package{path};
        for (const auto& e : package.entries()) {
            if (e.key.type != kTxmt) {
                continue;
            }
            try {
                const auto data = package.read(e);
                if (data.size() > kMostMaterialBytes) {
                    continue;
                }
                std::string name = sg::parseMaterial(data).name;
                // A name may start with its group, as "##0x1c0532fa!".
                if (const auto bang = name.find('!'); name.starts_with("##") && bang != std::string::npos) {
                    name.erase(0, bang + 1);
                }
                if (!name.empty()) {
                    materialNames_.push_back(std::move(name));
                }
            } catch (const std::exception& ex) {
                warnings.push_back("material in " + path.string() + ": " + ex.what());
            }
        }
    } catch (const std::exception& ex) {
        warnings.push_back("catalog bundle " + path.string() + ": " + ex.what());
    }
}

void Assets::readCatalog() {
    for (const auto& [id, p] : scripts_.roofPatterns) {
        roofPatterns_[id] = {p.top, p.under, p.edges, p.trim};
    }
    // By the notes in fences.txt, a fence holds nothing up unless it says so, and none there does. The
    // game's files have no models for the picket fence, so it stands unseen, as in the original.
    for (const auto& f : scripts_.fences) {
        fences_[f.id] = {f.rail, f.diagonalRail, f.post, false, false, false, false, f.post.empty() ? 0 : 1, false};
    }
    for (const auto& r : catalog_.resources()) {
        const auto type = r.entry.key.type;
        if (type != kPatternProperties && type != kFenceProperties && type != kRoofProperties) {
            continue;
        }
        try {
            auto p = propset::parse(catalog_.read(r));
            const auto guid = p.find("guid");
            const auto parsed = guid == p.end() ? std::nullopt : number(guid->second, 10);
            if (!parsed) {
                continue;
            }
            const auto id = *parsed;
            if (type == kFenceProperties) {
                // A fence without the setting has a spacing of 1.
                const auto key = p.find("posttilespacing");
                const auto spacing = key == p.end() ? std::optional<std::uint32_t>(1) : number(key->second, 10);
                // Set as a number, decimal or 0x hex, or as "true", as the fence lists read it.
                const auto isSet = [&p](const char* key) {
                    const std::string& v = p[key];
                    return v == "true" || std::strtoull(v.c_str(), nullptr, v.starts_with("0x") ? 16 : 10) != 0;
                };
                fences_[id] = {p["rail"], p["diagrail"], p["post"], p["maywalkover"] == "1", p["ishalfwall"] == "1", p["bearsload"] == "1",
                               isSet("isgreenhouse"), p["post"].empty() || !spacing ? 0 : static_cast<int>(*spacing), isSet("noshadow")};
            } else if (type == kRoofProperties) {
                roofPatterns_[id] = {p["texturetop"], p["textureunder"], p["textureedges"], p["texturetrim"]};
            } else if (const auto material = p.find("material"); material != p.end()) {
                patternsByGuid_[id] = material->second;
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("catalog: a build or buy catalog entry that can't be read is left out: ") + ex.what());
        }
    }
}

} // namespace ts2::scene
