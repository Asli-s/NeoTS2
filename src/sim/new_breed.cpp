#include "sim/new_breed.hpp"

#include "content/downloads.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/long_path.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/sims2pack.hpp"
#include "formats/str.hpp"
#include "paths/names.hpp"
#include "scene/catalog_bins.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <system_error>

namespace ts2::sim {

namespace {

namespace fs = std::filesystem;
namespace pet = scene::pet;

constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
constexpr std::uint32_t kAgeDataType = 0xAC598EAC, kCollectionEntryType = 0x0C560F39, kStringTableType = 0x53545223;
constexpr const char* kNullGuid = "00000000-0000-0000-0000-000000000000";

propset::Property number(const char* name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}

void add(dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance, std::span<const std::uint8_t> body) {
    package.dataOrder.push_back(package.resources.size());
    package.resources.push_back(dbpf::storeResource({type, kOwnGroup, instance, 0}, body));
}

// Written beside the file first, so a full disk can't leave a broken one.
void writeWhole(const fs::path& file, const std::vector<std::uint8_t>& bytes) {
    fs::path written = file;
    written += ".new";
    std::error_code error;
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) {
        fs::rename(written, file, error);
        if (error && fs::exists(file)) {
            // Windows replaces no file that is open, as an installed one can be, but moves it aside.
            fs::path before = file;
            before += ".old";
            fs::rename(file, before, error);
            if (!error) {
                fs::rename(written, file, error);
                std::error_code ignored;
                if (error) {
                    fs::rename(before, file, ignored);
                } else {
                    fs::remove(before, ignored);
                }
            }
        }
    }
    if (!out || error) {
        std::error_code ignored;
        fs::remove(written, ignored);
        throw std::runtime_error("the breed's file can't be written");
    }
}

void makeCollection(const fs::path& folder, bool coats) {
    const fs::path file = folder / (coats ? "petcoatbin.package" : "petbreedbin.package");
    std::error_code error;
    if (fs::exists(file, error) || error) {
        return;
    }
    const scenegraph::Link& in = coats ? pet::kCoatCollection : pet::kBreedCollection;
    constexpr std::uint32_t kFlags = 0xF;
    const auto collection = propset::writeBinary({{propset::kStringType, "type", 0, coats ? "gamepetcoat" : "gamepetbreed", {}},
                                                  number("iconidx", 0), number("stringsetidx", 0),
                                                  {propset::kStringType, "creatorid", 0, kNullGuid, {}},
                                                  {propset::kIntType, "sortindex", 0, {}, {}},
                                                  number("flags", kFlags), number("stringindex", 0)});
    dbpf::PackageImage package;
    for (const auto& [type, body] : {std::pair{in.type, collection}, std::pair{reflist::kType, reflist::write(std::vector<scenegraph::Link>(1))}}) {
        package.dataOrder.push_back(package.resources.size());
        package.resources.push_back(dbpf::storeResource({type, in.group, in.instance, 0}, body));
    }
    writeWhole(file, dbpf::writeImage(package));
}

fs::path writeNew(const fs::path& folder, const pet::Breed& pet, BreedFile as) {
    std::error_code error;
    fs::create_directories(folder, error);
    makeCollection(folder, as.collection.group == pet::kCoatCollection.group);
    std::random_device random;
    fs::path file;
    do {
        as.id = random();
        file = folder / std::format("0x{:08x}.package", as.id);
    } while (as.id == 0 || fs::exists(file, error));
    as.sortIndex = pet::nextBreedSortIndex(folder, as.collection);
    writeWhole(file, breedPackage(pet, as));
    return file;
}

} // namespace

std::optional<pet::Breed> breedOf(dbpf::Package& package) {
    constexpr std::uint32_t kOwnAgeData = 1, kHuman = 1;
    std::optional<std::vector<propset::Property>> ageData;
    std::vector<scenegraph::Link> links;
    for (const dbpf::IndexEntry& e : package.entries()) {
        if (e.key.instance != kOwnAgeData || (e.key.type != kAgeDataType && e.key.type != reflist::kType)) {
            continue;
        }
        if (e.key.type == kAgeDataType) {
            ageData = propset::readBinary(package.read(e));
        } else {
            links = reflist::parse(package.read(e));
        }
    }
    if (!ageData) {
        return std::nullopt;
    }
    const auto props = propset::parse(propset::writeBinary(*ageData));
    const std::uint32_t skeleton = propset::number(props, "skeletonkeyidx");
    if (propset::number(props, "species") <= kHuman || skeleton >= links.size()) {
        return std::nullopt;
    }
    return pet::Breed{std::move(*ageData), links[skeleton]};
}

