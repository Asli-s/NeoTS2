#include "sim/new_breed.hpp"

#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <format>
#include <fstream>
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
constexpr std::uint32_t kNameTable = 0x258;
constexpr const char* kNullGuid = "00000000-0000-0000-0000-000000000000";

propset::Property number(const char* name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}

void add(dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance, std::span<const std::uint8_t> body) {
    package.dataOrder.push_back(package.resources.size());
    package.resources.push_back(dbpf::storeResource({type, kOwnGroup, instance, 0}, body));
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

std::vector<std::uint8_t> breedPackage(const pet::Breed& pet, const std::string& name, std::uint32_t id, std::int32_t sortIndex) {
    constexpr std::uint32_t kGrownAndElder = 8 | 16, kEitherGender = 1 | 2;
    std::vector<propset::Property> source = pet.ageData;
    for (propset::Property& p : source) {
        // 0 marks what a player made.
        if (p.name == "product") {
            p = number("product", 0);
        }
    }
    const std::map<std::string, std::string> changed{{"age", std::to_string(kGrownAndElder)}, {"gender", std::to_string(kEitherGender)}};
    const dbpf::ResourceKey skeleton{pet.skeleton.type, pet.skeleton.group, pet.skeleton.instance, pet.skeleton.instanceHigh};
    std::vector<dbpf::ResourceKey> references;
    const auto ageData = petAgeData(source, changed, {}, skeleton, references);
    // The age data and the collection entry share one resource list. The entry has no icon and no
    // table of its own, which both point at the empty second place.
    const std::vector<scenegraph::Link> links{pet.skeleton, {}, pet::kBreedCollection, {kAgeDataType, kOwnGroup, id, 0}};
    const auto entry = propset::writeBinary({number("iconidx", 1), number("stringsetidx", 1), number("binidx", 2), number("objectidx", 3),
                                             {propset::kStringType, "creatorid", 0, kNullGuid, {}},
                                             {propset::kIntType, "sortindex", static_cast<std::uint32_t>(sortIndex), {}, {}},
                                             number("stringindex", 0)});
    dbpf::PackageImage package;
    add(package, kAgeDataType, id, propset::writeBinary(ageData));
    add(package, reflist::kType, id, reflist::write(links));
    add(package, kCollectionEntryType, id, entry);
    add(package, kStringTableType, kNameTable, str::writeRecord(str::withText(str::StringTable{}, str::textLanguage(), 0, name)));
    return dbpf::writeImage(package);
}

void registerBreed(const fs::path& petBreeds, const pet::Breed& pet, const std::string& name) {
    std::error_code error;
    fs::create_directories(petBreeds, error);
    std::random_device random;
    std::uint32_t id = 0;
    fs::path file;
    do {
        id = random();
        file = petBreeds / std::format("0x{:08x}.package", id);
    } while (id == 0 || fs::exists(file, error));
    const std::vector<std::uint8_t> bytes = breedPackage(pet, name, id, pet::nextBreedSortIndex(petBreeds));
    // Written beside the file first, so a full disk can't leave a broken breed.
    fs::path written = file;
    written += ".new";
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) {
        fs::rename(written, file, error);
    }
    if (!out || error) {
        std::error_code ignored;
        fs::remove(written, ignored);
        throw std::runtime_error("the breed's file can't be written");
    }
}

} // namespace ts2::sim
