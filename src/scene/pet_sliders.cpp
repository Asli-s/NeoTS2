#include "scene/pet_sliders.hpp"

#include "formats/propset.hpp"
#include "scene/face_sliders.hpp"
#include "scene/game_sort.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace ts2::scene::pet {

namespace {

bool sameName(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

bool sameKey(const scenegraph::Link& a, const scenegraph::Link& b) {
    return a.type == b.type && a.group == b.group && a.instance == b.instance && a.instanceHigh == b.instanceHigh;
}

template <typename Record>
struct Listed {
    const Record* record = nullptr;
    const CatalogBinEntry* entry = nullptr;
};

template <typename Record>
std::vector<Listed<Record>> filed(const CatalogBins& bins, std::string_view collection, const std::vector<Record>& records, const Wearer& wearer) {
    std::vector<Listed<Record>> out;
    const auto named = std::ranges::find_if(bins.collections, [&](const CatalogCollection& c) { return sameName(c.name, collection); });
    if (named == bins.collections.end()) {
        return out;
    }
    for (const auto& package : bins.packages) {
        for (const auto& entry : package) {
            if (!sameKey(entry.bin, named->key)) {
                continue;
            }
            const auto record = std::ranges::find_if(records, [&](const Record& r) { return sameKey(r.key, entry.object); });
            if (record == records.end() || (record->age & wearer.age) == 0 || (record->gender & wearer.gender) == 0 ||
                (record->species & wearer.species) == 0 ||
                std::ranges::any_of(out, [&](const Listed<Record>& l) { return l.record == &*record; })) {
                continue;
            }
            out.push_back({&*record, &entry});
        }
    }
    gameSort(out, [](const Listed<Record>& a, const Listed<Record>& b) { return a.entry->sortIndex < b.entry->sortIndex; });
    return out;
}

} // namespace

std::vector<SliderChoice> sliderChoices(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t page, const Wearer& wearer,
                                        std::uint32_t worn) {
    constexpr int kHighEnd = 2;
    struct Family {
        const FaceSlider* shown = nullptr;
        std::uint32_t parts = 0;
        SliderTips tips;
    };
    std::vector<Family> families;
    for (const auto& [slider, entry] : filed(bins, "PetModifiers", catalog.faceSliders, wearer)) {
        if (slider->part != page) {
            continue;
        }
        auto family = std::ranges::find_if(families, [&](const Family& f) { return f.shown->family == slider->family; });
        if (family == families.end()) {
            family = families.insert(families.end(), Family{slider, 0, {}});
        } else if (family->shown->validRange == kHighEnd && slider->validRange != kHighEnd) {
            family->shown = slider;
        }
        family->parts |= slider->parts;
        family->tips.add(slider->validRange, entryName(bins, *entry));
    }
    std::vector<SliderChoice> out;
    for (const Family& f : families) {
        out.push_back({dashedGuid(f.shown->family), f.shown->negativeLimit, f.shown->positiveLimit, f.shown->images, f.parts == 0 || (f.parts & worn) != 0,
                       f.tips.tips()});
    }
    return out;
}

std::vector<std::string> baseShapeChoices(const CatalogBins& bins, const OutfitCatalog& catalog, const Wearer& wearer) {
    std::vector<std::string> out;
    for (const auto& [shape, entry] : filed(bins, "PetFaceArchetypes", catalog.faceTemplates, wearer)) {
        if (const std::string family = dashedGuid(shape->family); std::ranges::find(out, family) == out.end()) {
            out.push_back(family);
        }
    }
    return out;
}

// They go by their family's GUID. Whether the game compares the GUIDs as they are written is not known yet.
std::vector<const PetRecord*> bodyOptionChoices(const CatalogBins& bins, const std::vector<PetRecord>& records, std::uint32_t option,
                                                const Wearer& wearer) {
    constexpr std::uint32_t kBodyOptionBins = 0x8000, kHidden = 1;
    std::vector<scenegraph::Link> wanted;
    for (const CatalogCollection& c : bins.collections) {
        if (c.kind == kBodyOptionBins && &*std::ranges::find(bins.collections, c.key, &CatalogCollection::key) == &c) {
            wanted.push_back(c.key);
        }
    }
    std::map<std::string, const PetRecord*> out;
    for (const auto& package : bins.packages) {
        for (const auto& entry : package) {
            if (std::ranges::none_of(wanted, [&](const auto& bin) { return sameKey(bin, entry.bin); })) {
                continue;
            }
            const auto record = std::ranges::find_if(records, [&](const PetRecord& r) { return sameKey(r.key, entry.object); });
            if (record == records.end()) {
                continue;
            }
            const auto number = [&](const char* name) { return propset::number(record->properties, name); };
            const auto family = record->properties.find("family");
            if (family != record->properties.end() && number("subtype") == option && (number("age") & wearer.age) != 0 &&
                (number("gender") & wearer.gender) != 0 && (number("species") & wearer.species) != 0 && (number("flags") & kHidden) == 0) {
                out.try_emplace(catalogGuid(family->second), &*record);
            }
        }
    }
    std::vector<const PetRecord*> listed;
    for (const auto& [family, record] : out) {
        listed.push_back(record);
    }
    return listed;
}

} // namespace ts2::scene::pet
