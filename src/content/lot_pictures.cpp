#include "content/lot_pictures.hpp"

#include "formats/rcol.hpp"
#include "formats/texture_writer.hpp"

#include <format>
#include <map>
#include <stdexcept>
#include <utility>
#include <variant>

namespace ts2::content {

namespace {

// Any number of this kind will do, as the game puts the lot file's own in its place.
constexpr std::uint32_t kGroup = 0x6F000001;

std::string ownName(std::string_view name) {
    return std::format("#0x{:08x}!{}", kGroup, name);
}

// A texture resource with one level of raw 32-bit pixels, as the game saves its paintings.
std::vector<std::uint8_t> textureResource(const std::string& name, const tga::Pixels& image) {
    constexpr std::uint32_t kRaw32 = 1;
    const std::size_t size = std::size_t{image.width} * image.height * 4;
    if (image.width == 0 || image.height == 0 || image.width > texture::kMostSide || image.height > texture::kMostSide || image.rgba.size() < size) {
        throw std::runtime_error("a lot picture without pixels");
    }
    std::vector<std::uint8_t> pixels(image.rgba.begin(), image.rgba.begin() + static_cast<std::ptrdiff_t>(size));
    for (std::size_t i = 0; i < size; i += 4) {
        std::swap(pixels[i], pixels[i + 2]);
    }
    texture::Levels levels{image.width, image.height, kRaw32, {}};
    levels.levels.push_back(std::move(pixels));
    return texture::write(ownName(name + "_txtr"), levels, ownName(name));
}

} // namespace

std::string_view lotPictureName(std::string_view material) {
    const std::size_t bang = material.find('!');
    const std::string_view group = material.substr(0, bang);
    const bool ofFile = group.size() > 5 && (group.starts_with("#0x6") || group.starts_with("##0x6"));
    if (bang == std::string_view::npos || !ofFile) {
        return {};
    }
    const char second = group[group.find('6') + 1];
    return second == 'f' || second == 'F' ? material.substr(bang + 1) : std::string_view{};
}

std::string lotPictureMaterial(std::string_view name) {
    return ownName(name);
}

std::string paintingName(std::uint32_t number) {
    return std::format("painting_{:08x}", number);
}

std::string customPictureName(std::uint32_t number, bool draft) {
    return std::format("custom_{}_{:08x}", draft ? "draft" : "painting", number);
}

LotPicture makeLotPicture(std::string name, std::span<const std::uint8_t> base, const tga::Pixels& image) {
    rcol::Resource resource = rcol::read(base);
    auto* material = resource.blocks.size() == 1 ? std::get_if<rcol::Material>(&resource.blocks[0]) : nullptr;
    if (material == nullptr) {
        throw std::runtime_error("a lot picture's material isn't one material");
    }
    std::map<std::string, std::string> properties(material->properties.begin(), material->properties.end());
    properties["stdMatBaseTextureName"] = name;
    properties["stdMatBaseTextureEnabled"] = "true";
    properties["kRemoveFromSegmentWhenUnused"] = "true";
    material->properties.assign(properties.begin(), properties.end());
    material->description = name;
    material->name.name = ownName(name + "_txmt");
    LotPicture out;
    out.material = rcol::write(resource);
    out.texture = textureResource(name, image);
    out.name = std::move(name);
    return out;
}

} // namespace ts2::content
