#include "sim/young_adult_file.hpp"

#include "formats/dbpf_writer.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/scenegraph.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPartType = 0xEBCF3E27, kResourceListType = 0xAC506764, kModelType = 0xE519C933, kShapeType = 0xFC6EB1F7,
                        kMaterialType = 0x49596978, kOwnGroup = 0xFFFFFFFF;
constexpr std::uint32_t kTeen = 4, kAdult = 8, kYoungAdult = 0x40;

struct OwnPart {
    dbpf::ResourceKey key;
    std::vector<propset::Property> properties;
    std::vector<scenegraph::Link> links;
};

const propset::Property* find(const OwnPart& part, std::string_view name) {
    const auto at = std::ranges::find(part.properties, name, &propset::Property::name);
    return at != part.properties.end() ? &*at : nullptr;
}

std::uint32_t number(const OwnPart& part, std::string_view name) {
    const auto* found = find(part, name);
    return found != nullptr ? found->word : 0;
}

class File {
public:
    explicit File(std::span<const std::uint8_t> bytes) : reader_(bytes) {
        for (const auto& entry : reader_.entries()) {
            entries_.emplace(entry.key, entry);
        }
    }

    std::vector<OwnPart> parts(std::uint32_t age, std::uint32_t gender) {
        std::vector<OwnPart> found;
        for (const auto& entry : reader_.entries()) {
            if (entry.key.type != kPartType) {
                continue;
            }
            auto properties = propset::readBinary(reader_.read(entry));
            const auto list = body({kResourceListType, entry.key.group, entry.key.instance, entry.key.instanceHigh});
            if (!properties || !list) {
                continue;
            }
            OwnPart part{entry.key, std::move(*properties), reflist::parse(*list)};
            if (number(part, "age") == age && number(part, "gender") == gender) {
                found.push_back(std::move(part));
            }
        }
        return found;
    }

    std::string faceMaterial(const OwnPart& part) {
        const std::uint32_t at = number(part, "resourcekeyidx");
        const auto model = at < part.links.size() && part.links[at].type == kModelType ? body(keyOf(part.links[at])) : std::nullopt;
        if (!model) {
            return {};
        }
        for (const auto& link : scenegraph::parseContainer(*model).links) {
            const auto shape = link.type == kShapeType ? body(keyOf(link)) : std::nullopt;
            if (!shape) {
                continue;
            }
            for (const auto& drawn : scenegraph::parseShape(*shape).parts) {
                if (drawn.group == "face") {
                    return drawn.material;
                }
            }
        }
        return {};
    }

    std::optional<dbpf::ResourceKey> materialKey(std::string_view name) {
        if (name.starts_with('#')) {
            if (const std::size_t bang = name.find('!'); bang != std::string_view::npos) {
                name.remove_prefix(bang + 1);
            }
        }
        const auto key = hash::scenegraphKey(std::string(name) + "_txmt");
        const dbpf::ResourceKey own{kMaterialType, kOwnGroup, key.instance, key.instanceHigh};
        return entries_.contains(own) ? std::optional(own) : std::nullopt;
    }

private:
    static dbpf::ResourceKey keyOf(const scenegraph::Link& link) { return {link.type, link.group, link.instance, link.instanceHigh}; }

    std::optional<std::vector<std::uint8_t>> body(const dbpf::ResourceKey& key) {
        const auto at = entries_.find(key);
        return at != entries_.end() ? std::optional(reader_.read(at->second)) : std::nullopt;
    }

    dbpf::Package reader_;
    std::unordered_map<dbpf::ResourceKey, dbpf::IndexEntry, dbpf::ResourceKeyHash> entries_;
};

void setNumber(std::vector<propset::Property>& properties, const std::string& name, std::uint32_t value) {
    const auto at = std::ranges::find(properties, name, &propset::Property::name);
    if (at != properties.end()) {
        at->word = value;
    } else {
        properties.push_back({propset::kUintType, name, value, {}, {}});
    }
}

} // namespace

std::optional<std::vector<std::uint8_t>> withYoungAdultParts(std::span<const std::uint8_t> characterFile, std::uint32_t gender) {
    File file(characterFile);
    std::string teenFace;
    for (const auto& part : file.parts(kTeen, gender)) {
        if (teenFace = file.faceMaterial(part); !teenFace.empty()) {
            break;
        }
    }
    auto adult = file.parts(kAdult, gender);
    const auto face = std::ranges::find_if(adult, [&](const OwnPart& part) { return !file.faceMaterial(part).empty(); });
    const auto material = file.materialKey(teenFace);
    if (teenFace.empty() || face == adult.end() || !material) {
        return std::nullopt;
    }
    std::erase_if(face->properties, [](const propset::Property& p) { return p.name.starts_with("override"); });
    setNumber(face->properties, "numoverrides", 1);
    face->properties.push_back({propset::kStringType, "override0subset", 0, "face", {}});
    setNumber(face->properties, "override0resourcekeyidx", static_cast<std::uint32_t>(face->links.size()));
    face->links.push_back({material->type, material->group, material->instance, material->instanceHigh});
    std::rotate(adult.begin(), face, face + 1);

    dbpf::PackageImage package = dbpf::readImage(characterFile);
    std::set<std::uint32_t> taken;
    for (const auto& r : package.resources) {
        if (r.key.type == kPartType || r.key.type == kResourceListType) {
            taken.insert(r.key.instance);
        }
    }
    const auto add = [&](const dbpf::ResourceKey& key, const std::vector<std::uint8_t>& body) {
        package.dataOrder.push_back(package.resources.size());
        package.resources.push_back(dbpf::storeResource(key, body));
    };
    std::uint32_t instance = 2;
    for (auto& part : adult) {
        while (taken.contains(instance)) {
            ++instance;
        }
        taken.insert(instance);
        setNumber(part.properties, "age", kYoungAdult);
        add({kPartType, kOwnGroup, instance, 0}, propset::writeBinary(part.properties));
        add({kResourceListType, kOwnGroup, instance, 0}, reflist::write(part.links));
    }
    return dbpf::writeImage(package);
}

} // namespace ts2::sim
