#include "sim/template_households.hpp"

#include "formats/fami.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>

namespace ts2::sim {

namespace {

constexpr std::int16_t kFirstSpecial = 32000;  // household ids from here up are the game's own kinds
constexpr std::int16_t kNoHousehold = 0;  // the household of Sims in none, which stays as it is
constexpr std::uint8_t kEnglish = 1;
constexpr std::size_t kNameTexts = 2;  // a household's name table: its name, then its description

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

bool ordinary(std::int16_t id) {
    return id >= 1 && id < kFirstSpecial;
}

class Merge {
public:
    Merge(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateHouseholds& households)
        : hood_(hood), tmpl_(tmpl), households_(households), unloaded_(households.unloaded) {}

    std::int32_t movedLot(std::int32_t lot) const {
        const auto to = households_.lots.find(lot);
        return to != households_.lots.end() ? to->second : lot;
    }

    std::map<std::int16_t, std::int16_t> run() {
        upgradeAll();
        std::map<std::int16_t, std::int16_t> ids;
        for (const std::int16_t from : households_.order) {
            const dbpf::StoredResource* source = findInTemplate(fami::kType, static_cast<std::uint16_t>(from));
            if (source == nullptr) {
                throw std::runtime_error("template households: a household to merge has no record in the template");
            }
            const fami::Family family = fami::parse(bodyOf(*source));
            const auto members = households_.members.find(from);
            const std::vector<std::uint32_t> joining = members != households_.members.end() ? members->second : std::vector<std::uint32_t>{};
            const dbpf::ResourceKey ownKey{fami::kType, source->key.group, static_cast<std::uint16_t>(from), 0};
            if (from == kNoHousehold) {
                ids[from] = from;
                continue;
            }
            if (!ordinary(from) && findInHood(ownKey) != nullptr) {
                join(ownKey, joining);
                renameKept(from);
                ids[from] = from;
                continue;
            }
            const std::int16_t to = ordinary(from) ? freeId() : from;
            dropWardrobe(hood_, static_cast<std::uint16_t>(to));
            fami::Family made = family;
            made.value4 = nextNumber();
            // The kind of family bin that lists it stays the template's: 2, the University's, for a
            // University template's households, and 1 for older templates whose records lack it.
            made.value8 = family.value8;
            made.funds2 = made.funds;
            made.members = joining;
            made.lot = movedLot(family.lot);
            made.currentLot = movedLot(family.currentLot);
            if (ordinary(from)) {
                made.id7 = households_.ids7.at(from);
            }
            put({fami::kType, source->key.group, static_cast<std::uint16_t>(to), 0}, fami::write(made));
            nameNew(from, to);
            ids[from] = to;
        }
        return ids;
    }

private:
    dbpf::StoredResource* findInHood(const dbpf::ResourceKey& key) {
        const auto it = std::find_if(hood_.resources.begin(), hood_.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
        return it == hood_.resources.end() ? nullptr : &*it;
    }

    const dbpf::StoredResource* findInTemplate(std::uint32_t type, std::uint32_t instance) const {
        const auto it = std::find_if(tmpl_.resources.begin(), tmpl_.resources.end(),
                                     [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == instance; });
        return it == tmpl_.resources.end() ? nullptr : &*it;
    }

    void put(const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
        if (dbpf::StoredResource* old = findInHood(key)) {
            *old = dbpf::storeResource(key, body);
            return;
        }
        hood_.resources.push_back(dbpf::storeResource(key, body));
        hood_.dataOrder.push_back(hood_.resources.size() - 1);
    }

    void upgradeAll() {
        for (dbpf::StoredResource& r : hood_.resources) {
            if (r.key.type == fami::kType) {
                r = dbpf::storeResource(r.key, fami::write(fami::parse(bodyOf(r))));
            }
        }
    }

    // The first id no household has, or one the game didn't load. Its record is written over.
    std::int16_t freeId() {
        for (std::int32_t id = 1; id < kFirstSpecial; ++id) {
            const bool used = std::any_of(hood_.resources.begin(), hood_.resources.end(), [&](const dbpf::StoredResource& r) {
                return r.key.type == fami::kType && r.key.instance == static_cast<std::uint32_t>(id);
            }) && !unloaded_.contains(static_cast<std::int16_t>(id));
            if (!used) {
                unloaded_.erase(static_cast<std::int16_t>(id));
                return static_cast<std::int16_t>(id);
            }
        }
        throw std::runtime_error("template households: the neighborhood has no free household id left");
    }

    std::int32_t nextNumber() const {
        std::int32_t highest = 0;
        for (const dbpf::StoredResource& r : hood_.resources) {
            if (r.key.type == fami::kType) {
                highest = std::max(highest, fami::parse(bodyOf(r)).value4);
            }
        }
        return highest + 1;
    }

    void join(const dbpf::ResourceKey& key, const std::vector<std::uint32_t>& joining) {
        fami::Family family = fami::parse(bodyOf(*findInHood(key)));
        family.members.insert(family.members.end(), joining.begin(), joining.end());
        put(key, fami::write(family));
    }

    // The template household's language 1 name and description, as values only.
    std::vector<std::string> templateTexts(std::int16_t from) const {
        std::vector<std::string> texts(kNameTexts);
        const auto it = std::find_if(tmpl_.resources.begin(), tmpl_.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == nameKey(from); });
        if (it != tmpl_.resources.end()) {
            const str::StringTable table = str::parse(bodyOf(*it));
            const auto english = table.forLanguage(kEnglish);
            for (std::size_t i = 0; i < kNameTexts && i < english.size(); ++i) {
                texts[i] = english[i]->value;
            }
        }
        return texts;
    }

