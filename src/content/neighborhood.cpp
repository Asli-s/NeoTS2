#include "content/neighborhood.hpp"

#include "content/family_friends.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/famt.hpp"
#include "formats/hash.hpp"
#include "formats/image.hpp"
#include "formats/lot_description.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "formats/str.hpp"
#include "formats/swaf.hpp"
#include "paths/names.hpp"

#include <exception>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_set>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

// The record's first 16 values. Missing ones are 0.
std::array<std::int16_t, 16> firstValues(const ngbh::Neighborhood& record) {
    std::array<std::int16_t, 16> values{};
    std::copy_n(record.values.begin(), std::min(record.values.size(), values.size()), values.begin());
    return values;
}

constexpr std::uint32_t kCatalogStrings = 0x43545353;

// Each neighborhood package's id in the game's list of a Neighborhoods folder, by listedKey.
std::map<std::string, std::int32_t> listedIds(const fs::path& neighborhoods);
std::string listedKey(const fs::path& package);

void addBusiness(Neighborhood& hood, dbpf::Package& package, const dbpf::IndexEntry& entry) {
    auto& business = hood.businesses[static_cast<std::int32_t>(entry.key.instance)];
    try {
        business = business::parse(package.read(entry));
    } catch (const std::exception& ex) {
        hood.problems.push_back("business of lot " + std::to_string(entry.key.instance) + ": " + ex.what());
    }
}

// Reads the businesses of the lots a package places. One left behind by a bulldozed lot is not the
// business of a lot that got the same id later.
void addBusinesses(Neighborhood& hood, dbpf::Package& package) {
    std::set<std::uint32_t> placed;
    for (const auto& e : package.entries()) {
        if (e.key.type == nhood::kLotDescriptionType) {
            placed.insert(e.key.instance);
        }
    }
    for (const auto& e : package.entries()) {
        if (e.key.type == business::kType && placed.contains(e.key.instance)) {
            addBusiness(hood, package, e);
        }
    }
}

// Reads the names of the households and of the outing groups from the main package's string tables.
void addNames(Neighborhood& hood, dbpf::Package& package) {
    constexpr std::uint32_t kGroupNames = 0x1F4;
    for (const auto& e : package.entries()) {
        if (e.key.type != types::kStringTable || (e.key.instance != kGroupNames && !hood.families.contains(e.key.instance))) {
            continue;
        }
        try {
            const auto table = str::parse(package.read(e));
            const auto texts = table.inLanguage(str::textLanguage());
            if (hood.families.contains(e.key.instance) && !texts.empty()) {
                hood.familyNames[e.key.instance] = texts.front()->value;
            }
            if (e.key.instance == kGroupNames) {
                for (const auto* text : texts) {
                    hood.groupNames.push_back(text->value);
                }
            }
        } catch (const std::exception& ex) {
            hood.problems.push_back("names " + std::to_string(e.key.instance) + ": " + ex.what());
        }
    }
}

std::optional<weather::Weather> weatherIn(const fs::path& path, const dbpf::ResourceKey& key) {
    try {
        dbpf::Package package{path};
        for (const auto& e : package.entries()) {
            if (e.key == key) {
                return weather::parse(package.read(e));
            }
        }
    } catch (const std::exception&) {
        // A package that can't be read has no season.
    }
    return std::nullopt;
}

} // namespace

std::optional<weather::Weather> neighborhoodWeather(const fs::path& path) {
    return weatherIn(path, weather::kNeighborhoodKey);
}

