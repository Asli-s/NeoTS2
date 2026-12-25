#pragma once

#include "formats/tga.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ts2::content {

// The width and height of a snapshot for the Snapshot Size option (1 to 3). Other values give the
// largest.
std::array<unsigned, 2> snapshotSize(int option);
// Its JPEG quality, up to 100, for the Snapshot Quality option (1 to 3). Other values give the best.
int snapshotQuality(int option);

// Writes a snapshot of a story album and its thumbnail into a neighborhood's Storytelling folder:
// snapshot_<album>_<number>.jpg and thumbnail_<album>_<number>.jpg, both numbers in hexadecimal.
// Both files are written or neither, and a file that is there already is never replaced. False when
// they can't be written. A photo from a Sim's camera has its place's letter before both names, 0 for
// none.
bool storeSnapshot(const std::filesystem::path& storytelling, std::uint32_t album, std::uint32_t number,
                   const tga::Pixels& picture, int quality, char place = 0);

// Whether the message about snapshots has been shown for this album, by the user folder's
// Storytelling/AlbumHelpHistory.inf: a section named after the album holding HelpHistory=1.
bool snapshotHelpShown(const std::filesystem::path& userFolder, std::uint32_t album);
void rememberSnapshotHelp(const std::filesystem::path& userFolder, std::uint32_t album);

} // namespace ts2::content
