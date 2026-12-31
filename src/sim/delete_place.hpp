#pragma once

#include "formats/fcns.hpp"
#include "paths/save_folders.hpp"

#include <filesystem>
#include <string>

namespace ts2::sim {

// Deletes an added place with its lots, picture and video. Its households move to the family bin first and
// the Sims' character files stay. A failure leaves everything as it was. Returns why nothing was deleted,
// empty when it was.
std::string deletePlace(const paths::SaveFolderLock& lock, const std::filesystem::path& package, const fcns::Tunings* tunings);

} // namespace ts2::sim
