#include "content/object_thumbnails.hpp"

#include <vector>

#include "diag/log.hpp"
#include "formats/dbpf_append.hpp"
#include "formats/hash.hpp"
#include "formats/image.hpp"

#include <string>

namespace ts2::content {

namespace {


char lowered(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

} // namespace

ObjectThumbnails::ObjectThumbnails(const std::filesystem::path& file, std::uint32_t type) : file_(file), type_(type) {
    std::error_code ec;
    if (file.empty() || !std::filesystem::is_regular_file(file, ec)) {
        return;
    }
    try {
        const auto& entries = package_.emplace(file).entries();
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& k = entries[i].key;
            if (k.type == type_) {
                entries_.emplace(std::pair{k.instance, k.instanceHigh}, i);
            }
        }
    } catch (const std::exception&) {
        entries_.clear();
        package_.reset();
    }
}

std::optional<std::uint32_t> ObjectThumbnails::key(std::uint32_t group, std::string_view modelName) {
    std::string lowName;
    for (const char c : modelName) {
        lowName += lowered(c);
    }
    if (lowName.empty() || lowName == "embedded") {
        return std::nullopt;
    }
    return hash::crc32(std::to_string(static_cast<std::int32_t>(group)) + lowName);
}

std::optional<tga::Pixels> ObjectThumbnails::picture(std::uint32_t group, std::string_view modelName, std::uint32_t maxSide) {
    const auto low = key(group, modelName);
    return low ? pictureAt(group, *low, maxSide) : std::nullopt;
}

std::uint32_t ObjectThumbnails::colourKey(std::uint32_t group, std::string_view model, std::string_view subset, std::string_view material) {
    std::string text = std::to_string(static_cast<std::int32_t>(group));
    std::string m;
    for (const char c : model) {
        m += lowered(c);
    }
    constexpr std::string_view kCres = "_cres";
    if (m.size() > kCres.size() && m.ends_with(kCres)) {
        m.resize(m.size() - kCres.size());
    }
    text += m;
    for (const std::string_view part : {subset, material}) {
        for (const char c : part) {
            text += lowered(c);
        }
    }
    return hash::crc32(text);
}

std::optional<tga::Pixels> ObjectThumbnails::pictureAt(std::uint32_t group, std::uint32_t low, std::uint32_t maxSide) {
    if (!package_) {
        return std::nullopt;
    }
    // Pictures the game cached earlier on were filed with high instance 0.
    auto found = entries_.find({low, group});
    if (found == entries_.end()) {
        found = entries_.find({low, 0u});
    }
    if (found == entries_.end()) {
        return std::nullopt;
    }
    try {
        return image::decode(package_->read(package_->entries().at(found->second)), maxSide);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool storeThumbnail(const std::filesystem::path& file, const dbpf::ResourceKey& key, const tga::Pixels& picture) {
    const std::pair<dbpf::ResourceKey, tga::Pixels> one{key, picture};
    return storeThumbnails(file, std::span(&one, 1));
}

bool storeThumbnails(const std::filesystem::path& file, std::span<const std::pair<dbpf::ResourceKey, tga::Pixels>> pictures) {
    std::error_code ec;
    if (file.empty() || !std::filesystem::is_regular_file(file, ec)) {
        return false;
    }
    std::vector<dbpf::StoredResource> stored;
    for (const auto& [key, picture] : pictures) {
        auto jpeg = image::encodeJpegWithAlpha(picture);
        if (!jpeg.empty()) {
            const auto size = static_cast<std::uint32_t>(jpeg.size());
            stored.push_back({key, std::move(jpeg), false, size});
        }
    }
    if (stored.empty()) {
        return false;
    }
    try {
        if (const std::string trouble = dbpf::appendToPackage(file, stored); !trouble.empty()) {
            diag::warnOnce("thumbnails: " + trouble);
        }
    } catch (const std::exception& e) {
        diag::warnOnce(std::string("thumbnails: a drawn picture can't be kept: ") + e.what());
        return false;
    }
    return true;
}

bool ObjectThumbnails::store(std::uint32_t group, std::uint32_t low, const tga::Pixels& picture) {
    if (package_) {
        package_->close();
    }
    const bool stored = storeThumbnail(file_, {type_, 0xFFFFFFFF, low, group}, picture);
    *this = ObjectThumbnails(file_, type_);
    return stored;
}

} // namespace ts2::content
