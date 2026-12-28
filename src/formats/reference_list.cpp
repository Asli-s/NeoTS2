#include "formats/reference_list.hpp"

#include "formats/binary_reader.hpp"
#include "formats/propset.hpp"

#include <charconv>

namespace ts2::reflist {

std::vector<scenegraph::Link> parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.u32();  // 0xDEADBEEF
    const std::uint32_t version = r.u32();
    const std::uint32_t count = r.u32();
    std::vector<scenegraph::Link> links;
    for (std::uint32_t i = 0; i < count && r.remaining() >= (version >= 2 ? 16u : 12u); ++i) {
        scenegraph::Link l;
        l.type = r.u32();
        l.group = r.u32();
        l.instance = r.u32();
        if (version >= 2) {
            l.instanceHigh = r.u32();
        }
        links.push_back(l);
    }
    return links;
}

namespace {

std::uint32_t keyField(const std::map<std::string, std::string>& properties, const std::string& name) {
    const auto it = properties.find(name);
    if (it == properties.end() || !it->second.starts_with('-')) {
        return propset::number(properties, name);
    }
    std::int32_t value = 0;
    const char* const text = it->second.data();
    const auto [end, error] = std::from_chars(text, text + it->second.size(), value);
    return error == std::errc{} ? static_cast<std::uint32_t>(value) : 0;
}

} // namespace

scenegraph::Link keyInFields(const std::map<std::string, std::string>& properties, const std::string& name, std::uint32_t packageGroup) {
    constexpr std::uint32_t kThisPackage = 0xFFFFFFFF;
    const std::uint32_t group = keyField(properties, name + "groupid");
    return {keyField(properties, name + "restypeid"), group == kThisPackage ? packageGroup : group, keyField(properties, name + "id"), 0};
}

std::vector<std::uint8_t> write(std::span<const scenegraph::Link> links) {
    constexpr std::uint32_t kMagic = 0xDEADBEEF, kVersion = 2;
    std::vector<std::uint8_t> out;
    const auto put = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    put(kMagic);
    put(kVersion);
    put(static_cast<std::uint32_t>(links.size()));
    for (const scenegraph::Link& l : links) {
        put(l.type);
        put(l.group);
        put(l.instance);
        put(l.instanceHigh);
    }
    return out;
}

} // namespace ts2::reflist
