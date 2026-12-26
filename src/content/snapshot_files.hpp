#pragma once

#include "formats/tga.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ts2::content {

// The width and height of a snapshot for the Snapshot Size option (1 to 3). Other values give the
// largest. The original game's are 200x150, 400x300 and 600x450.
std::array<unsigned, 2> snapshotSize(int option);
// Its JPEG quality, up to 100, for the Snapshot Quality option (1 to 3). Other values give the best.
int snapshotQuality(int option);

// Writes a snapshot and its thumbnail (see AlbumPhoto for their names). Both are written or neither,
// and a file already there is never replaced.
bool storeSnapshot(const std::filesystem::path& storytelling, std::uint32_t album, std::uint32_t number,
                   const tga::Pixels& picture, int quality, char place = 0);

// Whether the message about snapshots has been shown for this album, by the user folder's
// Storytelling/AlbumHelpHistory.inf: a section named after the album holding HelpHistory=1.
bool snapshotHelpShown(const std::filesystem::path& userFolder, std::uint32_t album);
void rememberSnapshotHelp(const std::filesystem::path& userFolder, std::uint32_t album);

} // namespace ts2::content
