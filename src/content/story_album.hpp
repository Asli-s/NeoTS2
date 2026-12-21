#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// A page of a neighborhood's story album: its picture and its text. A shipped album's pages have no
// text of their own but the UIText string `textResource` names (the table in its high 16 bits, the
// string counted from 1 in its low 16), 0 for none. Which one the game shows when a page has both is
// not known yet.
struct StoryPage {
    std::filesystem::path picture;  // the snapshot, a 400 by 300 JPEG
    std::string text;
    std::uint32_t textResource = 0;
};

// The pages of a story album's entry file (Storytelling/webentry_<number>.xml), in their order. Each
// page's picture is in `folder`. A page whose picture's name isn't a plain file name is left out.
std::vector<StoryPage> parseStoryAlbum(std::string_view xml, const std::filesystem::path& folder);

// The story album of the neighborhood numbered `neighborhood` (its identity resource's number): the
// album of that number in the Storytelling folder beside its package. Empty when it has none.
std::vector<StoryPage> readStoryAlbum(const std::filesystem::path& neighborhoodFolder, std::int32_t neighborhood);

// The files of these story albums in a Storytelling folder: each album's entry file
// webentry_<number>.xml and its pictures snapshot_<number>_*.jpg and thumbnail_<number>_*.jpg, with
// case ignored in the names. Album 0 has no files.
std::vector<std::filesystem::path> storyAlbumFiles(const std::filesystem::path& folder, const std::vector<std::uint32_t>& albums);

// Gives each main neighborhood's shipped story album its neighborhood's number, as the game does on
// the way to the main menu. A pack ships its neighborhood's album in the neighborhood's Storytelling
// folder as webentry_<n>.album, with pictures snapshot_<n>_*.jpg and thumbnail_<n>_*.jpg. The album
// becomes webentry_<id>.xml, its pictures take the id too, and the names and <ID> inside follow.
// Returns how many albums it took.
int importShippedStoryAlbums(const std::filesystem::path& neighborhoods);

} // namespace ts2::content
