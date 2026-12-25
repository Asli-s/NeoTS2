#include "content/delete_neighborhood.hpp"

#include "content/neighborhood.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"
#include "paths/names.hpp"

#include <string_view>
#include <system_error>
#include <vector>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kDeletedEnding = ".neots2-deleted";

// A folder itself, not a link to one elsewhere.
bool ownFolder(const fs::path& path) {
    std::error_code error;
    return fs::symlink_status(path, error).type() == fs::file_type::directory;
}

bool deletedName(const fs::path& path) {
    return path.extension() == kDeletedEnding;
}

} // namespace

DeletedNeighborhood deleteNeighborhood(const paths::SaveFolderLock& lock, const fs::path& folder) {
    if (!lock.held()) {
        return {"NeoTS2 does not hold the save folder", {}};
    }
    const fs::path target = lock.folder() / "Neighborhoods" / folder.filename();
    std::error_code error;
    if (!fs::equivalent(folder, target, error) || error || !ownFolder(target) || !fs::is_regular_file(neighborhoodPackage(target), error)) {
        return {"it is not a neighborhood of this save folder", {}};
    }
    std::vector<std::string> names;
    for (fs::directory_iterator it(target, error), end; !error && it != end; it.increment(error)) {
        if (it->path().extension() == ".package") {
            names.push_back(paths::utf8Text(it->path().stem()));
        }
    }
    fs::path aside = lock.folder() / folder.filename();
    aside += kDeletedEnding;
    if (ownFolder(aside)) {
        removeDeletedNeighborhood(aside);
    }
    fs::rename(target, aside, error);
    if (error) {
        return {"its folder could not be moved: " + error.message(), {}};
    }
    if (!forgetVisitedNeighborhoods(lock.folder(), names)) {
        diag::warning("a deleted neighborhood stays listed as visited: userProps.xml could not be saved");
    }
    return {{}, aside};
}

void removeDeletedNeighborhood(const fs::path& leftover) {
    if (!deletedName(leftover) || !ownFolder(leftover)) {
        return;
    }
    std::error_code error;
    fs::remove_all(leftover, error);
    if (error) {
        diag::warning("some files of a deleted neighborhood are left in " + paths::utf8Text(leftover.filename()) + ": " + error.message());
    }
}

int removeDeletedNeighborhoods(const fs::path& saveFolder) {
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator it(saveFolder, error), end; !error && it != end; it.increment(error)) {
        if (deletedName(it->path()) && ownFolder(it->path())) {
            found.push_back(it->path());
        }
    }
    for (const auto& path : found) {
        removeDeletedNeighborhood(path);
    }
    return static_cast<int>(found.size());
}

} // namespace ts2::content
