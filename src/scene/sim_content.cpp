#include "scene/sim_content.hpp"

#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "scene/outfit_properties.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>

namespace ts2::scene {

namespace sg = scenegraph;

namespace {

constexpr std::uint32_t kAgeData = 0xAC598EAC, kPartProperties = 0xEBCF3E27, kShape = 0xFC6EB1F7, kMaterial = 0x49596978;
constexpr std::uint32_t kSkinTone = 0x2C1FD8A1, kMakeup = 0x0C1FE246;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
// Body, top, bottom, face, hair, accessory, in the game's order.
constexpr std::array<std::uint32_t, 6> kParts{8, 4, 0x10, 2, 1, 0x20};
constexpr std::uint32_t kFacePart = 2;
constexpr std::uint32_t kAlwaysPacked = 0x80;  // an outfit category
constexpr std::uint32_t kMostListEntries = 256;

std::string lowerCase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::optional<sg::Link> linkAt(const std::vector<sg::Link>& links, const std::map<std::string, std::string>& properties, const std::string& name) {
    if (!properties.contains(name)) {
        return std::nullopt;
    }
    const std::uint32_t at = propset::number(properties, name);
    return at < links.size() ? std::optional(links[at]) : std::nullopt;
}

// The name may give the group ("##0x...!").
sg::Link materialKey(std::string name) {
    std::uint32_t group = sg::kScenegraphGroup;
    const std::size_t digits = name.starts_with("##0x") ? 4 : name.starts_with("#0x") ? 3 : 0;
    if (const std::size_t mark = digits > 0 ? name.find('!', digits) : std::string::npos; mark != std::string::npos) {
        std::uint32_t named = 0;
        const char* end = name.data() + mark;
        if (const auto read = std::from_chars(name.data() + digits, end, named, 16); read.ec == std::errc{} && read.ptr == end) {
            group = named;
        }
        name.erase(0, mark + 1);
    }
    if (!lowerCase(name).ends_with("_txmt")) {
        name += "_txmt";
    }
    const auto key = hash::scenegraphKey(name);
    return {kMaterial, group, key.instance, key.instanceHigh};
}

// Places in the age data's reference list.
std::vector<std::uint32_t> listedParts(const std::map<std::string, std::string>& age, std::uint32_t category, std::uint32_t part) {
    const std::uint32_t lists = std::min<std::uint32_t>(propset::number(age, "listcnt"), static_cast<std::uint32_t>(age.size()));
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < lists; ++i) {
        const std::string n = std::to_string(i);
        if (propset::number(age, "lk" + n) != (category << 16 | part)) {
            continue;
        }
        out.clear();
        const std::uint32_t count = std::min(propset::number(age, "ls" + n), kMostListEntries);
        for (std::uint32_t j = 0; j < count; ++j) {
            out.push_back(propset::number(age, "le" + n + "_" + std::to_string(j)));
        }
    }
    return out;
}

} // namespace

DownloadOverlays downloadOverlays(content::ResourceIndex& downloads) {
    DownloadOverlays out;
    for (const auto& r : downloads.resources()) {
        if (r.entry.key.type != kSkinTone && r.entry.key.type != kMakeup) {
            continue;
        }
        try {
            const auto set = propset::parse(downloads.read(r));
            if (const auto family = set.find("family"); family != set.end()) {
                out.emplace(lowerCase(family->second), &r);
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("sim content: makeup that can't be read is left out: ") + ex.what());
        }
    }
    return out;
}

std::vector<std::size_t> simContent(Assets& assets, const std::filesystem::path& characterFile, const content::ResourceIndex& downloads,
                                    const DownloadOverlays& overlays) {
    std::vector<std::size_t> out;
    const auto useResource = [&](const content::ResourceIndex::Resource& r) {
        const std::size_t package = downloads.packageNumber(r.package);
        if (std::find(out.begin(), out.end(), package) == out.end()) {
            out.push_back(package);
        }
    };
    const auto use = [&](const sg::Link& key) {
        if (key.group == kLocalGroup) {
            return;  // in the Sim's own file
        }
        if (const auto* r = downloads.find({key.type, key.group, key.instance, key.instanceHigh}); r != nullptr) {
            useResource(*r);
        }
    };
    const Assets::CharacterInUse inUse(assets, characterFile);
    const auto ageBytes = assets.byKey({kAgeData, kLocalGroup, 1, 0}), listBytes = assets.byKey({reflist::kType, kLocalGroup, 1, 0});
    if (!ageBytes || !listBytes) {
        return out;
    }
    const auto age = propset::parse(*ageBytes);
    const auto parts = reflist::parse(*listBytes);
    for (const std::uint32_t category : {kAlwaysPacked, propset::number(age, "activecat")}) {
        for (const std::uint32_t part : kParts) {
            for (const std::uint32_t entry : listedParts(age, category, part)) {
                if (entry >= parts.size() || parts[entry].type != kPartProperties) {
                    continue;
                }
                const sg::Link& set = parts[entry];
                use(set);
                const auto setBytes = assets.skinResource(set), setList = assets.skinResource({reflist::kType, set.group, set.instance, set.instanceHigh});
                if (!setBytes || !setList) {
                    continue;
                }
                try {
                    const auto properties = propset::parse(*setBytes);
                    const auto links = reflist::parse(*setList);
                    if (const auto shape = linkAt(links, properties, "shapekeyidx")) {
                        use(*shape);
                    }
                    if (const auto model = linkAt(links, properties, "resourcekeyidx")) {
                        use(*model);
                        const auto modelBytes = assets.byKey(*model);
                        for (const auto& link : modelBytes ? sg::parseResourceNode(*modelBytes).container.links : std::vector<sg::Link>{}) {
                            const auto shape = link.type == kShape ? assets.byKey(link) : std::nullopt;
                            for (const auto& piece : shape ? sg::parseShape(*shape).parts : std::vector<sg::ShapePart>{}) {
                                if (!piece.material.empty()) {
                                    use(materialKey(piece.material));
                                }
                            }
                        }
                    }
                    if (part == kFacePart) {
                        for (const std::string& family : faceOverlayFamilies(assets, set)) {
                            const auto [from, to] = overlays.equal_range(family);
                            std::for_each(from, to, [&](const auto& overlay) { useResource(*overlay.second); });
                        }
                    }
                    const auto overrides = std::min<std::size_t>(propset::number(properties, "numoverrides"), properties.size());
                    for (std::size_t k = 0; k < overrides; ++k) {
                        if (const auto material = linkAt(links, properties, "override" + std::to_string(k) + "resourcekeyidx")) {
                            use(*material);
                        }
                    }
                } catch (const std::exception& ex) {
                    diag::warnOnce(std::string("sim content: a part that can't be read is left out: ") + ex.what());
                }
            }
        }
    }
    return out;
}

} // namespace ts2::scene
