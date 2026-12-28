#include "content/recolour_catalog.hpp"

#include "content/added_packages.hpp"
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
#include <iterator>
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
    if (!material.custom.empty() && !material.unsaved) {
        customModels_[lower(material.subset)].insert(bareModel(material.model));
    }
    materials_.push_back(std::move(material));
}

void RecolourCatalog::removeCustom(const std::filesystem::path& package) {
    std::vector<RecolourMaterial> all = std::exchange(materials_, {});
    byModel_.clear();
    byGuid_.clear();
    customModels_.clear();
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

const std::set<std::string>& RecolourCatalog::customModels(const std::string& subset) const {
    static const std::set<std::string> none;
    const auto it = customModels_.find(lower(subset));
    return it != customModels_.end() ? it->second : none;
}

std::vector<const RecolourMaterial*> subsetMaterials(const RecolourCatalog& catalog, const DesignSubset& subset) {
    auto all = subset.mesh.empty() ? catalog.materialsOf(subset.guid) : catalog.materials(subset.mesh);
    for (const std::string& source : subset.sources) {
        const auto more = catalog.materials(source);
        std::copy_if(more.begin(), more.end(), std::back_inserter(all), [&](const RecolourMaterial* m) { return m->objectGuid != subset.guid; });
    }
    const std::string name = lower(subset.subset);
    std::erase_if(all, [&](const RecolourMaterial* m) {
        return lower(m->subset) != name || (m->unsaved && std::ranges::find(subset.unsaved, m->name) == subset.unsaved.end());
    });
    return all;
}

std::vector<RecolourStrip> recolourStrips(const RecolourCatalog& catalog, std::span<const DesignSubset> subsets) {
    std::vector<RecolourStrip> strips;
    for (const auto& s : subsets) {
        const std::string subset = lower(s.subset);
        auto all = subsetMaterials(catalog, s);
        if (all.empty()) {
            continue;
        }
        const auto choiceOf = [](const RecolourMaterial& m) { return RecolourChoice{m.model, m.subset, m.name, m.family, m.custom, false, false, m.unsaved}; };
        std::stable_sort(all.begin(), all.end(), [](const auto* a, const auto* b) { return a->instance < b->instance; });
        RecolourStrip strip{subset, {}, 0};
        if (!s.own.empty()) {
            strip.choices.push_back({s.model, s.subset, s.own, {}, {}, true});
        }
        for (const RecolourMaterial* m : all) {
            auto choice = std::find_if(strip.choices.begin(), strip.choices.end(), [&](const auto& c) { return !c.own && c.family == m->family; });
            if (choice == strip.choices.end()) {
                strip.choices.push_back(choiceOf(*m));
                choice = strip.choices.end() - 1;
            } else if (m->stateFlags == 0) {
                // The family's material of the usual state stands for it.
                const auto* first = catalog.find(choice->model, choice->subset, choice->material);
                if (first == nullptr || first->stateFlags != 0) {
                    *choice = choiceOf(*m);
                }
            }
            if (m->isDefault && s.own.empty()) {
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

bool complete(const RecolourMaterial& m) {
    return !m.model.empty() && !m.name.empty() && !m.family.empty();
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
        for (const std::uint32_t type : {kMaterialOverride, kUnsavedMaterial}) {
            for (CustomSet& set : readCustomSets(type)) {
                materials->push_back({set.key, readMaterial(set.values, set.key.instance, std::move(set.package))});
                materials->back().material.unsaved = type == kUnsavedMaterial;
            }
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

// The install's packages that may hold materials, in the order the game opens them: each product's
// catalog, then the models' (Sims3D, or 3D in a pack, without subfolders), where the Color Enable Package
// puts its own.
std::vector<fs::path> materialPackages(const std::vector<Product>& products) {
    std::vector<fs::path> packages;
    for (const Product& product : openingOrder(products)) {
        auto catalog = catalogPackages(product, "Materials");
        catalog.insert(catalog.end(), product.objectBundles.begin(), product.objectBundles.end());
        std::sort(catalog.begin(), catalog.end(), opensBefore);
        packages.insert(packages.end(), catalog.begin(), catalog.end());
    }
    std::set<fs::path> folders;
    for (const auto& objects : objectLoadOrder(products)) {
        for (const char* name : {"Sims3D", "3D"}) {
            const fs::path folder = paths::anyCase(objects.parent_path().parent_path() / name);
            if (!folders.insert(folder).second) {
                continue;
            }
            std::vector<fs::path> found;
            std::error_code ec;
            for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
                if (paths::foldedName(it->path().extension()) == ".package") {
                    found.push_back(it->path());
                }
            }
            std::sort(found.begin(), found.end(), opensBefore);
            packages.insert(packages.end(), found.begin(), found.end());
        }
    }
    return packages;
}

} // namespace

std::vector<RecolourMaterial> packageRecolours(const fs::path& package) {
    // A material's properties take about 500 bytes. A larger one is broken and left out.
    constexpr std::size_t kMostBytes = 64 * 1024;
    std::vector<RecolourMaterial> out;
    try {
        dbpf::Package file{package};
        for (const auto& e : file.entries()) {
            if ((e.key.type != kMaterialOverride && e.key.type != kUnsavedMaterial) || e.size > kMostBytes) {
                continue;
            }
            RecolourMaterial material = readMaterial(propset::parse(file.read(e)), e.key.instance, package);
            material.unsaved = e.key.type == kUnsavedMaterial;
            if (complete(material)) {
                out.push_back(std::move(material));
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("recolours: a written recolour can't be read: ") + ex.what());
    }
    return out;
}

RecolourCatalog loadRecolourCatalog(const std::vector<Product>& products) {
    RecolourCatalog catalog;
    std::set<std::tuple<std::string, std::string, std::string, std::uint32_t>> seen;
    const auto add = [&](RecolourMaterial m) {
        if (complete(m) && seen.emplace(bareModel(m.model), lower(m.subset), lower(m.name), m.objectGuid).second) {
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
    // One of the same key in a package opened later, or in Downloads, takes the first one's place, still as the game's.
    std::vector<RecolourMaterial> installed;
    std::unordered_map<dbpf::ResourceKey, std::size_t, dbpf::ResourceKeyHash> game;
    for (const auto& path : materialPackages(products)) {
        try {
            dbpf::Package package{path};
            for (const auto& e : package.entries()) {
                if (e.key.type != kMaterialOverride) {
                    continue;
                }
                const dbpf::ResourceKey key = packageKey(path, e.key);
                RecolourMaterial material;
                if (const auto mod = mods.find(key); mod != mods.end()) {
                    material = mod->second->material;
                    material.custom.clear();
                } else {
                    try {
                        material = readMaterial(propset::parse(package.read(e)), e.key.instance, {});
                    } catch (const std::exception& ex) {
                        diag::warnOnce(std::string("recolours: a material that can't be read is left out: ") + ex.what());
                        continue;
                    }
                }
                if (const auto [at, isNew] = game.try_emplace(key, installed.size()); isNew) {
                    installed.push_back(std::move(material));
                } else {
                    installed[at->second] = std::move(material);
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("recolours: a material catalog that can't be read is left out: ") + ex.what());
        }
    }
    for (RecolourMaterial& material : installed) {
        add(std::move(material));
    }
    for (const CustomMaterial& m : *customs) {
        if (!game.contains(m.key) && !downloadDeleted(m.material.custom)) {
            add(m.material);
        }
    }
    for (const fs::path& package : writtenDownloads()) {
        for (RecolourMaterial& m : packageRecolours(package)) {
            add(std::move(m));
        }
    }
    return catalog;
}

} // namespace ts2::content