weather::Weather lotWeather(const fs::path& lotPackage, const std::array<std::int32_t, 4>& seasons, bool home) {
    using weather::Weather;
    constexpr std::int32_t kSummer = 1, kSeasonLength = 5, kFirstDaysInSummer = 1;
    const auto seasonOf = [&](std::int32_t quadrant) {
        const bool known = quadrant >= 0 && static_cast<std::size_t>(quadrant) < seasons.size();
        const std::int32_t season = known ? seasons[static_cast<std::size_t>(quadrant)] : kSummer;
        return season >= 0 && static_cast<std::size_t>(season) < seasons.size() ? season : kSummer;
    };
    std::optional<Weather> saved = weatherIn(lotPackage, weather::kLotKey);
    if (!saved || saved->version == 0) {
        saved.emplace();
        saved->values.fill(0);
        saved->values[Weather::kSeasonDaysStandard] = seasonOf(0) == kSummer ? kFirstDaysInSummer : kSeasonLength;
    }
    saved->values[Weather::kSeason] = home ? seasonOf(saved->values[Weather::kSeasonQuadrant]) : kSummer;
    return *saved;
}

fs::path neighborhoodOfLot(const fs::path& lotPackage) {
    return lotPackage.parent_path().parent_path();
}

std::optional<std::int32_t> lotNumber(const fs::path& lotPackage) {
    const std::string stem = diag::utf8(lotPackage.stem());
    const auto at = stem.rfind("_Lot");
    if (at == std::string::npos || at + 4 >= stem.size() || stem.size() - at - 4 > 9) {
        return std::nullopt;
    }
    std::int32_t n = 0;
    for (std::size_t i = at + 4; i < stem.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(stem[i]))) {
            return std::nullopt;
        }
        n = n * 10 + (stem[i] - '0');
    }
    return n;
}

std::optional<tga::Pixels> householdPicture(const fs::path& neighborhood, std::uint32_t family) {
    constexpr std::uint32_t kFamilyPictureType = 0x8C3CE95A;
    const auto file = neighborhood / "Thumbnails" / (neighborhood.filename().u8string() + u8"_FamilyThumbnails.package");
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        return std::nullopt;
    }
    try {
        dbpf::Package pictures(file);
        for (const auto& entry : pictures.entries()) {
            if (entry.key.type == kFamilyPictureType && entry.key.instance == family) {
                auto picture = image::decode(pictures.read(entry));
                return picture && picture->width > 0 && picture->height > 0 ? std::move(picture) : std::nullopt;
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("a household's picture can't be read: ") + ex.what());
    }
    return std::nullopt;
}

std::vector<fs::path> characterFiles(const fs::path& neighborhood) {
    std::vector<fs::path> files;
    const fs::path folder = neighborhood / "Characters";
    if (!fs::is_directory(folder)) {
        return files;
    }
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        const auto& entry = *it;
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".package") {
            continue;
        }
        // Finder writes AppleDouble metadata beside files copied to some volumes. It uses `._`
        // names and the AppleDouble magic, but a TS2 package with only one of those is kept. The
        // name is checked as stored, since converting it to text throws on Windows when it holds
        // characters the system's code page lacks.
        const fs::path file = entry.path().filename();
        const auto& name = file.native();
        if (name.size() >= 2 && name[0] == '.' && name[1] == '_') {
            std::array<char, 4> magic{};
            std::ifstream input(entry.path(), std::ios::binary);
            input.read(magic.data(), magic.size());
            if (magic == std::array<char, 4>{0x00, 0x05, 0x16, 0x07}) {
                diag::warnOnce("characters: AppleDouble metadata is left out: " + diag::utf8(entry.path().filename()));
                continue;
            }
        }
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::optional<std::uint32_t> portraitImage(std::int16_t lifeStage, bool youngAdult) {
    // Each portrait's instance is its life stage's flag.
    if (youngAdult && lifeStage == 19) {
        return 0x40;
    }
    switch (lifeStage) {
    case 1: return 0x20;  // baby
    case 2: return 0x01;  // toddler
    case 3: return 0x02;  // child
    case 16: return 0x04; // teen
    case 19: return 0x08; // adult
    case 51: return 0x10; // elder
    default: return std::nullopt;
    }
}