std::vector<std::uint8_t> breedPackage(const pet::Breed& pet, const BreedFile& file) {
    constexpr std::uint32_t kGrownAndElder = 8 | 16, kEitherGender = 1 | 2;
    const std::string creator = file.creator.empty() ? kNullGuid : file.creator;
    std::vector<propset::Property> source = pet.ageData;
    for (propset::Property& p : source) {
        // 0 marks what a player made.
        if (p.name == "product") {
            p = number("product", 0);
        } else if (p.name == "creatorid") {
            p.text = creator;
        }
    }
    if (std::ranges::find(source, "creatorid", &propset::Property::name) == source.end()) {
        source.push_back({propset::kStringType, "creatorid", 0, creator, {}});
    }
    const std::map<std::string, std::string> changed{{"age", std::to_string(kGrownAndElder)}, {"gender", std::to_string(kEitherGender)}};
    const dbpf::ResourceKey skeleton{pet.skeleton.type, pet.skeleton.group, pet.skeleton.instance, pet.skeleton.instanceHigh};
    std::vector<dbpf::ResourceKey> references;
    const auto ageData = petAgeData(source, changed, {}, skeleton, references);
    // The age data and the collection entry share one resource list. The entry has no icon and no
    // table of its own, which both point at the empty second place.
    const std::vector<scenegraph::Link> links{pet.skeleton, {}, file.collection, {kAgeDataType, kOwnGroup, file.id, 0}};
    const auto entry = propset::writeBinary({number("iconidx", 1), number("stringsetidx", 1), number("binidx", 2), number("objectidx", 3),
                                             {propset::kStringType, "creatorid", 0, creator, {}},
                                             {propset::kIntType, "sortindex", static_cast<std::uint32_t>(file.sortIndex), {}, {}},
                                             number("stringindex", 0)});
    dbpf::PackageImage package;
    add(package, kAgeDataType, file.id, propset::writeBinary(ageData));
    add(package, reflist::kType, file.id, reflist::write(links));
    add(package, kCollectionEntryType, file.id, entry);
    if (!file.name.empty()) {
        add(package, kStringTableType, pet::kBreedNameTable,
            str::writeRecord(str::withText(str::StringTable{}, str::textLanguage(), 0, file.name)));
    }
    return dbpf::writeImage(package);
}

void registerBreed(const fs::path& petBreeds, const pet::Breed& pet, const std::string& name, const std::string& creator) {
    writeNew(petBreeds, pet, {.creator = creator, .name = name});
}

pet::Breed savedLook(const PetLook& look, std::uint32_t parts, SavedLook as) {
    constexpr std::uint32_t kBreedParts = 0x3800, kCoatParts = 0x1000, kCoatFur = 1;
    PetLook saved = look;
    setCollars(saved, {});
    if (as == SavedLook::Coat) {
        setFurPieces(saved, {});
        setFurKind(saved, kCoatFur);
        std::erase_if(saved.ageData, [](const propset::Property& p) { return p.name.starts_with("psd") || p.name.starts_with("petbodyoption"); });
    }
    for (propset::Property& p : saved.ageData) {
        if (p.name == "validparts") {
            p.word = as == SavedLook::Breed ? kBreedParts : kCoatParts;
        } else if (p.name == "allowedparts") {
            p.word = parts;
        } else if (as == SavedLook::Coat && (p.name == "numpsd" || p.name == "coatshapemodamt")) {
            p.word = 0;
        } else if (as == SavedLook::Coat && p.name == "coatshapemod") {
            p.text.clear();
        }
    }
    return {std::move(saved.ageData), saved.skeleton};
}

fs::path saveLook(const fs::path& folder, const PetLook& look, std::uint32_t parts, SavedLook as, const std::string& name,
                  const std::string& creator) {
    return writeNew(folder, savedLook(look, parts, as),
                    {.collection = as == SavedLook::Breed ? pet::kBreedCollection : pet::kCoatCollection, .creator = creator, .name = name});
}

void nameBreed(const fs::path& breedFile, std::uint32_t group, const std::string& name) {
    const fs::path file = files::longPath(breedFile);
    std::vector<std::uint8_t> bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), {});
        if (!in) {
            throw std::runtime_error("the breed's file can't be read");
        }
    }
    str::StringTable names;
    dbpf::Package package{std::span<const std::uint8_t>(bytes)};
    dbpf::ResourceKey at{kStringTableType, group == content::packageNameGroup(file) ? kOwnGroup : group, pet::kBreedNameTable, 0};
    if (const auto* found = pet::breedNameEntry(package, file, group)) {
        at = found->key;
        names = str::parse(package.read(*found));
        if (!names.supported) {
            throw std::runtime_error("the breed's names can't be read");
        }
    }
    dbpf::PackageImage image = dbpf::readImage(bytes);
    dbpf::StoredResource named = dbpf::storeResource(at, str::writeRecord(str::withText(names, str::textLanguage(), 0, name)));
    if (const auto old = std::ranges::find(image.resources, at, &dbpf::StoredResource::key); old != image.resources.end()) {
        *old = std::move(named);
    } else {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(std::move(named));
    }
    writeWhole(file, dbpf::writeImage(image));
}

bool isOwnBreed(const fs::path& file) try {
    dbpf::Package package{file};
    bool own = false;
    for (const dbpf::IndexEntry& e : package.entries()) {
        if (e.key.type != kAgeDataType) {
            continue;
        }
        if (scene::ageDataProduct(propset::parse(package.read(e))) != 0u) {
            return false;
        }
        own = true;
    }
    return own;
} catch (const std::exception&) {
    return false;
}

fs::path packBreed(const fs::path& file, const fs::path& folder, const std::string& name, const std::string& description) {
    sims2pack::PackedFile packed;
    packed.name = paths::utf8Text(file.filename());
    packed.type = "sim";
    packed.description = description;
    packed.source = file;
    packed.size = fs::file_size(files::longPath(file));
    dbpf::Package package{file};
    packed.identity = sims2pack::identify(package, content::packageNameGroup(file));
    fs::create_directories(files::longPath(folder));
    const fs::path target = sims2pack::newFile(folder, name, "temp");
    sims2pack::write(target, std::span(&packed, 1), sims2pack::PackKind::Sim);
    return target;
}

bool deleteOwnBreed(const fs::path& folder, const fs::path& file) {
    std::error_code error;
    if (file.extension() != ".package" || !fs::equivalent(file.parent_path(), folder, error) || error || !fs::is_regular_file(file, error) || !isOwnBreed(file)) {
        return false;
    }
    return fs::remove(file, error) && !error;
}

} // namespace ts2::sim
