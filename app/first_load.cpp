#include "first_load.hpp"

#include "neighborhood.hpp"

#include "content/groups_cache.hpp"
#include "content/install.hpp"
#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/story_album.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/fami.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/pe_version.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"
#include "paths/save_folders.hpp"
#include "scene/assets.hpp"
#include "sim/character_file.hpp"
#include "sim/empty_apartments.hpp"
#include "sim/hood_first_load.hpp"
#include "sim/hood_objects.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/sim_random.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <bit>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <set>

namespace app {

namespace fs = std::filesystem;

namespace {

// A University neighborhood template's type, and the pack of the Create a College dialog.
constexpr std::uint32_t kUniversityType = 2, kUniversityPack = 1;
constexpr std::uint32_t kSuburbType = 4, kFirstVacationType = 5, kLastVacationType = 7;
// The shopping district chooser lists only the suburbs of its own pack, Open for Business.
constexpr std::int32_t kShoppingPack = 3;
constexpr std::uint32_t kNightlifePack = 2, kVacationPack = 10;

// Whether a create dialog of type `dialog` makes sub-neighborhoods of type `type`. The vacation dialog
// makes all three kinds of vacation place.
bool inDialog(std::uint32_t dialog, std::uint32_t type) {
    return dialog == kFirstVacationType ? type >= kFirstVacationType && type <= kLastVacationType : type == dialog;
}

std::uint32_t dialogPack(std::uint32_t dialog) {
    switch (dialog) {
    case kUniversityType: return kUniversityPack;
    case kSuburbType: return kShoppingPack;
    case kFirstVacationType: return kVacationPack;
    default: return kNightlifePack;
    }
}

std::uint32_t customPack(std::uint32_t type) {
    return dialogPack(type >= kFirstVacationType && type <= kLastVacationType ? kFirstVacationType : type);
}
constexpr std::uint32_t kCatalogStrings = 0x43545353;  // a neighborhood's name and description

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A product's folder: the one above TSData, which holds its objects package.
std::optional<fs::path> productFolder(const ts2::content::Product& product) {
    for (const fs::path& objects : product.objectPackages) {
        for (fs::path p = objects.parent_path(); p.has_relative_path() && p != p.parent_path(); p = p.parent_path()) {
            if (ts2::paths::foldedName(p.filename()) == "tsdata") {
                return p.parent_path();
            }
        }
    }
    return std::nullopt;
}

// The version of the newest product's game program (TSBin/Sims2*.exe), as the game writes its own.
std::string gameVersion(const ts2::content::Product& newest) {
    const auto folder = productFolder(newest);
    std::error_code error;
    for (fs::directory_iterator it(folder ? ts2::paths::anyCase(*folder / "TSBin") : fs::path{}, error), end; folder && !error && it != end; it.increment(error)) {
        const std::string name = ts2::paths::utf8Text(it->path().filename());
        if (name.starts_with("Sims2") && it->path().extension() == ".exe") {
            if (const auto version = ts2::pe::fileVersion(readFile(it->path()))) {
                return ts2::pe::versionText(*version);
            }
        }
    }
    return {};
}

// A neighborhood package's name and description in the game's text language, left as they are
// when it has none. Throws when the package can't be read.
void readCatalogNames(const fs::path& file, std::string& name, std::string& description) {
    ts2::dbpf::Package package{file};
    for (const auto& e : package.entries()) {
        if (e.key.type == kCatalogStrings) {
            const auto table = ts2::str::parse(package.read(e));
            const auto names = table.inLanguage(ts2::str::textLanguage());
            name = names.empty() ? std::string{} : names[0]->value;
            description = names.size() > 1 ? names[1]->value : std::string{};
            return;
        }
    }
}

// Writes a new file inside `hoodFolder`, making its folder. A file already there is kept as it is.
void writeNewFile(const fs::path& path, const fs::path& hoodFolder, const std::vector<std::uint8_t>& bytes) {
    const auto relative = path.lexically_normal().lexically_relative(hoodFolder.lexically_normal());
    if (relative.empty() || *relative.begin() == "..") {
        ts2::diag::warning("a new file outside the neighborhood's folder is not written");
        return;
    }
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (fs::exists(path, error)) {
        ts2::diag::warning("a new file is already there and is kept: " + ts2::paths::utf8Text(path.filename()));
        return;
    }
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        ts2::diag::warning("a new file could not be written: " + ts2::paths::utf8Text(path.filename()));
    }
}

// Every neighborhood template of the installed products, in product order and each product's in
// folder order.
std::vector<ts2::sim::PackTemplate> installTemplates(const std::vector<ts2::content::Product>& products) {
    std::vector<ts2::sim::PackTemplate> templates;
    for (const auto& product : products) {
        const auto folder = productFolder(product);
        std::error_code error;
        for (fs::directory_iterator it(folder ? ts2::paths::anyCase(*folder / "TSData" / "Res" / "NeighborhoodTemplate") : fs::path{}, error), end; folder && !error && it != end;
             it.increment(error)) {
            if (const auto t = ts2::sim::readPackTemplate(it->path(), ts2::content::gameNumber(product))) {
                templates.push_back(*t);
            }
        }
    }
    return templates;
}

} // namespace