    static dbpf::ResourceKey nameKey(std::int16_t id) {
        return {types::kStringTable, 0xFFFFFFFF, static_cast<std::uint16_t>(id), 0};
    }

    void nameNew(std::int16_t from, std::int16_t to) {
        str::Record table;
        for (const std::string& text : templateTexts(from)) {
            table.entries.push_back({kEnglish, text, {}});
        }
        put(nameKey(to), str::writeRecord(table));
    }

    void renameKept(std::int16_t id) {
        dbpf::StoredResource* own = findInHood(nameKey(id));
        if (own == nullptr) {
            nameNew(id, id);
            return;
        }
        auto table = str::readRecord(bodyOf(*own));
        if (!table) {
            throw std::runtime_error("template households: a household's name table can't be read");
        }
        const std::vector<std::string> texts = templateTexts(id);
        std::size_t i = 0;
        for (str::Entry& e : table->entries) {
            if (e.language == kEnglish && i < texts.size()) {
                e.value = texts[i++];
            }
        }
        put(nameKey(id), str::writeRecord(*table));
    }

    dbpf::PackageImage& hood_;
    const dbpf::PackageImage& tmpl_;
    const TemplateHouseholds& households_;
    std::set<std::int16_t> unloaded_;
};

} // namespace

std::vector<std::int16_t> templateHouseholdOrder(const dbpf::PackageImage& tmpl, const dbpf::PackageImage& hood) {
    std::set<std::int16_t> has;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == fami::kType) {
            has.insert(static_cast<std::int16_t>(r.key.instance));
        }
    }
    std::vector<std::int16_t> lacking, kept;
    for (const std::size_t i : tmpl.dataOrder) {
        const dbpf::StoredResource& r = tmpl.resources.at(i);
        if (r.key.type != fami::kType) {
            continue;
        }
        if (r.key.instance > 0xFFFF) {
            throw std::runtime_error("template households: a household id is out of range");
        }
        const auto id = static_cast<std::int16_t>(r.key.instance);
        (!ordinary(id) && has.contains(id) ? kept : lacking).push_back(id);
    }
    std::sort(kept.begin(), kept.end());
    lacking.insert(lacking.end(), kept.begin(), kept.end());
    return lacking;
}

std::set<std::int16_t> unloadedHouseholds(const dbpf::PackageImage& hood) {
    std::set<std::int16_t> out;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == fami::kType && r.key.instance <= 0xFFFF && ordinary(static_cast<std::int16_t>(r.key.instance)) &&
            fami::parse(bodyOf(r)).members.empty()) {
            out.insert(static_cast<std::int16_t>(r.key.instance));
        }
    }
    return out;
}

std::map<std::int16_t, std::int16_t> mergeTemplateHouseholds(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl,
                                                             const TemplateHouseholds& households) {
    return Merge(hood, tmpl, households).run();
}

} // namespace ts2::sim
