#pragma once

#include "formats/dbpf_writer.hpp"

#include <filesystem>
#include <span>
#include <string>

namespace ts2::dbpf {

// Adds resources to a package file in place, as the game adds pictures to the Thumbnails caches. A key
// the package already has replaces that resource. New data goes into the smallest hole that holds it,
// else at the file's end, and the header is written last, so the file reads as before until then.
// Once holes take more than 15% of the rest, the package is written again without them.
// Another reader must open the file again to see what was added.
//
// Throws when the package is broken or of another version, is being written elsewhere or can't be
// written, or when a key is added twice or doesn't fit its index. Returns why a package due for
// packing wasn't packed, else an empty text. The resources are added all the same.
[[nodiscard]] std::string appendToPackage(const std::filesystem::path& file, std::span<const StoredResource> added);

} // namespace ts2::dbpf
