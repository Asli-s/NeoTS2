#include "content/household_wardrobes.hpp"

#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"

#include <set>
#include <tuple>

namespace ts2::content {

namespace {

auto tied(const scenegraph::Link& k) {
    return std::tie(k.type, k.group, k.instance, k.instanceHigh);
}

struct KeyLess {
    bool operator()(const scenegraph::Link& a, const scenegraph::Link& b) const { return tied(a) < tied(b); }
};

// Family ids outside this range are special households, whose wardrobes the game never reads.
constexpr std::uint32_t kFirstFamily = 1, kLastFamily = 31999;

} // namespace

std::optional<BinaryIndexKeys> binaryIndexKeys(const std::map<std::string, std::string>& p, std::span<const scenegraph::Link> links) {
    if (p.contains("objectidx") && p.contains("binidx")) {
        const std::uint32_t object = propset::number(p, "objectidx"), bin = propset::number(p, "binidx");
        if (object >= links.size() || bin >= links.size()) {
            return std::nullopt;
        }
        return BinaryIndexKeys{links[object], links[bin]};
    }
    const auto key = [&](const char* type, const char* group, const char* instance) {
        return scenegraph::Link{propset::number(p, type), propset::number(p, group), propset::number(p, instance), 0};
    };
    if (p.contains("objectid") && p.contains("binid")) {
        return BinaryIndexKeys{key("objectrestypeid", "objectgroupid", "objectid"), key("binrestypeid", "bingroupid", "binid")};
    }
    return std::nullopt;
}

std::map<std::uint32_t, std::vector<scenegraph::Link>> readHouseholdWardrobes(dbpf::Package& package) {
    std::set<scenegraph::Link, KeyLess> collections;
    for (const auto& e : package.entries()) {
        if (e.key.type == kCollectionType && e.key.instance >= kFirstFamily && e.key.instance <= kLastFamily && e.key.instanceHigh == 0) {
            collections.insert({e.key.type, e.key.group, e.key.instance, e.key.instanceHigh});
        }
    }
    if (collections.empty()) {
        return {};
    }
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const dbpf::IndexEntry*> lists;
    for (const auto& e : package.entries()) {
        if (e.key.type == reflist::kType) {
            lists[{e.key.group, e.key.instance, e.key.instanceHigh}] = &e;
        }
    }
    std::map<std::uint32_t, std::set<scenegraph::Link, KeyLess>> owned;
    for (const auto& e : package.entries()) {
        if (e.key.type != kBinaryIndexType) {
            continue;
        }
        const auto list = lists.find({e.key.group, e.key.instance, e.key.instanceHigh});
        if (list == lists.end()) {
            continue;
        }
        try {
            const auto links = reflist::parse(package.read(*list->second));
            const auto keys = binaryIndexKeys(propset::parse(package.read(e)), links);
            if (keys && collections.contains(keys->collection)) {
                owned[keys->collection.instance].insert(keys->object);
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("household wardrobes: an entry that can't be read is left out: ") + ex.what());
        }
    }
    std::map<std::uint32_t, std::vector<scenegraph::Link>> wardrobes;
    for (const auto& c : collections) {
        const auto it = owned.find(c.instance);
        wardrobes[c.instance] = it != owned.end() ? std::vector<scenegraph::Link>(it->second.begin(), it->second.end()) : std::vector<scenegraph::Link>{};
    }
    return wardrobes;
}

} // namespace ts2::content
