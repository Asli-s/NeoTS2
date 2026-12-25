#include "scene/pet_breeds.hpp"

#include "formats/dbpf.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <system_error>

namespace ts2::scene::pet {

namespace {

constexpr std::uint32_t kCollectionEntry = 0x0C560F39, kResourceList = 0xAC506764, kAgeData = 0xAC598EAC;
constexpr std::size_t kMostFiles = 10000;
constexpr scenegraph::Link kCoatCollection{0x6C4F359D, 0xFF89B156, 0x0FFE4000, 0};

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

struct SortedBreed {
    Breed breed;
    std::int32_t place = 0;
};

std::optional<SortedBreed> readBreed(dbpf::Package& package, const Wearer& wearer, const scenegraph::Link& listedIn) {
    std::optional<SortedBreed> breed;
    eachBreed(package, listedIn, [&](const auto& entry, const dbpf::IndexEntry& data) {
        const auto look = resourceList(package, data.key.instance);
        if (!look) {
            return false;
        }
        const auto bytes = package.read(data);
        const auto props = propset::parse(bytes);
        auto properties = propset::readBinary(bytes);
        const std::uint32_t skeleton = propset::number(props, "skeletonkeyidx");
        if (properties && skeleton < look->size() && (propset::number(props, "age") & wearer.age) != 0 &&
            (propset::number(props, "gender") & wearer.gender) != 0 && (propset::number(props, "species") & wearer.species) != 0) {
            breed = SortedBreed{{std::move(*properties), (*look)[skeleton]}, static_cast<std::int32_t>(propset::number(entry, "sortindex"))};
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

std::vector<SortedBreed> readListed(const std::filesystem::path& folder, const Wearer& wearer, const scenegraph::Link& listedIn) {
    std::vector<SortedBreed> breeds;
    for (const auto& file : breedFiles(folder)) {
        try {
            dbpf::Package package{file};
            if (auto breed = readBreed(package, wearer, listedIn)) {
                breeds.push_back(std::move(*breed));
            }
        } catch (const std::exception&) {
            continue;
        }
    }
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
    return withoutPlaces(readListed(folder, wearer, kBreedCollection));
}

std::vector<Breed> readCoats(const std::filesystem::path& folder, const Wearer& wearer) {
    auto coats = readListed(folder, wearer, kCoatCollection);
    // As every catalog list: what players made comes first, newest first, then the newest pack's.
    const auto product = [](const SortedBreed& s) {
        const auto it = std::ranges::find(s.breed.ageData, "product", &propset::Property::name);
        return it != s.breed.ageData.end() ? it->word : 0;
    };
    std::ranges::stable_sort(coats, [&](const SortedBreed& a, const SortedBreed& b) {
        const std::uint32_t pa = product(a), pb = product(b);
        if (pa != pb) {
            return pa == 0 || (pb != 0 && pb < pa);
        }
        return pa == 0 ? a.place > b.place : a.place < b.place;
    });
    return withoutPlaces(std::move(coats));
}

std::int32_t nextBreedSortIndex(const std::filesystem::path& folder) {
    std::int64_t next = 0;
    for (const auto& file : breedFiles(folder)) {
        try {
            dbpf::Package package{file};
            eachBreed(package, kBreedCollection, [&](const auto& entry, const dbpf::IndexEntry& data) {
                // Product 0 is what players made. The game's own breeds have a pack's number.
                const auto props = propset::parse(package.read(data));
                if (props.contains("product") && propset::number(props, "product") == 0) {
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
