#include "sim/hood_first_load.hpp"

#include "content/neighborhood.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighbor_remap.hpp"
#include "formats/objd.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "paths/any_case.hpp"
#include "sim/character_file.hpp"
#include "sim/made_household.hpp"
#include "sim/sub_neighborhood.hpp"
#include "sim/template_households.hpp"
#include "sim/template_lots.hpp"
#include "sim/template_sims.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace ts2::sim {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kSuburb = 4, kEveryNeighborhood = 4;
constexpr std::size_t kHouseholdNumber = 0x3D, kGender = 0x41, kSpecies = 0xBA;  // person data
constexpr std::uint32_t kGroupBase = 0x6F000000;
// The game's sub-neighborhood files are numbered from 001 to 999.
constexpr int kMostSubNeighborhoods = 999;
// Neighborhood numbers and lot ids past these come only from broken files.
constexpr std::int32_t kMostHoodNumbers = 1 << 20;
constexpr std::uint32_t kMostLotIds = 1 << 16;
// A neighbor id is a positive 16-bit number.
constexpr std::int32_t kMostNeighborIds = 32767;

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("first load: can't read " + path.filename().string());
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& r) {
    return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
}

std::string lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::optional<lotrecords::NeighborhoodInfo> infoOf(dbpf::Package& package) {
    for (const auto& e : package.entries()) {
        if (e.key.type == lotrecords::kNeighborhoodInfoType) {
            return lotrecords::readNeighborhoodInfo(package.read(e));
        }
    }
    return std::nullopt;
}