std::uint32_t localGroupFor(const fs::path& package) {
    std::string name = package.stem().string();
    for (char& c : name) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return hash::groupId(name);
}

std::size_t addCharacters(ResourceIndex& index, const fs::path& neighborhood) {
    const auto files = characterFiles(neighborhood);
    for (const auto& file : files) {
        try {
            index.addPackage(file, localGroupFor(file));
        } catch (const std::exception& e) {
            throw std::runtime_error("the Sim's file " + paths::utf8Text(file) + " can't be read (" + e.what() + ")");
        }
    }
    return files.size();
}

fs::path neighborhoodPackage(const fs::path& neighborhood) {
    // Joined as a path, since converting the folder name to text throws on Windows when it holds
    // characters the system's code page lacks.
    fs::path file = neighborhood.filename();
    file += "_Neighborhood.package";
    return neighborhood / file;
}

// Reads a lot description into the neighborhood's lot tables. False when it can't be read.
bool addLot(Neighborhood& hood, dbpf::Package& package, const dbpf::IndexEntry& e) {
    constexpr std::uint32_t kBeachLot = 0x80, kMovedOutOf = 8, kVisited = 0x40;
    try {
        const auto description = nhood::parseLotDescription(package.read(e));
        const auto id = static_cast<std::int32_t>(e.key.instance);
        hood.lotTypes[id] = description.type;
        hood.lotNames[id] = description.name;
        hood.lotOwners[id] = description.owner;
        if ((description.flags & kVisited) != 0) {
            hood.visitedLots.insert(id);
        }
        hood.lotHobbies[id] = description.hobbies;
        hood.lotStandings[id] = {description.standing, description.standingKept};
        if (description.building != 0) {
            hood.lotBuildings[id] = static_cast<std::int32_t>(description.building);
        }
        if (!description.roomLightPercents.empty()) {
            hood.lotRoomLights[id] = description.roomLightPercents;
        }
        for (const auto& t : description.tenants) {
            hood.apartments[id].push_back({t.lot, t.family, t.controlRoom, t.roommate});
        }
        hood.lotShapes[id] = {description.width, description.depth,
                              (description.flags & kBeachLot) != 0 ? std::optional<std::uint8_t>(description.ownFacing) : std::nullopt,
                              description.x, description.y, description.facing, description.ownFacing, description.roadSides,
                              (description.flags & kMovedOutOf) != 0};
        return true;
    } catch (const std::exception& ex) {
        hood.problems.push_back("lot " + std::to_string(e.key.instance) + ": " + ex.what());
        return false;
    }
}

// Adds the lots each sub-neighborhood package of the folder places (<folder>_Suburb001.package and
// the like), each tied to the neighborhood that package names.
void addSubNeighborhoodLots(Neighborhood& hood, const fs::path& mainPackage, const std::map<std::string, std::int32_t>& listed) {
    const fs::path folder = mainPackage.parent_path();
    const std::string prefix = diag::utf8(folder.filename()) + "_";
    std::error_code ec;
    std::vector<fs::path> packages;
    for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        const std::string stem = diag::utf8(it->path().stem());
        if (it->path().extension() == ".package" && stem.rfind(prefix, 0) == 0 && it->path() != mainPackage) {
            packages.push_back(it->path());
        }
    }
    std::sort(packages.begin(), packages.end());
    for (const auto& path : packages) {
        try {
            dbpf::Package package{path};
            std::vector<std::int32_t> lots;
            std::optional<std::int32_t> id;
            std::optional<ngbh::Neighborhood> record;
            for (const auto& e : package.entries()) {
                if (e.key.type == nhood::kLotDescriptionType && addLot(hood, package, e)) {
                    lots.push_back(static_cast<std::int32_t>(e.key.instance));
                } else if (e.key.type == nhoodid::kType) {
                    id = nhoodid::parse(package.read(e)).id;
                } else if (e.key.type == types::kNeighborhoodRecord) {
                    // A broken record is left out alone, the package's lots still read.
                    try {
                        record = ngbh::parse(package.read(e));
                    } catch (const std::exception& ex) {
                        hood.problems.push_back(diag::utf8(path.filename()) + ": " + ex.what());
                    }
                }
            }
            addBusinesses(hood, package);
            if (const auto it = listed.find(listedKey(path)); id && it != listed.end()) {
                id = it->second;
            }
            if (id) {
                hood.subPackages.emplace(*id, path);
            }
            if (id && record) {
                hood.recordValues[*id] = firstValues(*record);
            }
            for (const std::int32_t lot : lots) {
                if (id) {
                    hood.lotNeighborhoods[lot] = *id;
                }
                // The sub-neighborhood's own record keeps the inventories of the lots it places.
                if (record && hood.record) {
                    if (const auto it = record->lots.find(lot); it != record->lots.end()) {
                        hood.record->lots[lot] = it->second;
                    }
                }
            }
        } catch (const std::exception& ex) {
            hood.problems.push_back(diag::utf8(path.filename()) + ": " + ex.what());
        }
    }
}

