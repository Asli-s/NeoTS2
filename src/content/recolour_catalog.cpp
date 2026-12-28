#include "content/recolour_catalog.hpp"

#include "content/custom_sets.hpp"
#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kMaterialOverride = 0x4C697E5A;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string value(const std::map<std::string, std::string>& set, const char* key) {
    const auto it = set.find(key);
    return it != set.end() ? it->second : std::string{};
}

std::uint32_t number(const std::map<std::string, std::string>& set, const char* key) {
    try {
        return static_cast<std::uint32_t>(std::stoul(value(set, key), nullptr, 0));
    } catch (const std::exception&) {
        return 0;
    }
}

// A true-or-false property, which the files keep as a bool or a number.
bool flag(const std::map<std::string, std::string>& set, const char* key) {
    return value(set, key) == "true" || number(set, key) != 0;
}

// A model name without its "_cres" ending, lowercase.
std::string bareModel(const std::string& model) {
    std::string m = lower(model);
    constexpr std::string_view kCres = "_cres";
    if (m.size() > kCres.size() && m.ends_with(kCres)) {
        m.resize(m.size() - kCres.size());
    }
    return m;
}

} // namespace

void RecolourCatalog::add(RecolourMaterial material) {
    byModel_[bareModel(material.model)].push_back(materials_.size());
    byGuid_[material.objectGuid].push_back(materials_.size());
    materials_.push_back(std::move(material));
}

void RecolourCatalog::removeCustom(const std::filesystem::path& package) {
    std::vector<RecolourMaterial> all = std::exchange(materials_, {});
    byModel_.clear();
    byGuid_.clear();
    for (RecolourMaterial& m : all) {
        if (m.custom != package) {
            add(std::move(m));
        }
    }
}

const RecolourMaterial* RecolourCatalog::find(const std::string& model, const std::string& subset, const std::string& name) const {
    const auto it = byModel_.find(bareModel(model));
    if (it == byModel_.end()) {
        return nullptr;
    }
    const std::string s = lower(subset), n = lower(name);
    for (const std::size_t i : it->second) {
        if (lower(materials_[i].subset) == s && lower(materials_[i].name) == n) {
            return &materials_[i];
        }
    }
    return nullptr;
}

std::vector<const RecolourMaterial*> RecolourCatalog::family(const std::string& model, const std::string& family) const {
    std::vector<const RecolourMaterial*> out;
    const auto it = byModel_.find(bareModel(model));
    if (it == byModel_.end()) {
        return out;
    }
    const std::string f = lower(family);
    for (const std::size_t i : it->second) {
        if (materials_[i].family == f) {
            out.push_back(&materials_[i]);
        }
    }
    return out;
}

std::vector<const RecolourMaterial*> RecolourCatalog::materials(const std::string& model) const {
    std::vector<const RecolourMaterial*> out;
    if (const auto it = byModel_.find(bareModel(model)); it != byModel_.end()) {
        for (const std::size_t i : it->second) {
            out.push_back(&materials_[i]);
        }
    }
    return out;
}

std::vector<const RecolourMaterial*> RecolourCatalog::materialsOf(std::uint32_t guid) const {
    std::vector<const RecolourMaterial*> out;
    if (guid == 0) {
        for (const auto& m : materials_) {
            out.push_back(&m);
        }
    } else if (const auto it = byGuid_.find(guid); it != byGuid_.end()) {
        for (const std::size_t i : it->second) {
            out.push_back(&materials_[i]);
        }
    }
    return out;
}

std::vector<RecolourStrip> recolourStrips(const RecolourCatalog& catalog, std::span<const DesignSubset> subsets) {
    std::vector<RecolourStrip> strips;
    for (const auto& s : subsets) {
        const std::string subset = lower(s.subset);
        auto all = s.mesh.empty() ? catalog.materialsOf(s.guid) : catalog.materials(s.mesh);
        std::erase_if(all, [&](const RecolourMaterial* m) { return lower(m->subset) != subset; });
        if (all.empty()) {
            continue;
        }
        std::stable_sort(all.begin(), all.end(), [](const auto* a, const auto* b) { return a->instance < b->instance; });
        RecolourStrip strip{subset, {}, 0};
        for (const RecolourMaterial* m : all) {
            auto choice = std::find_if(strip.choices.begin(), strip.choices.end(), [&](const auto& c) { return c.family == m->family; });
            if (choice == strip.choices.end()) {
                strip.choices.push_back({m->model, m->subset, m->name, m->family, m->custom});
                choice = strip.choices.end() - 1;
            } else if (m->stateFlags == 0) {
                // The family's material of the usual state stands for it.
                const auto* first = catalog.find(choice->model, choice->subset, choice->material);
                if (first == nullptr || first->stateFlags != 0) {
                    *choice = {m->model, m->subset, m->name, m->family, m->custom};
                }
            }
            if (m->isDefault) {
                strip.chosen = static_cast<std::size_t>(choice - strip.choices.begin());
            }
        }
        strips.push_back(std::move(strip));
    }
    return strips;
}