std::function<std::uint32_t(std::uint32_t)> guidCountDraws() {
    return [](std::uint32_t counts) { return ts2::sim::takeGuidCounts(counts); };
}

std::vector<fs::path> templatePackages(const std::vector<ts2::content::Product>& products) {
    std::vector<fs::path> packages;
    for (const auto& t : installTemplates(products)) {
        packages.push_back(t.package());
    }
    return packages;
}

std::vector<std::uint8_t> installedPacksRecordOf(const fs::path& install, const std::vector<std::string>& packTitles) {
    const auto products = ts2::content::findProducts(install);
    const std::uint32_t mask = ts2::content::installedPacksMask(products);
    const std::uint32_t newestPack = mask == 0 ? 0 : 31u - static_cast<std::uint32_t>(std::countl_zero(mask));
    for (const auto& product : products) {
        if (ts2::content::gameNumber(product) == static_cast<int>(newestPack)) {
            const std::string version = gameVersion(product);
            const std::string title = newestPack < packTitles.size() ? packTitles[newestPack] : std::string{};
            if (!title.empty() && !version.empty()) {
                return ts2::sim::installedPacksRecord(title, version);
            }
        }
    }
    return {};
}

namespace {

// Makes the sub-neighborhoods `in` names and saves them with the neighborhood's other changed
// files in one save. Files that aren't packages (a college's story album and picture) are written
// once the save is in, and only where no file is. Throws std::runtime_error when the setup or the
// save fails, with nothing written.
ts2::sim::FirstLoadOutput makeAndSave(ts2::sim::FirstLoadInput in, const std::vector<ts2::content::Product>& products, std::uint32_t mask,
                                      const fs::path& user, const ts2::paths::SaveFolderLock& lock, ts2::scene::Assets& assets,
                                      const FirstLoadTexts& texts, std::uint32_t seed) {
    in.newestPack = mask == 0 ? 0 : 31u - static_cast<std::uint32_t>(std::countl_zero(mask));
    const ts2::content::Product* newest = nullptr;
    for (const auto& product : products) {
        if (ts2::content::gameNumber(product) == static_cast<int>(in.newestPack)) {
            newest = &product;
        }
    }
    const std::string version = newest != nullptr ? gameVersion(*newest) : std::string{};
    const std::string title = in.newestPack < texts.packTitles.size() ? texts.packTitles[in.newestPack] : std::string{};
    if (title.empty() || version.empty()) {
        throw std::runtime_error("the newest pack's title or version can't be read");
    }
    in.installedPacks = ts2::sim::installedPacksRecord(title, version);
    std::optional<ts2::content::GroupsCache> groups;
    if (const auto bytes = readFile(user / "Groups.cache"); !bytes.empty()) {
        try {
            groups = ts2::content::readGroupsCache(bytes);
            in.groups = &*groups;
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::string("Groups.cache can't be read, so the packs' Sims are copied in file name order: ") + ex.what());
        }
    }
    in.objectExists = [&](std::uint32_t guid) { return assets.objectDefinition(guid) != nullptr; };

