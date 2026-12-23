#include "scene/pet_breeds.hpp"

#include "formats/dbpf.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <exception>
#include <optional>
#include <string>
#include <system_error>

namespace ts2::scene::pet {

namespace {

constexpr std::uint32_t kCollectionEntry = 0x0C560F39, kResourceList = 0xAC506764, kAgeData = 0xAC598EAC, kCollection = 0x6C4F359D;
constexpr std::uint32_t kBreedsGroup = 0xFF89B128, kBreedsInstance = 0x2000;
constexpr std::size_t kMostFiles = 10000;

std::optional<std::vector<scenegraph::Link>> resourceList(dbpf::Package& package, std::uint32_t instance) {
    const auto& entries = package.entries();
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [&](const dbpf::IndexEntry& e) { return e.key.type == kResourceList && e.key.instance == instance; });
    return it != entries.end() ? std::optional(reflist::parse(package.read(*it))) : std::nullopt;
}

std::optional<Breed> readBreed(dbpf::Package& package, const Wearer& wearer) {
    const auto& entries = package.entries();
    for (const dbpf::IndexEntry& e : entries) {
        if (e.key.type != kCollectionEntry) {
            continue;
        }
        const auto links = resourceList(package, e.key.instance);
        const auto entry = propset::parse(package.read(e));
        const std::uint32_t collection = propset::number(entry, "binidx"), object = propset::number(entry, "objectidx");
        if (!links || collection >= links->size() || object >= links->size()) {
            continue;
        }
        const scenegraph::Link& in = (*links)[collection];
        if (in.type != kCollection || in.group != kBreedsGroup || in.instance != kBreedsInstance) {
            continue;
        }
        const scenegraph::Link& what = (*links)[object];
        const auto data = std::find_if(entries.begin(), entries.end(), [&](const dbpf::IndexEntry& r) {
            return r.key.type == kAgeData && what.type == kAgeData && r.key.instance == what.instance;
        });
        const auto look = data != entries.end() ? resourceList(package, data->key.instance) : std::nullopt;
        if (!look) {
            continue;
        }
        const auto bytes = package.read(*data);
        const auto props = propset::parse(bytes);
        auto properties = propset::readBinary(bytes);
        const std::uint32_t skeleton = propset::number(props, "skeletonkeyidx");
        if (properties && skeleton < look->size() && (propset::number(props, "age") & wearer.age) != 0 &&
            (propset::number(props, "gender") & wearer.gender) != 0 && (propset::number(props, "species") & wearer.species) != 0) {
            return Breed{std::move(*properties), (*look)[skeleton]};
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<Breed> readBreeds(const std::filesystem::path& folder, const Wearer& wearer) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end && files.size() < kMostFiles; it.increment(ec)) {
        if (it->path().extension() == ".package") {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    std::vector<Breed> breeds;
    for (const auto& file : files) {
        try {
            dbpf::Package package{file};
            if (auto breed = readBreed(package, wearer)) {
                breeds.push_back(std::move(*breed));
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    return breeds;
}

} // namespace ts2::scene::pet