void leaveOutCustomColours(std::vector<RecolourStrip>& strips) {
    if (customContentAllowed()) {
        return;
    }
    for (RecolourStrip& strip : strips) {
        std::vector<RecolourChoice> kept;
        std::optional<std::size_t> chosen;
        for (std::size_t i = 0; i < strip.choices.size(); ++i) {
            if (i == strip.chosen) {
                chosen = kept.size();
            } else if (!strip.choices[i].custom.empty()) {
                continue;
            }
            kept.push_back(std::move(strip.choices[i]));
        }
        strip.choices = std::move(kept);
        strip.chosen = chosen.value_or(strip.choices.size());
    }
    std::erase_if(strips, [](const RecolourStrip& s) { return s.choices.size() == 1 && s.choices[0].own && s.chosen == 0; });
}

namespace {

struct CustomMaterial {
    dbpf::ResourceKey key;
    RecolourMaterial material;
};

RecolourMaterial readMaterial(const std::map<std::string, std::string>& set, std::uint32_t instance, fs::path custom) {
    return {value(set, "modelName"), value(set, "subsetName"), value(set, "name"), lower(value(set, "family")), instance,
            number(set, "materialStateFlags"), flag(set, "defaultMaterial"), number(set, "objectGUID"), std::move(custom)};
}

// The Downloads' materials, read once and kept until other Downloads are chosen.
std::shared_ptr<const std::vector<CustomMaterial>> customMaterials() {
    static std::mutex lock;
    static std::uint64_t choice = 0;
    static std::shared_ptr<const std::vector<CustomMaterial>> kept;
    const std::lock_guard guard(lock);
    if (const std::uint64_t now = downloadsChoice(); choice != now) {
        const auto start = std::chrono::steady_clock::now();
        auto materials = std::make_shared<std::vector<CustomMaterial>>();
        for (CustomSet& set : readCustomSets(kMaterialOverride)) {
            materials->push_back({set.key, readMaterial(set.values, set.key.instance, std::move(set.package))});
        }
        if (!materials->empty()) {
            const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            diag::info("downloads: " + std::to_string(materials->size()) + " recolour materials read in " + std::to_string(took) + " ms");
        }
        kept = std::move(materials);
        choice = now;
    }
    return kept;
}

} // namespace

RecolourCatalog loadRecolourCatalog(const std::vector<Product>& products) {
    RecolourCatalog catalog;
    std::set<std::tuple<std::string, std::string, std::string, std::uint32_t>> seen;
    const auto add = [&](RecolourMaterial m) {
        if (!m.model.empty() && !m.name.empty() && !m.family.empty() &&
            seen.emplace(bareModel(m.model), lower(m.subset), lower(m.name), m.objectGuid).second) {
            catalog.add(std::move(m));
        }
    };
    const auto customs = customMaterials();
    std::unordered_map<dbpf::ResourceKey, const CustomMaterial*, dbpf::ResourceKeyHash> mods;
    for (const CustomMaterial& m : *customs) {
        if (!downloadDeleted(m.material.custom)) {
            mods.insert_or_assign(m.key, &m);
        }
    }
    std::unordered_set<dbpf::ResourceKey, dbpf::ResourceKeyHash> game;
    std::set<fs::path> folders;
    for (const auto& objects : objectLoadOrder(products)) {
        const fs::path folder = objects.parent_path().parent_path() / "Catalog" / "Materials";
        if (!folders.insert(folder).second) {
            continue;
        }
        std::vector<fs::path> packages;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
            if (it->path().extension() == ".package") {
                packages.push_back(it->path());
            }
        }
        std::sort(packages.begin(), packages.end());
        for (const auto& path : packages) {
            try {
                dbpf::Package package{path};
                for (const auto& e : package.entries()) {
                    if (e.key.type != kMaterialOverride) {
                        continue;
                    }
                    game.insert(e.key);
                    // A mod's resource of the same key takes this one's place, still as the game's.
                    if (const auto mod = mods.find(e.key); mod != mods.end()) {
                        RecolourMaterial m = mod->second->material;
                        m.custom.clear();
                        add(std::move(m));
                    } else {
                        add(readMaterial(propset::parse(package.read(e)), e.key.instance, {}));
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("recolours: a material catalog that can't be read is left out: ") + ex.what());
            }
        }
    }
    for (const CustomMaterial& m : *customs) {
        if (!game.contains(m.key) && !downloadDeleted(m.material.custom)) {
            add(m.material);
        }
    }
    return catalog;
}

} // namespace ts2::content