    ts2::sim::SimRandom random(seed != 0 ? seed : std::random_device{}());
    in.draws.guidCounts = guidCountDraws();
    in.draws.below = [&](std::uint32_t n) { return static_cast<std::uint32_t>((static_cast<std::uint64_t>(random()) * n) >> 32); };
    // As Make New Character names a Sim: a row of the US English first name table, then one of the
    // surname table, each taken in every language. A table missing keeps the template's names.
    in.draws.names = [&](bool female, bool human) {
        const std::uint16_t firstNames = human ? (female ? 0x97 : 0x96) : (female ? 0xEB : 0xEA);
        const std::uint16_t surnames = human ? (female ? 0xCC : 0x98) : (female ? 0xED : 0xEC);
        std::vector<std::pair<std::string, std::string>> out(ts2::sim::kNameLanguages);
        for (const auto [table, first] : {std::pair{firstNames, true}, std::pair{surnames, false}}) {
            const auto names = texts.names.find(table);
            const auto lists = texts.languageNames.find(table);
            if (names == texts.names.end() || names->second.empty() || lists == texts.languageNames.end()) {
                return std::vector<std::pair<std::string, std::string>>{};
            }
            const auto pick = static_cast<std::size_t>((static_cast<std::uint64_t>(random()) * names->second.size()) >> 32);
            const auto rows = ts2::sim::inEveryLanguage(lists->second, pick);
            if (rows.size() != out.size()) {
                return std::vector<std::pair<std::string, std::string>>{};
            }
            for (std::size_t i = 0; i < rows.size(); ++i) {
                (first ? out[i].first : out[i].second) = rows[i];
            }
        }
        return out;
    };

    ts2::sim::FirstLoadOutput out = ts2::sim::makeFirstLoad(in);
    ts2::content::SaveWriter writer(lock);
    writer.add(out.neighborhoodPath, out.neighborhood, ts2::content::SaveTarget::Replace);
    for (const auto& [path, bytes] : out.newFiles) {
        const bool copied = std::find(out.copiedLots.begin(), out.copiedLots.end(), path) != out.copiedLots.end();
        writer.add(path, bytes, ts2::content::SaveTarget::Create,
                   copied ? ts2::dbpf::PackageLayout::KeptInPlace : ts2::dbpf::PackageLayout::Rewritten);
    }
    writer.commit();
    for (const auto& [path, bytes] : out.otherFiles) {
        writeNewFile(path, in.hoodFolder, bytes);
    }
    return out;
}

} // namespace

std::uint32_t setUpFirstLoad(const fs::path& install, const fs::path& user, const fs::path& hoodFolder, const ts2::paths::SaveFolderLock* lock,
                             ts2::scene::Assets& assets, const FirstLoadTexts& texts, std::uint32_t seed) {
    try {
        const auto products = ts2::content::inGameOrder(ts2::content::findProducts(install));
        const std::uint32_t mask = ts2::content::installedPacksMask(products);
        ts2::sim::FirstLoadInput in;
        in.hoodFolder = hoodFolder;
        in.templates = ts2::sim::templatesToMake(installTemplates(products), mask, ts2::sim::subNeighborhoodTemplates(hoodFolder));
        if (in.templates.empty()) {
            return 0;
        }
        if (lock == nullptr) {
            ts2::diag::warning("the neighborhood's packs' sub-neighborhoods are not made: the save folder is not held by this game");
            return 0;
        }
        ts2::diag::Timer timer("neighborhood: first load setup");
        in.typeAttributeTemplates = in.templates;
        const auto out = makeAndSave(in, products, mask, user, *lock, assets, texts, seed);
        std::string made;
        for (const auto& t : in.templates) {
            made += (made.empty() ? "" : ", ") + t.id;
        }
        ts2::diag::info(std::format("neighborhood's first load: made the sub-neighborhoods of {} ({} new files)", made, out.newFiles.size()));
        return out.welcomePack;
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood's packs' sub-neighborhoods could not be made: ") + ex.what());
        return 0;
    }
}

void runHoodObjects(const fs::path& install, const fs::path& hoodPackage, const ts2::paths::SaveFolderLock* lock,
                    std::optional<std::uint32_t> seed) {
    if (lock == nullptr) {
        return;
    }
    // What a run left undone, such as for a Sim whose own file is gone. Tried again only when something new waits.
    static std::map<fs::path, ts2::sim::HoodObjectsDue> leftUndone;
    try {
        const fs::path mainPackage = ts2::content::neighborhoodPackage(hoodPackage.parent_path());
        ts2::sim::HoodObjectsDue due;
        {
            ts2::dbpf::Package main{mainPackage};
            due = ts2::sim::hoodObjectsDue(main);
        }
        if (!due.any() || due.within(leftUndone[mainPackage])) {
            return;
        }
        ts2::diag::Timer timer("neighborhood: run its global objects");
        ts2::sim::HoodObjectsRun run;
        const auto changed = ts2::sim::openHoodObjects(install, hoodPackage, seed ? *seed : std::random_device{}(), run);
        for (const std::string& problem : run.problems) {
            ts2::diag::warnOnce("a neighborhood object stopped: " + problem);
        }
        if (!changed) {
            leftUndone[mainPackage] = std::move(due);
            return;
        }
        ts2::content::SaveWriter writer(*lock);
        writer.add(mainPackage, ts2::dbpf::writeImage(*changed), ts2::content::SaveTarget::Replace);
        writer.commit();
        ts2::diag::info(std::format("neighborhood: {} Sims got a favorite hobby, {} got talent badges and the best friends lists of {} were gone through",
                                    run.favoriteHobbies, run.badges, run.bestFriends));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("the neighborhood's global objects could not run: ") + ex.what());
    }
}

