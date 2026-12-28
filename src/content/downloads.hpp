#pragma once

#include "content/resource_index.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace ts2::content {

// The .package files in a save folder in the game's load order. The game walks the whole folder, not
// just Downloads, so Body Shop parts in SavedSims count too. Files and folders sort together by their
// capital letters, so "a_b" comes after "abc". Later packages override earlier ones and all override the
// install. Characters, Lots, LotCatalog, Thumbnails, .files and .sgfiles folders are left out at any depth.
[[nodiscard]] std::vector<std::filesystem::path> downloadPackages(const std::filesystem::path& saveFolder);

// The group of a package's own resources, those saved in group 0xFFFFFFFF: from its file name up
// to the first dot, ignoring case. So a mod named UIText.package files under the game's UIText group.
[[nodiscard]] std::uint32_t packageNameGroup(const std::filesystem::path& package);

// Chooses a save folder's Downloads for addDownloads, reading only the packages that changed since
// `indexFile` was saved, and saving it again if any did. Each package's index is read here once,
// however many content indexes take it. No file is kept when `indexFile` is empty. Call before
// anything loads on another thread.
void loadDownloads(const std::filesystem::path& saveFolder, const std::filesystem::path& indexFile);

// Chooses these packages for addDownloads, reading each.
void useDownloads(const std::vector<std::filesystem::path>& packages);

// Has every later addDownloads take in this package of Downloads again after the chosen ones, as it was
// written or changed since they were read.
void addWrittenDownload(const std::filesystem::path& package);

[[nodiscard]] std::vector<std::filesystem::path> writtenDownloads();

void downloadChanged();

// Deletes the file of a package of Downloads for good and leaves it out of every later addDownloads.
// Indexes that hold it already go on reading its resources from memory, as something on the lot may
// use them. False, with nothing changed, for a file that is neither chosen nor written since, or that
// can't be deleted.
bool deleteDownload(const std::filesystem::path& package);

// Whether deleteDownload deleted this package.
[[nodiscard]] bool downloadDeleted(const std::filesystem::path& package);

// The .txt and .nlo files in Downloads. Most are readmes.
[[nodiscard]] std::vector<std::filesystem::path> downloadTexts();

[[nodiscard]] std::vector<std::filesystem::path> downloadsWith(std::uint32_t type);

// The packages load either way, so what is in use already stays. Only the catalogs leave custom content out.
void allowCustomContent(bool allowed);
[[nodiscard]] bool customContentAllowed();

// A number that changes whenever other packages are chosen, never 0.
[[nodiscard]] std::uint64_t downloadsChoice();

// Also changes when a package is written, changed or deleted, never 0.
[[nodiscard]] std::uint64_t downloadsVersion();

// Made from the names, sizes and times of the files. The neighborhoods' own packages, which every save changes,
// aren't counted.
[[nodiscard]] std::uint64_t downloadsStamp();

// Adds the chosen packages after what `index` holds, so they override it. A package that can't be
// read is left out, and logged when first read. Returns how many were added.
std::size_t addDownloads(ResourceIndex& index);

} // namespace ts2::content
