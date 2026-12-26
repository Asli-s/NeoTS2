#pragma once

#include "content/story_album.hpp"
#include "formats/tga.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {

// A photo in a neighborhood's Storytelling folder: <place>snapshot_<album>_<number>.jpg and its small
// copy <place>thumbnail_<album>_<number>.jpg. `place` is the letter of the kind of neighborhood a
// Sim's camera took it in, 0 for a snapshot the player took, whose names have no letter.
struct AlbumPhoto {
    char place = 0;
    std::uint32_t album = 0, number = 0;
};

// The letter for a neighborhood type: t for the Island, m for the Mountains, f for the Far East and n
// for any other.
char photoPlace(int neighborhoodType);

std::filesystem::path photoPicture(const std::filesystem::path& storytelling, const AlbumPhoto& photo);
std::filesystem::path photoThumbnail(const std::filesystem::path& storytelling, const AlbumPhoto& photo);

// A photo's picture, nothing when it can't be read or its file is larger than any photo is.
std::optional<tga::Pixels> readPhoto(const std::filesystem::path& file);

// The photos Sims' cameras took for this album, the newest first. Each has its thumbnail, but maybe
// no picture.
std::vector<AlbumPhoto> cameraPhotos(const std::filesystem::path& storytelling, std::uint32_t album);

std::vector<AlbumPhoto> playerSnapshots(const std::filesystem::path& storytelling, std::uint32_t album);

StoryEntry entryFor(const AlbumPhoto& photo);
std::optional<AlbumPhoto> photoOf(const StoryEntry& entry);

bool isPhotoCopy(const std::filesystem::path& storytelling, const AlbumPhoto& photo);

// Copies a photo into another album under the same number, dated now. A copy already there stays.
// Nothing when a file can't be copied.
std::optional<AlbumPhoto> copyPhoto(const std::filesystem::path& storytelling, const AlbumPhoto& photo, std::uint32_t album);
void removePhoto(const std::filesystem::path& storytelling, const AlbumPhoto& photo);

// A photo album ordered from the photo organizer, its entry file webentry_<number>.xml in the
// Storytelling folder.
struct PhotoAlbum {
    std::uint32_t number = 0;
    std::uint32_t family = 0, lot = 0;
    std::string familyName, neighborhoodName, lotName, title;
    std::vector<AlbumPhoto> photos;
};

bool writePhotoAlbum(const std::filesystem::path& storytelling, const PhotoAlbum& album);

// The photos of an album, in their order. Empty when it has no entry file.
std::vector<AlbumPhoto> readPhotoAlbum(const std::filesystem::path& storytelling, std::uint32_t album);

} // namespace ts2::content