bool clearEmptyApartments(const fs::path& hoodPackage, const ts2::paths::SaveFolderLock* lock) {
    if (lock == nullptr) {
        return false;
    }
    try {
        const fs::path folder = hoodPackage.parent_path();
        const fs::path mainPackage = ts2::content::neighborhoodPackage(folder);
        std::vector<std::int32_t> empty;
        {
            ts2::dbpf::Package placing{hoodPackage};
            empty = ts2::sim::apartments(placing);
            if (empty.empty()) {
                return false;
            }
            // Throws when a household can't be read, as it could live in any of them.
            ts2::dbpf::Package main{mainPackage};
            for (const auto& [id, family] : ts2::content::loadFamilies(main)) {
                std::erase(empty, family.lot);
            }
        }
        if (empty.empty()) {
            return false;
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(readFile(hoodPackage));
        const bool apart = hoodPackage != mainPackage;
        ts2::dbpf::PackageImage mainImage = apart ? ts2::dbpf::readImage(readFile(mainPackage)) : ts2::dbpf::PackageImage{};
        const auto neighbors = ts2::content::loadNeighborhood(mainPackage);
        std::size_t graves = 0;
        ts2::content::SaveWriter writer(*lock);
        for (const std::int32_t lot : empty) {
            if (const std::string why = ts2::sim::removeEmptyApartment(hood, lot); !why.empty()) {
                throw std::runtime_error(why);
            }
            const fs::path file = folder / "Lots" / fs::path(folder.filename()).concat("_Lot" + std::to_string(lot) + ".package");
            std::optional<ts2::content::Lot> saved;
            if (fs::exists(file)) {
                try {
                    saved = ts2::content::loadLot(file);
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::format("apartment {} could not be read for graves: {}", lot, ex.what()));
                }
                writer.remove(file);
            }
            const auto moved = ts2::sim::moveGraves(apart ? mainImage : hood, neighbors, static_cast<std::int16_t>(lot), saved ? &*saved : nullptr);
            if (!moved) {
                throw std::runtime_error("the neighborhood's list of graves could not be read");
            }
            graves += *moved;
        }
        if (apart && graves > 0) {
            writer.add(mainPackage, ts2::dbpf::writeImage(mainImage), ts2::content::SaveTarget::Replace);
        }
        writer.add(hoodPackage, ts2::dbpf::writeImage(hood), ts2::content::SaveTarget::Replace);
        writer.commit();
        ts2::diag::info(std::format("{} apartments nobody lives in anymore are free again, {} graves moved", empty.size(), graves));
        return true;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("the apartments nobody lives in stay taken: ") + ex.what());
        return false;
    }
}

void moveStoryAlbums(const fs::path& user, const fs::path& hoodPackage, const ts2::paths::SaveFolderLock* lock) {
    if (lock == nullptr) {
        return;
    }
    try {
        std::vector<std::uint32_t> albums;
        if (const auto id = neighborhoodId(hoodPackage)) {
            albums.push_back(static_cast<std::uint32_t>(*id));
        }
        ts2::dbpf::Package package{hoodPackage};
        for (const auto& e : package.entries()) {
            if (e.key.type != ts2::fami::kType) {
                continue;
            }
            try {
                albums.push_back(ts2::fami::parse(package.read(e)).id7);
            } catch (const std::exception& ex) {
                ts2::diag::warning("a family's story album is not moved: " + std::string(ex.what()));
            }
        }
        const fs::path to = hoodPackage.parent_path() / "Storytelling";
        int moved = 0;
        for (const auto& file : ts2::content::storyAlbumFiles(user / "Storytelling", albums)) {
            std::error_code error;
            const fs::path target = to / file.filename();
            if (fs::exists(target, error)) {
                continue;
            }
            fs::create_directories(to, error);
            fs::rename(file, target, error);
            if (error) {
                ts2::diag::warning("a story album file could not be moved: " + ts2::paths::utf8Text(file.filename()));
                continue;
            }
            ++moved;
        }
        if (moved > 0) {
            ts2::diag::info(std::format("moved {} story album files into {}", moved, ts2::paths::utf8Text(to)));
        }
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood's story albums could not be moved: ") + ex.what());
    }
}

