#include "sim/template_wardrobes.hpp"

#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::size_t kListHeader = 12;  // 0xDEADBEEF, version, count
constexpr std::uint32_t kLongLinks = 2;  // reference list version whose links carry a high instance

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

std::uint32_t readU32(std::span<const std::uint8_t> data, std::size_t at) {
    return data[at] | data[at + 1] << 8 | data[at + 2] << 16 | static_cast<std::uint32_t>(data[at + 3]) << 24;
}

const dbpf::StoredResource* find(const dbpf::PackageImage& package, std::uint32_t type, std::uint32_t group, std::uint32_t instance) {
    const auto it = std::find_if(package.resources.begin(), package.resources.end(), [&](const dbpf::StoredResource& r) {
        return r.key.type == type && r.key.group == group && r.key.instance == instance && r.key.instanceHigh == 0;
    });
    return it == package.resources.end() ? nullptr : &*it;
}

bool namesCollection(const std::vector<scenegraph::Link>& links, std::uint32_t household) {
    return std::any_of(links.begin(), links.end(), [&](const scenegraph::Link& l) { return l.type == kWardrobeType && l.instance == household; });
}

// The same reference list with every link to collection `from` pointing at collection `to`.
std::vector<std::uint8_t> retarget(std::vector<std::uint8_t> list, std::uint32_t from, std::uint32_t to) {
    if (list.size() < kListHeader) {
        throw std::runtime_error("template wardrobes: a reference list is cut short");
    }
    const std::size_t stride = readU32(list, 4) >= kLongLinks ? 16 : 12;
    const std::uint32_t count = readU32(list, 8);
    if (count > (list.size() - kListHeader) / stride) {
        throw std::runtime_error("template wardrobes: a reference list is cut short");
    }
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = kListHeader + i * stride;
        if (readU32(list, at) == kWardrobeType && readU32(list, at + 8) == from) {
            for (std::size_t b = 0; b < 4; ++b) {
                list[at + 8 + b] = static_cast<std::uint8_t>(to >> (8 * b));
            }
        }
    }
    return list;
}

void put(dbpf::PackageImage& hood, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    const auto it = std::find_if(hood.resources.begin(), hood.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
    if (it != hood.resources.end()) {
        *it = dbpf::storeResource(key, body);
        return;
    }
    hood.resources.push_back(dbpf::storeResource(key, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

struct Entry {
    const dbpf::StoredResource* index;
    const dbpf::StoredResource* list;
    scenegraph::Link outfit;
};

} // namespace

std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> wardrobeKeys(const dbpf::PackageImage& hood, std::uint32_t household) {
    const auto collection = std::find_if(hood.resources.begin(), hood.resources.end(),
                                         [&](const dbpf::StoredResource& r) { return r.key.type == kWardrobeType && r.key.instance == household; });
    if (collection == hood.resources.end()) {
        return {};
    }
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> keys{{kWardrobeType, collection->key.group, household},
                                                                           {reflist::kType, collection->key.group, household}};
    std::map<std::pair<std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> lists;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == reflist::kType && r.key.instanceHigh == 0) {
            lists[{r.key.group, r.key.instance}] = &r;
        }
    }
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type != kWardrobeEntryType) {
            continue;
        }
        const auto list = lists.find({r.key.group, r.key.instance});
        if (list != lists.end() && namesCollection(reflist::parse(bodyOf(*list->second)), household)) {
            keys.insert({kWardrobeEntryType, r.key.group, r.key.instance});
            keys.insert({reflist::kType, r.key.group, r.key.instance});
        }
    }
    return keys;
}

void dropWardrobe(dbpf::PackageImage& hood, std::uint32_t household) {
    const auto drop = wardrobeKeys(hood, household);
    if (drop.empty()) {
        return;
    }
    dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return key.instanceHigh == 0 && drop.contains({key.type, key.group, key.instance}); });
}

void mergeTemplateWardrobes(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const std::map<std::int16_t, std::int16_t>& households,
                            const TemplateWardrobes& wardrobes) {
    for (const auto& [from, firstEntry] : wardrobes.firstEntries) {
        const auto mapped = households.find(from);
        if (mapped == households.end()) {
            throw std::runtime_error("template wardrobes: a wardrobe's household does not join the neighborhood");
        }
        const auto oldId = static_cast<std::uint32_t>(static_cast<std::uint16_t>(from));
        const auto newId = static_cast<std::uint32_t>(static_cast<std::uint16_t>(mapped->second));
        for (const dbpf::StoredResource& r : tmpl.resources) {
            if (r.key.type == kWardrobeType && r.key.instance == oldId) {
                put(hood, {kWardrobeType, r.key.group, newId, 0}, bodyOf(r));
                if (const dbpf::StoredResource* list = find(tmpl, reflist::kType, r.key.group, oldId)) {
                    put(hood, {reflist::kType, r.key.group, newId, 0}, bodyOf(*list));
                }
            }
        }
        std::vector<Entry> entries;
        for (const dbpf::StoredResource& r : tmpl.resources) {
            if (r.key.type != kWardrobeEntryType) {
                continue;
            }
            const dbpf::StoredResource* list = find(tmpl, reflist::kType, r.key.group, r.key.instance);
            if (list == nullptr) {
                continue;
            }
            const std::vector<scenegraph::Link> links = reflist::parse(bodyOf(*list));
            if (!namesCollection(links, oldId)) {
                continue;
            }
            const std::uint32_t object = propset::number(propset::parse(bodyOf(r)), "objectidx");
            if (object >= links.size()) {
                throw std::runtime_error("template wardrobes: an entry's outfit is not in its reference list");
            }
            entries.push_back({&r, list, links[object]});
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            return std::tie(a.outfit.type, a.outfit.group, a.outfit.instance) < std::tie(b.outfit.type, b.outfit.group, b.outfit.instance);
        });
        std::uint32_t instance = firstEntry;
        for (const Entry& e : entries) {
            const std::uint32_t group = e.index->key.group;
            while (find(hood, kWardrobeEntryType, group, instance) != nullptr) {
                ++instance;
            }
            put(hood, {kWardrobeEntryType, group, instance, 0}, bodyOf(*e.index));
            put(hood, {reflist::kType, group, instance, 0}, retarget(bodyOf(*e.list), oldId, newId));
            ++instance;
        }
    }
}

} // namespace ts2::sim
