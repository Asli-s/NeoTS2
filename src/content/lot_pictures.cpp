#include "content/lot_pictures.hpp"

#include "formats/rcol.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <stdexcept>
#include <variant>

namespace ts2::content {

namespace {

// Any number of this kind will do, as the game puts the lot file's own in its place.
constexpr std::uint32_t kGroup = 0x6F000001;
constexpr std::uint32_t kTexture = 0x1C4A276C;

class Bytes {
public:
    void word(std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            out_.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
        }
    }
    void byte(std::uint8_t value) { out_.push_back(value); }
    void text(std::string_view text) {
        if (text.size() > 0x7F) {
            throw std::runtime_error("a lot picture's name is too long");
        }
        byte(static_cast<std::uint8_t>(text.size()));
        out_.insert(out_.end(), text.begin(), text.end());
    }
    std::vector<std::uint8_t> take() { return std::move(out_); }

private:
    std::vector<std::uint8_t> out_;
};

std::string ownName(std::string_view name) {
    return std::format("#0x{:08x}!{}", kGroup, name);
}

// A texture resource with one level of raw 32-bit pixels, as the game saves its paintings.
std::vector<std::uint8_t> textureResource(const std::string& name, const tga::Pixels& image) {
    constexpr std::uint32_t kHeader = 0xFFFF0001, kVersion = 9, kNameVersion = 2, kRaw32 = 1, kOne = 0x3F800000, kTen = 0x41200000;
    const std::size_t size = std::size_t{image.width} * image.height * 4;
    if (image.width == 0 || image.height == 0 || image.width > tga::kMaxSide || image.height > tga::kMaxSide || image.rgba.size() < size) {
        throw std::runtime_error("a lot picture without pixels");
    }
    Bytes out;
    out.word(kHeader);
    out.word(0);
    out.word(1);
    out.word(kTexture);
    out.text("cImageData");
    out.word(kTexture);
    out.word(kVersion);
    out.text("cSGResource");
    out.word(0);
    out.word(kNameVersion);
    out.text(ownName(name + "_txtr"));
    out.word(image.width);
    out.word(image.height);
    out.word(kRaw32);
    out.word(1);
    out.word(kOne);
    out.word(1);
    out.word(0);
    out.text(ownName(name));
    out.word(1);
    out.byte(0);
    out.word(static_cast<std::uint32_t>(size));
    auto bytes = out.take();
    bytes.reserve(bytes.size() + size + 8);
    for (std::size_t i = 0; i < size; i += 4) {
        const std::uint8_t* p = image.rgba.data() + i;
        bytes.insert(bytes.end(), {p[2], p[1], p[0], p[3]});
    }
    Bytes end;
    end.word(0xFFFFFFFF);
    end.word(kTen);
    const auto tail = end.take();
    bytes.insert(bytes.end(), tail.begin(), tail.end());
    return bytes;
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