Neighborhood loadNeighborhood(const fs::path& neighborhoodPackage) {
    dbpf::Package package{neighborhoodPackage};
    Neighborhood hood;
    const fs::path lots = neighborhoodPackage.parent_path() / "Lots";
    const std::string prefix = diag::utf8(neighborhoodPackage.parent_path().filename()) + "_Lot";
    std::error_code ec;
    for (fs::directory_iterator it(lots, ec), end; it != end; it.increment(ec)) {
        const std::string stem = diag::utf8(it->path().stem());
        if (it->path().extension() == ".package" && stem.rfind(prefix, 0) == 0) {
            if (const auto n = lotNumber(it->path())) {
                hood.lotIds.insert(*n);
            }
        }
    }
    addBusinesses(hood, package);
    std::vector<std::int32_t> mainLots;
    for (const auto& e : package.entries()) {
        if (e.key.type == types::kSimDescription) {
            const auto id = static_cast<std::int16_t>(e.key.instance);
            hood.neighborIds.insert(id);
            try {
                const std::vector<std::uint8_t> bytes = package.read(e);
                auto s = sdsc::parse(bytes);
                hood.neighbors[id] = Neighbor{s.guid, std::move(s.personData), {}};
                if (auto record = sdsc::readUpgradedRecord(bytes)) {
                    hood.neighbors[id].relationshipList = std::move(record->relationships);
                    hood.neighbors[id].relationshipListRead = true;
                }
            } catch (const std::exception& ex) {
                hood.problems.push_back("neighbor " + std::to_string(id) + ": " + ex.what());
            }
        } else if (e.key.type == types::kFamilyTies) {
            try {
                for (auto& s : famt::parse(package.read(e)).sims) {
                    hood.familyTies[s.sim] = std::move(s.ties);
                }
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("family ties: ") + ex.what());
            }
        } else if (e.key.type == types::kSimRelationship) {
            const auto from = static_cast<std::int16_t>(e.key.instance >> 16);
            const auto to = static_cast<std::int16_t>(e.key.instance & 0xFFFF);
            try {
                auto rel = srel::parse(package.read(e));
                hood.relationshipsWithExtraBytes += rel.extraBytes != 0 ? 1 : 0;
                hood.relationships[{from, to}] = std::move(rel.values);
            } catch (const std::exception& ex) {
                hood.problems.push_back("relationship " + std::to_string(from) + " -> " + std::to_string(to) +
                                        ": " + ex.what());
            }
        } else if (e.key.type == nhood::kLotDescriptionType) {
            if (addLot(hood, package, e)) {
                mainLots.push_back(static_cast<std::int32_t>(e.key.instance));
            }
        } else if (e.key.type == lotrecords::kGroupCounterType) {
            try {
                hood.nextGroupNumber = lotrecords::readGroupCounter(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("next group number: ") + ex.what());
            }
        } else if (e.key.type == lotrecords::kShortRecordType) {
            try {
                hood.nextNeighborId = lotrecords::readShortRecord(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("next neighbor id: ") + ex.what());
            }
        } else if (e.key.type == nhoodid::kType) {
            try {
                hood.identity = nhoodid::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("neighborhood id: ") + ex.what());
            }
        } else if (e.key == weather::kNeighborhoodKey) {
            try {
                hood.weather = weather::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("weather: ") + ex.what());
            }
        } else if (e.key.type == types::kDataTables) {
            const auto id = static_cast<std::int16_t>(e.key.instance);
            try {
                hood.dataTables[id] = datatables::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back("data tables of " + std::to_string(id) + ": " + ex.what());
            }
        } else if (e.key.type == types::kFamily) {
            try {
                hood.families[e.key.instance] = fami::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back("family " + std::to_string(e.key.instance) + ": " + ex.what());
            }
        } else if (e.key.type == types::kNeighborhoodRecord) {
            try {
                hood.record = ngbh::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back(std::string("neighborhood record: ") + ex.what());
            }
        } else if (e.key.type == types::kSimDna) {
            const auto id = static_cast<std::int16_t>(e.key.instance);
            try {
                hood.dna[id] = propset::parse(package.read(e));
            } catch (const std::exception& ex) {
                hood.problems.push_back("DNA of " + std::to_string(id) + ": " + ex.what());
            }
        } else if (e.key.type == types::kWantsAndFears) {
            const auto id = static_cast<std::int16_t>(e.key.instance);
            try {
                auto w = swaf::parse(package.read(e));
                hood.wantsWithExtraBytes += w.extraBytes != 0 ? 1 : 0;
                hood.wants[id] = std::move(w);
            } catch (const std::exception& ex) {
                hood.problems.push_back("wants of " + std::to_string(id) + ": " + ex.what());
            }
        }
    }
    dropUnlistedRelationships(hood.relationships, [&](std::int16_t from) -> const std::vector<std::uint32_t>* {
        const auto sim = hood.neighbors.find(from);
        return sim != hood.neighbors.end() && sim->second.relationshipListRead ? &sim->second.relationshipList : nullptr;
    });
    // An unreadable Sim description may be any family's member, so then every member stays.
    if (hood.neighbors.size() == hood.neighborIds.size()) {
        std::unordered_set<std::uint32_t> sims;
        for (const auto& [id, sim] : hood.neighbors) {
            sims.insert(sim.guid);
        }
        std::erase_if(hood.families, [&](auto& family) {
            const bool left = !fami::keepExistingMembers(family.first, family.second, sims);
            if (left) {
                hood.emptyFamilies.insert(family.first);
            }
            return left;
        });
    }
    const auto listed = listedIds(neighborhoodPackage.parent_path().parent_path());
    if (hood.identity) {
        if (const auto it = listed.find(listedKey(neighborhoodPackage)); it != listed.end()) {
            hood.identity->id = it->second;
        }
        for (const std::int32_t lot : mainLots) {
            hood.lotNeighborhoods[lot] = hood.identity->id;
        }
        if (hood.record) {
            hood.recordValues[hood.identity->id] = firstValues(*hood.record);
        }
    }
    addSubNeighborhoodLots(hood, neighborhoodPackage, listed);
    addNames(hood, package);
    return hood;
}