std::vector<CollegeTemplate> neighborhoodTemplates(const fs::path& install, const fs::path& hoodFolder, std::uint32_t type) {
    std::vector<CollegeTemplate> out;
    try {
        const auto used = ts2::sim::subNeighborhoodTemplates(hoodFolder);
        const auto templates = installTemplates(ts2::content::inGameOrder(ts2::content::findProducts(install)));
        // A vacation dialog lists the templates of all three vacation types, one type after another.
        const std::uint32_t last = type == kFirstVacationType ? kLastVacationType : type;
        for (std::uint32_t kind = type; kind <= last; ++kind) {
            for (const auto& t : templates) {
                if (t.type != kind || used.contains(t.id)) {
                    continue;
                }
                CollegeTemplate c;
                c.id = t.id;
                c.picture = t.folder / (t.id + "_Neighborhood.png");
                try {
                    readCatalogNames(t.package(), c.name, c.description);
                } catch (const std::exception& ex) {
                    ts2::diag::warning("a neighborhood template's name can't be read: " + std::string(ex.what()));
                }
                out.push_back(std::move(c));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood templates can't be listed: ") + ex.what());
    }
    return out;
}

NamedNeighborhood namedNeighborhood(const fs::path& package) {
    NamedNeighborhood n;
    n.picture = fs::path(package).replace_extension(".png");
    readCatalogNames(package, n.name, n.description);
    return n;
}

bool isVacationType(std::int32_t type) {
    return type >= static_cast<std::int32_t>(kFirstVacationType) && type <= static_cast<std::int32_t>(kLastVacationType);
}

bool isVacationPlace(const fs::path& package) {
    const auto identity = ts2::content::neighborhoodIdentity(package);
    return identity && isVacationType(static_cast<std::int32_t>(identity->type));
}

std::vector<NamedNeighborhood> subNeighborhoods(const fs::path& hoodFolder, std::uint32_t type) {
    std::vector<NamedNeighborhood> out;
    const std::string prefix = ts2::paths::utf8Text(hoodFolder.filename()) + "_";
    std::vector<fs::path> files;
    std::error_code error;
    for (fs::directory_iterator it(hoodFolder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = ts2::paths::utf8Text(it->path().filename());
        if (!name.starts_with(prefix) || it->path().extension() != ".package") {
            continue;
        }
        try {
            ts2::dbpf::Package package{it->path()};
            for (const auto& e : package.entries()) {
                if (e.key.type != ts2::nhoodid::kType) {
                    continue;
                }
                const auto id = ts2::nhoodid::parse(package.read(e));
                const auto idType = static_cast<std::uint32_t>(id.type);
                const bool matches = type == kFirstVacationType ? idType >= kFirstVacationType && idType <= kLastVacationType
                                                                : idType == type && (type != kSuburbType || id.pack == kShoppingPack);
                if (matches) {
                    files.push_back(it->path());
                }
                break;
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning("a sub-neighborhood's identity can't be read: " + std::string(ex.what()));
        }
    }
    // The game lists a neighborhood's sub-neighborhoods by their file names' prefix, letters compared
    // as capitals.
    const auto upper = [](const fs::path& f) {
        std::string name = ts2::paths::utf8Text(f.stem());
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return name;
    };
    std::sort(files.begin(), files.end(), [&](const fs::path& a, const fs::path& b) { return upper(a) < upper(b); });
    for (const auto& file : files) {
        NamedNeighborhood n;
        n.picture = fs::path(file).replace_extension(".png");
        try {
            readCatalogNames(file, n.name, n.description);
        } catch (const std::exception& ex) {
            ts2::diag::warning("a sub-neighborhood's name can't be read: " + std::string(ex.what()));
        }
        out.push_back(std::move(n));
    }
    return out;
}

std::vector<NamedNeighborhood> neighborhoodColleges(const fs::path& hoodFolder) {
    return subNeighborhoods(hoodFolder, kUniversityType);
}

SubNeighborhoodsMade addCustomSubNeighborhood(const fs::path& install, const fs::path& user, const fs::path& hoodFolder,
                                              const ts2::paths::SaveFolderLock* lock, ts2::scene::Assets& assets, const FirstLoadTexts& texts,
                                              std::uint32_t seed, std::uint32_t type, const NeighborhoodOrder& order,
                                              const std::vector<std::uint8_t>& pictureOtherwise) {
    try {
        if (lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        ts2::diag::Timer timer("neighborhood: making a custom sub-neighborhood");
        const auto products = ts2::content::inGameOrder(ts2::content::findProducts(install));
        auto [result, land] = cityLand(products, order, assets, seed);
        if (result != MadeNeighborhood::Result::Made) {
            throw std::runtime_error("its city can't be read");
        }
        ts2::sim::FirstLoadInput in;
        in.hoodFolder = hoodFolder;
        const auto templates = installTemplates(products);
        if (const auto* like = ts2::sim::customHouseholdTemplate(templates, type)) {
            in.templates.push_back(*like);
        }
        in.custom = {type, order.name, order.description, std::move(land), orderPicture(order, pictureOtherwise)};
        in.neighborhoodTypeAttributes = true;
        in.dialogPack = customPack(type);
        const auto out = makeAndSave(in, products, ts2::content::installedPacksMask(products), user, *lock, assets, texts, seed);
        ts2::diag::info(std::format("made a sub-neighborhood of type {} from {} ({} new files)", type, ts2::paths::utf8Text(order.city.filename()),
                                    out.newFiles.size() + out.otherFiles.size()));
        return {{}, out.welcomePack};
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the custom sub-neighborhood could not be made: ") + ex.what());
        return {ex.what(), 0};
    }
}

std::set<std::string> takenNeighborhoodNames(const fs::path& neighborhoods) {
    std::set<std::string> names;
    std::error_code error;
    for (fs::directory_iterator folder(neighborhoods, error), end; !error && folder != end; folder.increment(error)) {
        const std::string prefix = ts2::paths::utf8Text(folder->path().filename()) + "_";
        std::error_code inside;
        for (fs::directory_iterator file(folder->path(), inside); !inside && file != end; file.increment(inside)) {
            if (!ts2::paths::utf8Text(file->path().filename()).starts_with(prefix) || file->path().extension() != ".package") {
                continue;
            }
            std::string name, description;
            try {
                readCatalogNames(file->path(), name, description);
            } catch (const std::exception& ex) {
                ts2::diag::warning("a neighborhood's name can't be read: " + std::string(ex.what()));
            }
            names.insert(std::move(name));
        }
    }
    return names;
}

SubNeighborhoodsMade addSubNeighborhoods(const fs::path& install, const fs::path& user, const fs::path& hoodFolder, const ts2::paths::SaveFolderLock* lock,
                                         ts2::scene::Assets& assets, const FirstLoadTexts& texts, std::uint32_t seed, std::uint32_t type,
                                         const std::vector<std::string>& ids) {
    try {
        if (lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        const auto products = ts2::content::inGameOrder(ts2::content::findProducts(install));
        ts2::sim::FirstLoadInput in;
        in.hoodFolder = hoodFolder;
        const auto templates = installTemplates(products);
        for (const auto& id : ids) {
            const auto t = std::find_if(templates.begin(), templates.end(), [&](const auto& t) { return t.id == id && inDialog(type, t.type); });
            if (t == templates.end()) {
                throw std::runtime_error("the neighborhood template " + id + " is not installed");
            }
            in.templates.push_back(*t);
        }
        ts2::diag::Timer timer("neighborhood: making sub-neighborhoods");
        in.typeAttributeTemplates = in.templates;
        in.neighborhoodTypeAttributes = true;
        in.dialogPack = dialogPack(type);
        const auto out = makeAndSave(in, products, ts2::content::installedPacksMask(products), user, *lock, assets, texts, seed);
        std::string made;
        for (const auto& id : ids) {
            made += (made.empty() ? "" : ", ") + id;
        }
        ts2::diag::info(std::format("made the sub-neighborhoods of {} ({} new files)", made, out.newFiles.size() + out.otherFiles.size()));
        return {{}, out.welcomePack};
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the sub-neighborhood could not be made: ") + ex.what());
        return {ex.what(), 0};
    }
}

} // namespace app
