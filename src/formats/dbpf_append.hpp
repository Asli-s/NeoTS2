#pragma once

#include "formats/dbpf_writer.hpp"

#include <filesystem>
#include <span>
#include <string>

namespace ts2::dbpf {

// Adds resources to a package file in place, as the game adds the pictures it draws to the user
// folder's Thumbnails caches. Each goes into the smallest hole that holds it, else at the end of the
// file, as do a new index and hole list. The header is written last, so the file reads as before
// until then. An added key the package already has replaces that resource. What the old one and the
// old lists took becomes holes for the next time. Once holes take more than 15% of the rest, the
// package is written again without them. Another reader of the file must open it again to see what
// was added, and must not read a resource that was replaced.
// Throws when the file is not a DBPF 1 package with index 7.1 or 7.2 or looks broken, another program
// is writing it, a key is added twice or needs an instance-high field the index lacks, or the file
// can't be written.
// Returns why a package due for packing could not be packed, empty when nothing went wrong. The
// resources are added all the same.
[[nodiscard]] std::string appendToPackage(const std::filesystem::path& file, std::span<const StoredResource> added);

} // namespace ts2::dbpf