std::map<std::uint32_t, fami::Family> loadFamilies(dbpf::Package& package) {
    std::map<std::uint32_t, fami::Family> families;
    std::unordered_set<std::uint32_t> sims;
    bool allRead = true;
    for (const auto& e : package.entries()) {
        if (e.key.type == types::kFamily) {
            families[e.key.instance] = fami::parse(package.read(e));
        } else if (e.key.type == types::kSimDescription) {
            try {
                sims.insert(sdsc::parse(package.read(e)).guid);
            } catch (const std::exception&) {
                allRead = false;
            }
        }
    }
    if (allRead) {
        std::erase_if(families, [&](auto& family) { return !fami::keepExistingMembers(family.first, family.second, sims); });
    }
    return families;
}

NeighborhoodEntry neighborhoodEntry(const fs::path& folder) {
    NeighborhoodEntry n;
    n.folder = folder;
    n.thumbnail = folder / (folder.filename().u8string() + u8"_Neighborhood.png");
    try {
        dbpf::Package p{neighborhoodPackage(folder)};
        for (const auto& e : p.entries()) {
            if (e.key.type == kCatalogStrings) {  // the name first
                const auto table = str::parse(p.read(e));
                const auto names = table.inLanguage(str::textLanguage());
                if (!names.empty()) {
                    n.name = names.front()->value;
                }
                if (names.size() > 1) {
                    n.description = names[1]->value;
                }
                break;
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("neighborhoods: a neighborhood is listed without its name: ") + ex.what());
    }
    return n;
}

std::vector<NeighborhoodEntry> listNeighborhoods(const fs::path& neighborhoods) {
    std::vector<NeighborhoodEntry> out;
    if (!fs::is_directory(neighborhoods)) {
        return out;
    }
    std::error_code ec;
    for (fs::directory_iterator it(neighborhoods, ec), end; it != end; it.increment(ec)) {
        const auto& item = *it;
        const fs::path package = neighborhoodPackage(item.path());
        if (!item.is_directory(ec) || item.path().filename() == "Tutorial" || !fs::exists(package, ec)) {
            continue;
        }
        out.push_back(neighborhoodEntry(item.path()));
    }
    const auto upper = [](const fs::path& folder) {
        std::string name = folder.filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return name;
    };
    std::sort(out.begin(), out.end(), [&](const NeighborhoodEntry& a, const NeighborhoodEntry& b) { return upper(a.folder) < upper(b.folder); });
    return out;
}

namespace {

// The entries of a folder in the order Windows lists them on NTFS: by name, letters compared as capitals.
std::vector<fs::directory_entry> listedInNameOrder(const fs::path& folder) {
    std::vector<fs::directory_entry> entries;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        entries.push_back(entry);
    }
    const auto capitals = [](const fs::directory_entry& e) {
        std::string name = e.path().filename().string();
        for (char& c : name) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return name;
    };
    std::sort(entries.begin(), entries.end(), [&](const auto& a, const auto& b) { return capitals(a) < capitals(b); });
    return entries;
}

std::optional<nhoodid::NeighborhoodId> identityIn(dbpf::Package& package) {
    for (const auto& e : package.entries()) {
        if (e.key.type == nhoodid::kType) {
            return nhoodid::parse(package.read(e));
        }
    }
    return std::nullopt;
}

// A neighborhood package's name in the game's language, empty when it can't be read.
std::string nameIn(dbpf::Package& package) {
    for (const auto& e : package.entries()) {
        if (e.key.type == kCatalogStrings) {
            try {
                const auto table = str::parse(package.read(e));
                const auto texts = table.inLanguage(str::textLanguage());
                return texts.empty() ? std::string{} : texts.front()->value;
            } catch (const std::exception&) {
                return {};
            }
        }
    }
    return {};
}

struct Listed {
    fs::path package;
    nhoodid::NeighborhoodId identity;
    std::string name;
};

// The records in neighborhoodRecords' order, with the ids their files have.
std::vector<Listed> listedPackages(const fs::path& neighborhoods, bool names) {
    // A limit on packages opened, so a cluttered folder can't stall a lot's loading.
    constexpr std::size_t kMaxPackages = 1024;
    std::vector<Listed> found;
    std::error_code ec;
    std::size_t opened = 0;
    try {
        for (const auto& folder : listedInNameOrder(neighborhoods)) {
            if (!folder.is_directory(ec)) {
                continue;
            }
            for (const auto& item : listedInNameOrder(folder.path())) {
                if (item.path().extension() != ".package" || !item.is_regular_file(ec)) {
                    continue;
                }
                if (++opened > kMaxPackages) {
                    std::reverse(found.begin(), found.end());
                    return found;
                }
                try {
                    dbpf::Package package{item.path()};
                    if (auto identity = identityIn(package)) {
                        found.push_back({item.path(), std::move(*identity), names ? nameIn(package) : std::string{}});
                    }
                } catch (const std::exception& ex) {
                    diag::warnOnce(std::string("neighborhoods: a broken package is left out of the list: ") + ex.what());
                }
            }
        }
    } catch (const std::exception&) {  // a folder that can't be listed: what was found so far
    }
    std::reverse(found.begin(), found.end());
    return found;
}

// Gives the records the ids the game's neighborhood list gives them. A record whose id is -1, or 0
// outside the tutorial, or already taken by an earlier record, takes the next number of a count
// that starts at 1, again and again until the number is free. Pack neighborhoods ship with ids
// the base game's already use: Desiderata Valley's 1 becomes 4 next to the base game's 1 to 3 and
// Riverblossom Hills' 5.
void numberAsTheGameDoes(std::vector<Listed>& records) {
    std::set<std::uint32_t> taken;
    std::int32_t next = 1;
    for (Listed& r : records) {
        std::int32_t& id = r.identity.id;
        if (id == -1 || (id == 0 && r.identity.prefix != "Tutorial")) {
            id = next++;
        }
        while (taken.contains(static_cast<std::uint32_t>(id))) {
            id = next++;
        }
        taken.insert(static_cast<std::uint32_t>(id));
    }
}

std::vector<Listed> listedRecords(const fs::path& neighborhoods, bool names) {
    std::vector<Listed> records = listedPackages(neighborhoods, names);
    numberAsTheGameDoes(records);
    return records;
}

std::string listedKey(const fs::path& package) {
    std::string key = diag::utf8(package.parent_path().filename()) + "/" + diag::utf8(package.filename());
    for (char& c : key) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return key;
}

std::map<std::string, std::int32_t> listedIds(const fs::path& neighborhoods) {
    std::map<std::string, std::int32_t> out;
    for (const Listed& r : listedRecords(neighborhoods, false)) {
        out.emplace(listedKey(r.package), r.identity.id);
    }
    return out;
}

} // namespace

