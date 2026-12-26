#include "scene/pet_breeds.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/long_path.hpp"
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
#include <format>
#include <iterator>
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

class BreedResources {
public:
    explicit BreedResources(const dbpf::Package& package) {
        for (const dbpf::IndexEntry& e : package.entries()) {
            const bool isNames = e.key.type == kNames && e.key.instance == kBreedNameTable, isAgeData = e.key.type == kAgeData;
            if (!isNames && !isAgeData && e.key.type != kResourceList) {
                continue;
            }
            byGroup_.try_emplace(dbpf::ResourceKey{e.key.type, e.key.group, e.key.instance, 0}, &e);
            anyGroup_.try_emplace(dbpf::ResourceKey{e.key.type, 0, e.key.instance, 0}, &e);
            nameTables_ += isNames ? 1 : 0;
            ageData_ += isAgeData ? 1 : 0;
        }
    }

    // The resource with this type and instance. A merged package can have several, and the one in `group` wins.
    const dbpf::IndexEntry* find(std::uint32_t type, std::uint32_t group, std::uint32_t instance) const {
        const auto* own = in(byGroup_, type, group, instance);
        return own != nullptr ? own : in(anyGroup_, type, 0, instance);
    }

    const dbpf::IndexEntry* names(const std::filesystem::path& file, std::uint32_t group) const {
        const auto* own = in(byGroup_, kNames, group, kBreedNameTable);
        if (own == nullptr && content::packageNameGroup(file) == group) {
            own = in(byGroup_, kNames, kThisPackage, kBreedNameTable);
        }
        return own == nullptr && nameTables_ == 1 && ageData_ == 1 ? in(anyGroup_, kNames, 0, kBreedNameTable) : own;
    }

private:
    using Entries = std::unordered_map<dbpf::ResourceKey, const dbpf::IndexEntry*, dbpf::ResourceKeyHash>;
    static const dbpf::IndexEntry* in(const Entries& entries, std::uint32_t type, std::uint32_t group, std::uint32_t instance) {
        const auto found = entries.find(dbpf::ResourceKey{type, group, instance, 0});
        return found != entries.end() ? found->second : nullptr;
    }

    Entries byGroup_, anyGroup_;
    std::size_t nameTables_ = 0, ageData_ = 0;
};

std::optional<std::vector<scenegraph::Link>> resourceList(dbpf::Package& package, const BreedResources& resources, const dbpf::ResourceKey& of) {
    const auto* entry = resources.find(kResourceList, of.group, of.instance);
    return entry != nullptr ? std::optional(reflist::parse(package.read(*entry))) : std::nullopt;
}

bool sameCollection(const scenegraph::Link& a, const scenegraph::Link& b) {
    return a.type == b.type && a.group == b.group && a.instance == b.instance;
}

// Calls `use` with the collection each breed or coat is in, its collection entry and the entry of its age
// data, until it returns true.
template <typename Use>
void eachBreed(dbpf::Package& package, const BreedResources& resources, Use use) {
    for (const dbpf::IndexEntry& e : package.entries()) {
        if (e.key.type != kCollectionEntry) {
            continue;
        }
        const auto links = resourceList(package, resources, e.key);
        const auto entry = propset::parse(package.read(e));
        const std::uint32_t collection = propset::number(entry, "binidx"), object = propset::number(entry, "objectidx");
        if (!links || collection >= links->size() || object >= links->size()) {
            continue;
        }
        const scenegraph::Link& what = (*links)[object];
        const auto* data = what.type == kAgeData ? resources.find(kAgeData, what.group, what.instance) : nullptr;
        if (data != nullptr && use((*links)[collection], entry, *data)) {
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
        const auto* skeleton = find(*properties, "skeletonkeyidx");
        const std::uint32_t at = skeleton != nullptr ? skeleton->word : 0;
        if (at >= look->size()) {
            return false;
        }
        const auto* product = find(*properties, "product");
        const auto* creator = find(*properties, "creatorid");
        Breed& breed = breeds.emplace_back();
        breed.file = file;
        breed.skeleton = (*look)[at];
        breed.id = data.key.instance;
        breed.group = data.key.group == kThisPackage ? content::packageNameGroup(file) : data.key.group;
        breed.creator = creator != nullptr ? creator->text : std::string();
        breed.product = product != nullptr && !madeByPlayer(breed.creator) ? product->word : 0;
        breed.custom = madeByPlayer(breed.creator) || (product != nullptr && product->word == 0);
        breed.name = breedName(package, resources, file, breed.group);
        breed.sortIndex = sortIndexOf(entry);
        breed.collection = listedIn;
        breed.ageData = std::move(*properties);
        return false;
    });
    return breeds;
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
            for (Breed& breed : readBreedsOf(file, wearer, listedIn)) {
                if (const auto same = std::ranges::find(breeds, breedKey(breed), breedKey); same != breeds.end()) {
                    *same = std::move(breed);
                } else {
                    breeds.push_back(std::move(breed));
                }
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    sortBreeds(breeds);
    return breeds;
}

bool installedWhereRead(const std::filesystem::path& user, const std::filesystem::path& file) {
    const auto inUser = file.lexically_relative(user);
    if (inUser.empty()) {
        return false;
    }
    std::string first = diag::utf8(*inUser.begin());
    std::ranges::transform(first, first.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return first == "downloads" || (first == "savedsims" && std::distance(inUser.begin(), inUser.end()) == 2);
}

struct Installed {
    bool breeds = false, coats = false;
};

// What each installed package holds. Those of custom Sims have age data too, so each is opened once to tell
// them apart.
struct InstalledPackages {
    std::mutex lock;
    std::map<std::filesystem::path, Installed> byFile;
    std::uint64_t choice = 0;
};
InstalledPackages& installedPackages() {
    static InstalledPackages packages;
    return packages;
}

Installed whatIsIn(const std::filesystem::path& file) try {
    dbpf::Package package{file};
    Installed holds;
    eachBreed(package, BreedResources(package), [&](const scenegraph::Link& collection, const auto&, const dbpf::IndexEntry&) {
        holds.breeds = holds.breeds || sameCollection(collection, kBreedCollection);
        holds.coats = holds.coats || sameCollection(collection, kCoatCollection);
        return holds.breeds && holds.coats;
    });
    return holds;
} catch (const std::exception&) {
    return {};
}

std::vector<std::filesystem::path> installedBreeds(const std::filesystem::path& user, const scenegraph::Link& listedIn) {
    std::vector<std::filesystem::path> files;
    InstalledPackages& packages = installedPackages();
    const std::lock_guard lock(packages.lock);
    if (const auto now = content::downloadsChoice(); packages.choice != now) {
        packages.byFile.clear();
        packages.choice = now;
    }
    for (auto& file : content::downloadsWith(kAgeData)) {
        if (!installedWhereRead(user, file)) {
            continue;
        }
        const auto [found, isNew] = packages.byFile.try_emplace(file);
        if (isNew) {
            found->second = whatIsIn(file);
        }
        if (listedIn.group == kCoatCollection.group ? found->second.coats : found->second.breeds) {
            files.push_back(std::move(file));
        }
    }
    return files;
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
    auto files = breedFiles(folder);
    std::ranges::move(installedBreeds(folder.parent_path(), collection), std::back_inserter(files));
    for (const auto& file : files) {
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
