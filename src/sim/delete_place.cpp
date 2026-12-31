#include "sim/delete_place.hpp"

#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "formats/simi.hpp"
#include "paths/names.hpp"
#include "sim/clear_place.hpp"
#include "sim/lot_value.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace ts2::sim {

namespace fs = std::filesystem;

namespace {

// False for a link to one elsewhere.
bool isOwn(const fs::path& path, fs::file_type type) {
    std::error_code error;
    return fs::symlink_status(path, error).type() == type;
}

bool isMissing(const fs::path& path) {
    return isOwn(path, fs::file_type::not_found);
}

dbpf::PackageImage readPackage(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (bytes.empty()) {
        throw std::runtime_error(paths::utf8Text(file.filename()) + " could not be read");
    }
    return dbpf::readImage(bytes);
}

bool isPackageOf(const fs::path& folder, const fs::path& file) {
    return file.extension() == ".package" && paths::utf8Text(file.filename()).starts_with(paths::utf8Text(folder.filename()) + "_");
}

// Throws for any file that isn't straight inside a neighborhood of this save folder.
fs::path ownPackage(const paths::SaveFolderLock& lock, const fs::path& package) {
    const fs::path folder = lock.folder() / "Neighborhoods" / package.parent_path().filename();
    const fs::path target = folder / package.filename();
    std::error_code error;
    if (!isOwn(folder, fs::file_type::directory) || !isOwn(target, fs::file_type::regular) || !fs::equivalent(package, target, error) || error ||
        !isPackageOf(folder, target) || fs::equivalent(target, content::neighborhoodPackage(folder), error) || error) {
        throw std::runtime_error("it is not a place added to a neighborhood of this save folder");
    }
    return target;
}

fs::path lotFile(const fs::path& folder, std::int32_t lot) {
    fs::path file = folder / "Lots" / folder.filename();
    file += "_Lot" + std::to_string(lot) + ".package";
    return file;
}

// Two places of a broken neighborhood can list the same lot, whose file the other still needs.
void refuseSharedLots(const fs::path& folder, const fs::path& place, const std::vector<std::int32_t>& lots) {
    for (const auto& entry : fs::directory_iterator(folder)) {
        const fs::path& file = entry.path();
        if (file.filename() == place.filename() || !isPackageOf(folder, file) || !entry.is_regular_file()) {
            continue;
        }
        dbpf::Package other{file};
        for (const auto& e : other.entries()) {
            if (e.key.type == nhood::kLotDescriptionType && std::ranges::find(lots, static_cast<std::int32_t>(e.key.instance)) != lots.end()) {
                throw std::runtime_error(paths::utf8Text(file.filename()) + " has one of its lots too");
            }
        }
    }
}

// A lot never played, or whose saved value can't be read, is worth its land.
std::int32_t savedValue(const fs::path& file, const nhood::LotDescriptionRecord& lot) {
    constexpr std::uint32_t kLeaveOutSecond = 8;
    const std::int32_t land = landValue(static_cast<std::int32_t>(lot.own.width), static_cast<std::int32_t>(lot.own.depth), lot.own.roadSides);
    if (!isOwn(file, fs::file_type::regular)) {
        return land;
    }
    try {
        dbpf::Package package{file};
        std::optional<simi::LotValue> parts;
        std::uint32_t flags = lot.own.flags;
        for (const auto& e : package.entries()) {
            if (e.key.type == simi::kType && !parts) {
                parts = simi::readLotValue(package.read(e));
            } else if (e.key.type == nhood::kLotInfoType) {
                if (const auto info = nhood::readLotInfo(package.read(e))) {
                    flags |= info->flags;
                }
            }
        }
        return parts ? simi::lotValue(*parts, (flags & kLeaveOutSecond) != 0) : land;
    } catch (const std::exception& ex) {
        diag::warning(std::format("lot {} could not be read for its value: {}", lot.id, ex.what()));
        return land;
    }
}

std::optional<content::Lot> savedLot(const fs::path& file, std::int32_t lot) {
    try {
        if (isOwn(file, fs::file_type::regular)) {
            return content::loadLot(file);
        }
    } catch (const std::exception& ex) {
        diag::warning(std::format("lot {} could not be read for graves: {}", lot, ex.what()));
    }
    return std::nullopt;
}

void removePicture(const fs::path& place, const char* ending) {
    const fs::path file = fs::path(place).replace_extension(ending);
    std::error_code error;
    if (isOwn(file, fs::file_type::regular) && !fs::remove(file, error)) {
        diag::warning(paths::utf8Text(file.filename()) + " of a deleted neighborhood is left: " + error.message());
    }
}

} // namespace

std::string deletePlace(const paths::SaveFolderLock& lock, const fs::path& package, const fcns::Tunings* tunings) {
    if (!lock.held()) {
        return "NeoTS2 does not hold the save folder";
    }
    try {
        const fs::path place = ownPackage(lock, package);
        const fs::path folder = place.parent_path();
        const fs::path mainFile = content::neighborhoodPackage(folder);
        if (!isMissing(folder / "Lots") && !isOwn(folder / "Lots", fs::file_type::directory)) {
            return "the neighborhood's Lots folder is a link";
        }
        dbpf::PackageImage main = readPackage(mainFile);
        const PlaceLotReader reader{[&](const nhood::LotDescriptionRecord& lot) { return savedValue(lotFile(folder, lot.id), lot); },
                                    [&](std::int32_t lot) { return savedLot(lotFile(folder, lot), lot); }};
        const ClearedPlace cleared = clearPlace(main, readPackage(place), content::loadNeighborhood(mainFile), tunings, reader);
        if (!cleared.problem.empty()) {
            return cleared.problem;
        }
        refuseSharedLots(folder, place, cleared.lots);

        content::SaveWriter writer(lock);
        writer.add(mainFile, dbpf::writeImage(main), content::SaveTarget::Replace);
        for (const std::int32_t lot : cleared.lots) {
            if (const fs::path file = lotFile(folder, lot); !isMissing(file)) {
                writer.remove(file);
            }
        }
        writer.remove(place);
        writer.commit();

        removePicture(place, ".png");
        removePicture(place, ".reia");
        const std::string name = paths::utf8Text(place.stem());
        if (!content::forgetVisitedNeighborhoods(lock.folder(), {name})) {
            diag::warning("a deleted neighborhood stays listed as visited: userProps.xml could not be saved");
        }
        diag::info(std::format("neighborhood {} deleted: {} lots, {} households moved out, {} graves moved", name, cleared.lots.size(), cleared.households,
                               cleared.graves));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

} // namespace ts2::sim
