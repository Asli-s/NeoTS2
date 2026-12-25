#pragma once

#include "paths/save_folders.hpp"

#include <filesystem>
#include <string>

namespace ts2::content {

struct DeletedNeighborhood {
    std::string problem;             // why nothing was deleted, for the log, empty when it was
    std::filesystem::path leftover;  // what is left to remove with removeDeletedNeighborhood
};

// Deletes a neighborhood of the save folder with every place added to it: colleges, downtowns, shops
// and vacations. Its folder is moved aside in one step, so a file another program has open stops it
// before anything is lost. Its packages also leave userProps.xml's lists of visited neighborhoods, as a
// new neighborhood can get the same name.
DeletedNeighborhood deleteNeighborhood(const paths::SaveFolderLock& lock, const std::filesystem::path& folder);

// Removes the files of a deleted neighborhood, which can take a while. What a crash leaves goes with
// the next save's leftovers.
void removeDeletedNeighborhood(const std::filesystem::path& leftover);

// Removes every deleted neighborhood still beside the save folder's Neighborhoods. Returns how many.
int removeDeletedNeighborhoods(const std::filesystem::path& saveFolder);

} // namespace ts2::content