std::optional<lotrecords::NeighborhoodInfo> infoOfFile(const fs::path& path) {
    try {
        const std::vector<std::uint8_t> file = readFile(path);
        dbpf::Package package(file);
        return infoOf(package);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

std::vector<fs::path> neighborhoodPackages(const fs::path& hoodFolder) {
    std::vector<fs::path> out;
    std::error_code error;
    const std::string prefix = lower(hoodFolder.filename().string()) + "_";
    for (fs::directory_iterator it(hoodFolder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = lower(it->path().filename().string());
        if (it->is_regular_file(error) && name.starts_with(prefix) && it->path().extension() == ".package") {
            out.push_back(it->path());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

namespace {

// Every neighborhood number the save folder's neighborhoods have, as the game's neighborhood list
// numbers them. A pack neighborhood shipped with a number the base game's already use has the one
// the list gives it, so a new sub-neighborhood never takes that.
std::set<std::int32_t> usedHoodNumbers(const fs::path& neighborhoods) {
    std::set<std::int32_t> out;
    for (const auto& record : content::neighborhoodRecords(neighborhoods)) {
        out.insert(record.id);
    }
    return out;
}

std::int32_t firstFree(const std::set<std::int32_t>& used, std::int32_t from, std::int32_t most) {
    for (std::int32_t n = from; n <= most; ++n) {
        if (!used.contains(n)) {
            return n;
        }
    }
    throw std::runtime_error("first load: no free number left");
}

// The lot ids a neighborhood uses: its lots' and its sub-neighborhoods' descriptions and the files
// of its Lots folder.
std::set<std::int32_t> usedLotIds(const fs::path& hoodFolder, const dbpf::PackageImage& hood) {
    std::set<std::int32_t> out;
    const auto add = [&](std::uint32_t id) {
        if (id < kMostLotIds) {
            out.insert(static_cast<std::int32_t>(id));
        }
    };
    for (const auto& r : hood.resources) {
        if (r.key.type == nhood::kLotDescriptionType) {
            add(nhood::parseLotDescription(bodyOf(r)).id);
        }
    }
    const fs::path neighborhood = hoodFolder / (hoodFolder.filename().string() + "_Neighborhood.package");
    for (const fs::path& package : neighborhoodPackages(hoodFolder)) {
        if (package == neighborhood) {
            continue;
        }
        try {
            const std::vector<std::uint8_t> file = readFile(package);
            dbpf::Package sub(file);
            for (const auto& e : sub.entries()) {
                if (e.key.type == nhood::kLotDescriptionType) {
                    add(nhood::parseLotDescription(sub.read(e)).id);
                }
            }
        } catch (const std::exception&) {
            // A sub-neighborhood that can't be read holds no lot ids that count.
        }
    }
    std::error_code error;
    const std::string prefix = lower(hoodFolder.filename().string()) + "_lot";
    for (fs::directory_iterator it(hoodFolder / "Lots", error), end; !error && it != end; it.increment(error)) {
        const std::string name = lower(it->path().stem().string());
        if (name.starts_with(prefix) && name.size() > prefix.size() && name.size() - prefix.size() <= 5 &&
            std::all_of(name.begin() + static_cast<std::ptrdiff_t>(prefix.size()), name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            add(static_cast<std::uint32_t>(std::stoul(name.substr(prefix.size()))));
        }
    }
    return out;
}

std::vector<std::string> folderNames(const fs::path& folder) {
    std::vector<std::string> out;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        out.push_back(it->path().filename().string());
    }
    return out;
}

// A template's character files in the order the game copies their Sims.
std::vector<fs::path> characterFilesInCopyOrder(const PackTemplate& tmpl, const content::GroupsCache* groups) {
    std::vector<fs::path> files;
    std::error_code error;
    for (fs::directory_iterator it(tmpl.folder / "Characters", error), end; !error && it != end; it.increment(error)) {
        if (it->is_regular_file(error) && lower(it->path().extension().string()) == ".package") {
            files.push_back(it->path());
        }
    }
    // The folder listing order, as Windows gives it: names compared in any case.
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return lower(a.filename().string()) < lower(b.filename().string()); });
    if (groups == nullptr) {
        return files;
    }
    // Files the cache holds go by their groups. Ones it lacks get new groups after them, in listing order.
    std::vector<std::pair<std::uint64_t, fs::path>> keyed;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string underTsData =
            "Res/NeighborhoodTemplate/" + tmpl.id + "/Characters/" + files[i].filename().string();
        const auto group = groups->group(content::installFileKey(tmpl.gameNumber, underTsData));
        keyed.emplace_back(group ? *group : (std::uint64_t{1} << 32) + i, files[i]);
    }
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < files.size(); ++i) {
        files[i] = keyed[i].second;
    }
    return files;
}

std::uint32_t singleGuid(const FirstLoadDraws& draws) {
    const std::uint32_t top = draws.below(8);
    return (top & 7u) << 29 | (draws.guidCounts(1) & 0x1FFFFFFFu);
}

const char* fileKind(std::uint32_t type) {
    switch (type) {
    case 2: return "_University";
    case 3: return "_Downtown";
    case kSuburb: return "_Suburb";
    case 5:
    case 6:
    case 7: return "_Vacation";
    default: throw std::runtime_error("first load: a template of an unknown neighborhood type");
    }
}

// The young adults of the neighborhood's household 0x7FFE that aren't unlinked.
int staffCount(const dbpf::PackageImage& hood) {
    constexpr std::size_t kUnlinked = 0xA5, kYoungAdult = 0xAF;
    constexpr std::int16_t kStaff = 0x7FFE;
    int count = 0;
    for (const auto& r : hood.resources) {
        if (r.key.type == sdsc::kType) {
            const auto pd = sdsc::parse(bodyOf(r)).personData;
            count += pd.size() > kYoungAdult && pd[kHouseholdNumber] == kStaff && pd[kYoungAdult] != 0 && pd[kUnlinked] == 0 ? 1 : 0;
        }
    }
    return count;
}

bool special(std::int16_t household) {
    return household < 1 || household >= kFirstSpecialHousehold;
}

// Groups for new files: the cache's group of each path, else the next after the highest handed out.
class NewGroups {
public:
    explicit NewGroups(const content::GroupsCache* groups) : groups_(groups) {
        if (groups_ != nullptr) {
            for (const auto& [path, group] : groups_->groups) {
                if ((group & 0xFF000000u) == kGroupBase) {
                    next_ = std::max(next_, (group & 0x00FFFFFFu) + 1);
                }
            }
        }
    }
    std::uint32_t forPath(const std::string& key) {
        if (groups_ != nullptr) {
            if (const auto group = groups_->group(key)) {
                return *group;
            }
        }
        return kGroupBase | (next_++ & 0x00FFFFFFu);
    }

private:
    const content::GroupsCache* groups_;
    std::uint32_t next_ = 1;
};

// A template's story album (a University's), copied under the new neighborhood's number: its
// pictures as they are, and its entry file with the album's number written over the template's
// everywhere and a line end after its last line. The album's number is the eight hex digits of the
// entry file's name. A template without one has no album.
void copyStorytelling(const fs::path& from, const fs::path& to, std::int32_t number,
                      std::vector<std::pair<fs::path, std::vector<std::uint8_t>>>& files) {
    std::string album;
    for (const std::string& name : folderNames(from)) {
        constexpr std::string_view kEntry = "webentry_", kXml = ".xml";
        constexpr std::size_t kDigits = 8;
        if (name.size() == kEntry.size() + kDigits + kXml.size() && lower(name).starts_with(kEntry) && lower(name).ends_with(kXml)) {
            album = name.substr(kEntry.size(), kDigits);
        }
    }
    if (album.empty()) {
        return;
    }
    char digits[16];
    std::snprintf(digits, sizeof digits, "%08x", static_cast<unsigned>(number));
    const std::string newAlbum = digits;
    const auto renamed = [&](std::string text) {
        for (std::size_t at = text.find(album); at != std::string::npos; at = text.find(album, at + newAlbum.size())) {
            text.replace(at, album.size(), newAlbum);
        }
        return text;
    };
    for (const std::string& name : folderNames(from)) {
        if (name.find(album) == std::string::npos) {
            continue;
        }
        std::vector<std::uint8_t> bytes = readFile(from / name);
        if (lower(name).ends_with(".xml")) {
            std::string text = renamed(std::string(bytes.begin(), bytes.end()));
            if (!text.ends_with("\r\n")) {
                text += "\r\n";
            }
            bytes.assign(text.begin(), text.end());
        }
        files.emplace_back(to / renamed(name), std::move(bytes));
    }
}

} // namespace

fs::path PackTemplate::package() const {
    return paths::anyCase(folder / (id + "_Neighborhood.package"));
}

std::optional<PackTemplate> readPackTemplate(const fs::path& folder, int gameNumber) {
    PackTemplate out;
    out.folder = folder;
    out.id = folder.filename().string();
    out.gameNumber = gameNumber;
    const auto info = infoOfFile(out.package());
    if (!info) {
        return std::nullopt;
    }
    out.type = info->value2;
    out.pack = info->value4;
    out.flags = info->value5;
    return out;
}

std::vector<PackTemplate> templatesToMake(std::vector<PackTemplate> templates, std::uint32_t installedMask, const std::set<std::string>& madeFrom) {
    std::erase_if(templates, [&](const PackTemplate& t) {
        return t.type != kSuburb || (t.flags & kEveryNeighborhood) == 0 || t.pack == 0 || t.pack > 31 ||
               (installedMask & (1u << t.pack)) == 0 || madeFrom.contains(t.id);
    });
    std::stable_sort(templates.begin(), templates.end(), [](const PackTemplate& a, const PackTemplate& b) { return a.pack < b.pack; });
    return templates;
}

std::set<std::string> subNeighborhoodTemplates(const fs::path& hoodFolder) {
    std::set<std::string> out;
    for (const fs::path& package : neighborhoodPackages(hoodFolder)) {
        if (const auto info = infoOfFile(package); info && !info->linked.empty()) {
            out.insert(info->linked);
        }
    }
    return out;
}

std::vector<std::uint8_t> installedPacksRecord(const std::string& title, const std::string& version) {
    std::vector<propset::Property> properties(3);
    properties[0] = {propset::kStringType, "0", 0, title, {}};
    properties[1] = {propset::kStringType, "1", 0, version, {}};
    properties[2] = {propset::kUintType, "2", 1, {}, {}};
    return propset::writeBinary(properties);
}

const PackTemplate* customHouseholdTemplate(const std::vector<PackTemplate>& templates, std::uint32_t type) {
    constexpr std::uint32_t kUniversity = 2, kDowntown = 3, kFirstVacation = 5, kLastVacation = 7;
    const auto of = [&](const auto& matches) {
        const auto found = std::find_if(templates.begin(), templates.end(), [&](const PackTemplate& t) { return t.type == type && matches(t); });
        return found == templates.end() ? nullptr : &*found;
    };
    if (type == kUniversity || type == kDowntown) {
        return of([&](const PackTemplate& t) { return t.id == (type == kUniversity ? "U001" : "D001"); });
    }
    return type >= kFirstVacation && type <= kLastVacation ? of([](const PackTemplate&) { return true; }) : nullptr;
}

FirstLoadOutput makeFirstLoad(const FirstLoadInput& in) {
    FirstLoadOutput out;
    const std::string mainId = in.hoodFolder.filename().string();
    out.neighborhoodPath = in.hoodFolder / (mainId + "_Neighborhood.package");
    dbpf::PackageImage hood = dbpf::readImage(readFile(out.neighborhoodPath));

    std::set<std::int32_t> hoodNumbers = usedHoodNumbers(in.hoodFolder.parent_path());
    std::set<std::int32_t> lotIds = usedLotIds(in.hoodFolder, hood);
    std::vector<std::string> characterNames = folderNames(in.hoodFolder / "Characters");
    std::vector<std::string> hoodFiles = folderNames(in.hoodFolder);
    NewGroups newGroups(in.groups);

    std::map<std::uint32_t, std::uint16_t> typeAttributes;
    std::vector<fs::path> typeAttributeFiles;
    for (const PackTemplate& t : in.typeAttributeTemplates) {
        typeAttributeFiles.push_back(t.package());
    }
    if (in.neighborhoodTypeAttributes) {
        typeAttributeFiles.push_back(out.neighborhoodPath);
    }
    for (const fs::path& file : typeAttributeFiles) {
        const dbpf::PackageImage image = dbpf::readImage(readFile(file));
        for (const auto& r : image.resources) {
            if (r.key.type == lotrecords::kKeyedListsType) {
                if (const auto lists = lotrecords::readKeyedLists(bodyOf(r))) {
                    for (const auto& [type, values] : lists->lists) {
                        typeAttributes[type] = static_cast<std::uint16_t>(values.size());
                    }
                }
            }
        }
    }

    // The type and pack of each sub-neighborhood the neighborhood has.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> kinds;
    for (const fs::path& file : neighborhoodPackages(in.hoodFolder)) {
        if (const auto info = infoOfFile(file)) {
            kinds.emplace_back(info->value2, info->value4);
        }
    }

    std::optional<std::uint32_t> nextWardrobeEntry;
    std::set<std::int16_t> unloaded = unloadedHouseholds(hood);
    std::vector<PackTemplate> templates = in.templates;
    if (in.custom) {
        templates.resize(1);
        templates.front().type = in.custom->type;
    }
    for (const PackTemplate& t : templates) {
        const bool fromTemplate = !t.folder.empty();
        const dbpf::PackageImage tmpl = fromTemplate ? dbpf::readImage(readFile(t.package())) : dbpf::PackageImage{};

        SubNeighborhoodPlace place;
        place.mainId = mainId;
        place.number = firstFree(hoodNumbers, 1, kMostHoodNumbers);
        hoodNumbers.insert(place.number);
        place.newestPack = in.newestPack;
        place.templateId = t.id;
        place.type = t.type;
        place.pack = in.dialogPack;
        place.typeAttributes = typeAttributes;
        place.installedPacks = in.installedPacks;
        // The lots take the free ids in the order their descriptions lie in the template file.
        std::vector<std::int32_t> templateLots;
        for (const std::size_t at : tmpl.dataOrder) {
            const dbpf::StoredResource& r = tmpl.resources.at(at);
            if (!in.custom && r.key.type == nhood::kLotDescriptionType) {
                const std::uint32_t id = nhood::parseLotDescription(bodyOf(r)).id;
                if (id >= kMostLotIds || std::find(templateLots.begin(), templateLots.end(), static_cast<std::int32_t>(id)) != templateLots.end()) {
                    throw std::runtime_error("a template's lot descriptions are broken");
                }
                templateLots.push_back(static_cast<std::int32_t>(id));
            }
        }
        for (const std::int32_t from : templateLots) {
            const std::int32_t to = firstFree(lotIds, 1, static_cast<std::int32_t>(kMostLotIds) - 1);
            lotIds.insert(to);
            place.lotIds[from] = to;
        }
        kinds.emplace_back(t.type, in.dialogPack != 0 ? in.dialogPack : t.pack);
        const auto ofType = static_cast<int>(std::count_if(kinds.begin(), kinds.end(), [&](const auto& k) { return k.first == t.type; }));
        const bool firstOfItsPack = std::count(kinds.begin(), kinds.end(), kinds.back()) == 1;
        const char* kind = fileKind(t.type);
        std::string subName;
        for (int n = 1; n <= kMostSubNeighborhoods && subName.empty(); ++n) {
            char digits[8];
            std::snprintf(digits, sizeof digits, "%03d", n);
            const std::string name = mainId + kind + digits + ".package";
            if (std::none_of(hoodFiles.begin(), hoodFiles.end(), [&](const std::string& f) { return lower(f) == lower(name); })) {
                subName = name;
            }
        }
        if (subName.empty()) {
            throw std::runtime_error("first load: no free sub-neighborhood file name left");
        }
        hoodFiles.push_back(subName);
        std::optional<dbpf::PackageImage> made;
        std::size_t madeAt = 0;
        const fs::path subPicture = in.hoodFolder / (subName.substr(0, subName.size() - 8) + ".png");
        if (in.custom) {
            const NewNeighborhood named{mainId,        place.number,   in.custom->name, in.custom->description, t.type,
                                       in.dialogPack, in.newestPack, typeAttributes,  in.installedPacks};
            out.newFiles.emplace_back(in.hoodFolder / subName, newNeighborhoodPackage(named, in.custom->land));
            out.otherFiles.emplace_back(subPicture, in.custom->picture);
        } else {
            made = makeSubNeighborhood(tmpl, place);
            madeAt = out.newFiles.size();
            out.newFiles.emplace_back(in.hoodFolder / subName, std::vector<std::uint8_t>{});
            copyStorytelling(t.folder / "Storytelling", in.hoodFolder / "Storytelling", place.number, out.otherFiles);
        }
        // Create a College also gives the college the template's picture beside its file. The game
        // encodes it again with the same pixels, and here it is copied as it is. A template without a
        // picture gives none.
        std::error_code pictureError;
        if (const fs::path pictureFile = t.folder / (t.id + "_Neighborhood.png"); !in.custom && in.dialogPack != 0 && fs::is_regular_file(pictureFile, pictureError)) {
            if (auto picture = readFile(pictureFile); !picture.empty()) {
                out.otherFiles.emplace_back(subPicture, std::move(picture));
            }
        }
        if (firstOfItsPack) {
            out.welcomePack = kinds.back().second;
        }
        if (!fromTemplate) {
            continue;
        }

        TemplateHouseholds households;
        households.order = templateHouseholdOrder(tmpl, hood);
        const int staff = staffCount(hood);
        std::set<std::int16_t> leftOut;
        for (const std::int16_t id : households.order) {
            if (!bringsTemplateHousehold(t.type, id, ofType, staff, in.custom.has_value())) {
                leftOut.insert(id);
            }
        }
        std::erase_if(households.order, [&](std::int16_t id) { return leftOut.contains(id); });
        households.unloaded = unloaded;
        households.lots = place.lotIds;

        // The template's Sims: those with a character file are copied, the ones the neighborhood
        // already has keep their ids.
        std::map<std::uint32_t, std::int16_t> hoodIdOfGuid;
        std::set<std::int32_t> usedIds;
        for (const auto& r : hood.resources) {
            if (r.key.type == sdsc::kType) {
                const auto d = sdsc::parse(bodyOf(r));
                hoodIdOfGuid[d.guid] = d.neighborId;
                usedIds.insert(d.neighborId);
            }
        }
        std::map<std::uint32_t, sdsc::SimDescription> templateSimOfGuid;
        for (const auto& r : tmpl.resources) {
            if (r.key.type == sdsc::kType) {
                const auto d = sdsc::parse(bodyOf(r));
                templateSimOfGuid[d.guid] = d;
            }
        }
        struct Copy {
            fs::path file;
            dbpf::PackageImage image;
            const sdsc::SimDescription* sim;
        };
        std::vector<Copy> copies;
        for (const fs::path& file : characterFilesInCopyOrder(t, in.groups)) {
            dbpf::PackageImage image = dbpf::readImage(readFile(file));
            std::optional<std::uint32_t> guid;
            for (const auto& r : image.resources) {
                if (r.key.type == types::kObjectDefinition) {
                    guid = objd::parse(bodyOf(r)).guid();
                }
            }
            const auto sim = guid ? templateSimOfGuid.find(*guid) : templateSimOfGuid.end();
            if (sim == templateSimOfGuid.end() || hoodIdOfGuid.contains(*guid)) {
                continue;
            }
            const auto& pd = sim->second.personData;
            if (pd.size() > kHouseholdNumber && leftOut.contains(pd[kHouseholdNumber])) {
                continue;
            }
            copies.push_back({file, std::move(image), &sim->second});
        }

        // New ordinary households get their GUIDs first, then the Sims theirs.
        for (const std::int16_t id : households.order) {
            if (!special(id)) {
                households.ids7[id] = singleGuid(in.draws);
            }
        }
        const std::uint32_t simBase = copies.empty() ? 0 : in.draws.guidCounts(static_cast<std::uint32_t>((copies.size() + 7) / 8));
        // New ids are searched from the neighborhood's counter, its value last.
        std::int32_t nextId = 1;
        for (const auto& r : hood.resources) {
            if (r.key.type == lotrecords::kShortRecordType) {
                const auto body = bodyOf(r);
                if (body.size() >= 2) {
                    nextId = body[body.size() - 2] | body[body.size() - 1] << 8;
                }
            }
        }
        TemplateSims sims;
        std::vector<std::pair<Copy*, std::int16_t>> byNewId;
        for (std::size_t i = 0; i < copies.size(); ++i) {
            const std::int32_t id = firstFree(usedIds, std::max(nextId, 1), kMostNeighborIds);
            usedIds.insert(id);
            nextId = id + 1;
            const sdsc::SimDescription& d = *copies[i].sim;
            sims.ids[d.neighborId] = static_cast<std::int16_t>(id);
            sims.guids[d.neighborId] = ((simBase + static_cast<std::uint32_t>(i / 8)) & 0x1FFFFFFFu) | static_cast<std::uint32_t>(i % 8) << 29;
            if (d.personData.size() > kHouseholdNumber) {
                households.members[d.personData[kHouseholdNumber]].push_back(sims.guids[d.neighborId]);
            }
            byNewId.emplace_back(&copies[i], static_cast<std::int16_t>(id));
        }
        for (const auto& [guid, d] : templateSimOfGuid) {
            if (!sims.ids.contains(d.neighborId)) {
                if (const auto own = hoodIdOfGuid.find(guid); own != hoodIdOfGuid.end()) {
                    sims.ids[d.neighborId] = own->second;
                }
            }
        }

        if (made) {
            moveLotOwners(*made, place.lotIds, sims.ids);
            out.newFiles.at(madeAt).second = dbpf::writeImage(*made);
        }

        sims.families = mergeTemplateHouseholds(hood, tmpl, households);
        for (const auto& [from, to] : sims.families) {
            unloaded.erase(to);
        }
        mergeTemplateSims(hood, tmpl, sims);
        mergeTemplateRecords(hood, tmpl, sims, in.objectExists);

        // Wardrobes, the newest household first. Their entries are numbered on through the whole load.
        for (auto it = households.order.rbegin(); it != households.order.rend(); ++it) {
            const bool hasWardrobe = std::any_of(tmpl.resources.begin(), tmpl.resources.end(), [&](const dbpf::StoredResource& r) {
                return r.key.type == kWardrobeType && r.key.instance == static_cast<std::uint32_t>(static_cast<std::uint16_t>(*it));
            });
            if (!hasWardrobe) {
                continue;
            }
            if (!nextWardrobeEntry) {
                nextWardrobeEntry = singleGuid(in.draws);
            }
            TemplateWardrobes wardrobes;
            wardrobes.firstEntries[*it] = *nextWardrobeEntry;
            mergeTemplateWardrobes(hood, tmpl, sims.families, wardrobes);
            std::set<std::uint32_t> taken;
            for (const auto& r : hood.resources) {
                if (r.key.type == kWardrobeEntryType) {
                    taken.insert(r.key.instance);
                }
            }
            while (taken.contains(*nextWardrobeEntry)) {
                ++*nextWardrobeEntry;
            }
        }

        for (const auto& [copy, id] : byNewId) {
            const sdsc::SimDescription& d = *copy->sim;
            TemplateSimCopy c;
            c.fileName = newCharacterFileName(mainId, characterNames);
            if (c.fileName.empty()) {
                throw std::runtime_error("first load: no free character file name left");
            }
            characterNames.push_back(c.fileName + ".package");
            c.guid = sims.guids.at(d.neighborId);
            if (d.personData.size() > kHouseholdNumber) {
                const auto family = sims.families.find(d.personData[kHouseholdNumber]);
                const std::int16_t joined = family != sims.families.end() ? family->second : d.personData[kHouseholdNumber];
                c.specialFamily = joined == 0x7FFF || joined == 0x7FFE || joined == 0x7FFC;
            }
            if (c.specialFamily && getsRandomName(copy->image)) {
                const bool female = d.personData.size() > kGender && d.personData[kGender] == 1;
                const bool human = d.personData.size() <= kSpecies || d.personData[kSpecies] == 0;
                c.newNames = in.draws.names(female, human);
            }
            out.newFiles.emplace_back(in.hoodFolder / "Characters" / (c.fileName + ".package"),
                                      dbpf::writeImage(copyTemplateCharacter(copy->image, c, in.installedPacks)));
        }

        // Lots, with the tables that map the template's ids.
        if (!place.lotIds.empty()) {
            neighbor_remap::Tables tables;
            for (const auto& [from, to] : place.lotIds) {
                tables.lots.push_back({static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(to)});
            }
            for (const std::int16_t id : households.order) {
                tables.households.push_back({static_cast<std::uint16_t>(id), static_cast<std::uint16_t>(sims.families.at(id))});
            }
            std::map<std::int16_t, std::uint32_t> templateGuids;
            for (const auto& [guid, d] : templateSimOfGuid) {
                templateGuids[d.neighborId] = guid;
            }
            for (const auto& [id, guid] : templateGuids) {
                tables.sims.push_back(static_cast<std::uint16_t>(id));
                tables.simGuids.push_back({static_cast<std::uint16_t>(id), guid});
            }
            std::map<std::int16_t, std::int16_t> templateIdOfCopy;
            for (const auto& [from, to] : sims.ids) {
                if (sims.guids.contains(from)) {
                    templateIdOfCopy[to] = from;
                } else {
                    tables.neighborIds.push_back({static_cast<std::uint16_t>(from), static_cast<std::uint16_t>(to)});
                }
            }
            for (const auto& [to, from] : templateIdOfCopy) {
                tables.neighborIds.push_back({static_cast<std::uint16_t>(from), static_cast<std::uint16_t>(to)});
                tables.guids.push_back({templateGuids.at(from), sims.guids.at(from)});
            }
            for (const auto& [from, to] : place.lotIds) {
                const fs::path file = t.folder / "Lots" / (t.id + "_Lot" + std::to_string(from) + ".package");
                std::error_code error;
                if (!fs::exists(file, error)) {
                    continue;
                }
                const std::string name = mainId + "_Lot" + std::to_string(to) + ".package";
                const std::uint32_t group = newGroups.forPath(lower("%userdatadir%/neighborhoods/" + mainId + "/lots/" + name));
                // A copy that can't be saved in place as the game does it is written whole.
                const std::vector<std::uint8_t> bytes = readFile(file);
                const dbpf::PackageImage image = dbpf::readImage(bytes);
                std::optional<std::vector<std::uint8_t>> inPlace;
                if (!hasGuidTable(image)) {
                    try {
                        inPlace = copyTemplateLot(bytes, group, tables);
                    } catch (const TemplateLotCompacts&) {
                    } catch (const std::runtime_error& e) {
                        throw std::runtime_error(file.filename().string() + ": " + e.what());
                    }
                }
                if (inPlace) {
                    out.newFiles.emplace_back(in.hoodFolder / "Lots" / name, std::move(*inPlace));
                    out.copiedLots.push_back(out.newFiles.back().first);
                } else {
                    out.newFiles.emplace_back(in.hoodFolder / "Lots" / name, dbpf::writeImage(copyTemplateLotWhole(image, tables)));
                }
            }
        }
    }
    out.neighborhood = dbpf::writeImage(hood);
    return out;
}

} // namespace ts2::sim
