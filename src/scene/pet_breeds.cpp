#include "scene/pet_breeds.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "scene/age_data.hpp"
#include "scene/buy_collections.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/game_sort.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace ts2::scene::pet {

namespace {

constexpr std::uint32_t kCollectionEntry = 0x0C560F39, kResourceList = 0xAC506764, kAgeData = 0xAC598EAC, kNames = 0x53545223;
constexpr std::uint32_t kThisPackage = 0xFFFFFFFF;
constexpr std::size_t kMostFiles = 10000;

std::optional<std::vector<scenegraph::Link>> resourceList(dbpf::Package& package, std::uint32_t instance) {
    const auto& entries = package.entries();
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [&](const dbpf::IndexEntry& e) { return e.key.type == kResourceList && e.key.instance == instance; });
    return it != entries.end() ? std::optional(reflist::parse(package.read(*it))) : std::nullopt;
}

// Calls `use` with the collection entry of each breed or coat `listedIn` holds and the entry of its age
// data, until it returns true.
template <typename Use>
void eachBreed(dbpf::Package& package, const scenegraph::Link& listedIn, Use use) {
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
        if (in.type != listedIn.type || in.group != listedIn.group || in.instance != listedIn.instance) {
            continue;
        }
        const scenegraph::Link& what = (*links)[object];
        const auto data = std::find_if(entries.begin(), entries.end(), [&](const dbpf::IndexEntry& r) {
            return r.key.type == kAgeData && what.type == kAgeData && r.key.instance == what.instance;
        });
        if (data != entries.end() && use(entry, *data)) {
            return;
        }
    }
}

const propset::Property* find(const std::vector<propset::Property>& properties, std::string_view name) {
    const auto it = std::ranges::find(properties, name, &propset::Property::name);
    return it != properties.end() ? &*it : nullptr;
}

bool fits(const std::vector<propset::Property>& ageData, const Wearer& wearer) {
    const auto shares = [&](std::string_view name, std::uint32_t flags) {
        const auto* p = find(ageData, name);
        return p != nullptr && (p->word & flags) != 0;
    };
    return shares("age", wearer.age) && shares("gender", wearer.gender) && shares("species", wearer.species);
}

std::string breedName(dbpf::Package& package, const BreedResources& resources, const std::filesystem::path& file, std::uint32_t group) try {
    const auto* entry = resources.names(file, group);
    if (entry == nullptr) {
        return {};
    }
    const str::StringTable table = str::parse(package.read(*entry));
    const auto texts = table.inLanguage(str::textLanguage());
    return texts.empty() ? std::string() : str::asUtf8(texts.front()->value);
} catch (const std::exception&) {
    return {};
}

std::vector<Breed> readBreedsOf(const std::filesystem::path& file, const Wearer& wearer, const scenegraph::Link& listedIn) {
    dbpf::Package package{file};
    const BreedResources resources(package);
    std::vector<Breed> breeds;
    eachBreed(package, resources, [&](const scenegraph::Link& collection, const auto& entry, const dbpf::IndexEntry& data) {
        if (!sameCollection(collection, listedIn)) {
            return false;
        }
        const auto look = resourceList(package, resources, data.key);
        auto properties = propset::readBinary(package.read(data));
        if (!look || !properties || !fits(*properties, wearer)) {
            return false;
        }
        return breed.has_value();
    });
    return breed;
}