std::optional<nhoodid::NeighborhoodId> neighborhoodIdentity(const fs::path& neighborhoodPackage) {
    std::optional<nhoodid::NeighborhoodId> identity;
    {
        dbpf::Package package{neighborhoodPackage};
        identity = identityIn(package);
    }
    if (identity) {
        const auto listed = listedIds(neighborhoodPackage.parent_path().parent_path());
        if (const auto it = listed.find(listedKey(neighborhoodPackage)); it != listed.end()) {
            identity->id = it->second;
        }
    }
    return identity;
}

std::vector<nhoodid::NeighborhoodId> neighborhoodRecords(const fs::path& neighborhoods, std::map<std::int32_t, std::string>* names) {
    std::vector<nhoodid::NeighborhoodId> out;
    for (Listed& r : listedRecords(neighborhoods, names != nullptr)) {
        if (names != nullptr) {
            names->insert_or_assign(r.identity.id, std::move(r.name));
        }
        out.push_back(std::move(r.identity));
    }
    return out;
}

std::map<std::int32_t, nhoodid::NeighborhoodId> neighborhoodIds(const fs::path& neighborhoods) {
    std::map<std::int32_t, nhoodid::NeighborhoodId> out;
    for (auto& record : neighborhoodRecords(neighborhoods)) {
        out.try_emplace(record.id, std::move(record));
    }
    return out;
}

} // namespace ts2::content