std::vector<std::filesystem::path> breedFiles(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end && files.size() < kMostFiles; it.increment(ec)) {
        if (it->path().extension() == ".package") {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

void sortBreeds(std::vector<Breed>& breeds) {
    gameSort(breeds, [](const Breed& a, const Breed& b) {
        return comesBefore(CatalogPlace{a.product, 0, a.sortIndex}, CatalogPlace{b.product, 0, b.sortIndex});
    });
}

// The game's order of breeds that tie isn't known yet, so they are sorted from their files' order.
std::vector<Breed> readListed(std::span<const std::filesystem::path> files, const Wearer& wearer, const scenegraph::Link& listedIn) {
    std::vector<Breed> breeds;
    for (const auto& file : files) {
        try {
            dbpf::Package package{file};
            if (auto breed = readBreed(package, wearer, listedIn)) {
                breeds.push_back(std::move(*breed));
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    sortBreeds(breeds);
    return breeds;
}

std::vector<Breed> withoutPlaces(std::vector<SortedBreed> sorted) {
    std::vector<Breed> out;
    for (auto& s : sorted) {
        out.push_back(std::move(s.breed));
    }
    return out;
}

} // namespace

std::vector<Breed> readBreeds(const std::filesystem::path& folder, const Wearer& wearer) {
    return readListed(breedFiles(folder), wearer, kBreedCollection);
}

namespace {

struct Kept {
    std::filesystem::path folder;
    std::filesystem::file_time_type changed;
    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> installed;
    std::map<std::array<std::uint32_t, 3>, std::vector<Breed>> breeds;
};

const std::vector<Breed>& keptList(Kept& kept, const std::filesystem::path& folder, const Wearer& wearer,
                                   const scenegraph::Link& listedIn) {
    std::error_code error;
    const auto changed = std::filesystem::last_write_time(folder, error);
    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> installed;
    for (const auto& file : installedBreeds(folder.parent_path(), listedIn)) {
        installed.emplace_back(file, std::filesystem::last_write_time(files::longPath(file), error));
    }
    if (kept.folder != folder || kept.changed != changed || kept.installed != installed) {
        kept = {folder, changed, std::move(installed), {}};
    }
    const auto [at, isNew] = kept.breeds.try_emplace({wearer.age, wearer.gender, wearer.species});
    if (isNew) {
        auto files = breedFiles(folder);
        for (const auto& [file, time] : kept.installed) {
            files.push_back(file);
        }
        at->second = readListed(files, wearer, listedIn);
    }
    return at->second;
}

} // namespace

const std::vector<Breed>& keptBreeds(const std::filesystem::path& folder, const Wearer& wearer) {
    static Kept kept;
    return keptList(kept, folder, wearer, kBreedCollection);
}

const std::vector<Breed>& keptCoats(const std::filesystem::path& folder, const Wearer& wearer) {
    static Kept kept;
    return keptList(kept, folder, wearer, kCoatCollection);
}

scenegraph::Link breedKey(const Breed& breed) {
    return {kAgeData, breed.group, breed.id, 0};
}

std::string breedTag(const Breed& breed) {
    return std::format("{:08x}-{:08x}", breed.group, breed.id);
}

void findInstalledBreeds(const std::filesystem::path& user) {
    (void)installedBreeds(user, kBreedCollection);
}

const dbpf::IndexEntry* breedNameEntry(const dbpf::Package& package, const std::filesystem::path& file, std::uint32_t group) {
    return BreedResources(package).names(file, group);
}

std::vector<Breed> collectionBreeds(std::span<const Breed> breeds, const BuyCollection& collection) {
    std::vector<Breed> listed;
    for (const auto& item : collection.items) {
        const auto breed = std::ranges::find(breeds, item.resource, breedKey);
        if (item.kind == CollectionItem::Kind::Resource && breed != breeds.end()) {
            listed.push_back(*breed);
            listed.back().sortIndex = item.sortIndex;
        }
    }
    sortBreeds(listed);
    return listed;
}

const Breed* randomBreed(std::span<const Breed> breeds, const Wearer& wearer, OutfitRandom& random) {
    std::vector<const Breed*> fitting;
    for (const Breed& breed : breeds) {
        if (fits(breed.ageData, wearer)) {
            fitting.push_back(&breed);
        }
    }
    return fitting.empty() ? nullptr : fitting[random.below(static_cast<std::uint32_t>(fitting.size()))];
}

std::vector<Breed> readCoats(const std::filesystem::path& folder, const Wearer& wearer) {
    return readListed(breedFiles(folder), wearer, kCoatCollection);
}

std::int32_t nextBreedSortIndex(const std::filesystem::path& folder, const scenegraph::Link& collection) {
    std::int64_t next = 0;
    for (const auto& file : breedFiles(folder)) {
        try {
            dbpf::Package package{file};
            eachBreed(package, BreedResources(package), [&](const scenegraph::Link& in, const auto& entry, const dbpf::IndexEntry& data) {
                // Product 0 is what players made. The game's own breeds have a pack's number.
                if (sameCollection(in, collection) && ageDataProduct(propset::parse(package.read(data))) == 0u) {
                    const auto place = static_cast<std::int32_t>(propset::number(entry, "sortindex"));
                    next = std::max(next, std::int64_t{place} + 1);
                }
                return false;
            });
        } catch (const std::exception&) {
            continue;
        }
    }
    return static_cast<std::int32_t>(std::min<std::int64_t>(next, std::numeric_limits<std::int32_t>::max()));
}

} // namespace ts2::scene::pet
