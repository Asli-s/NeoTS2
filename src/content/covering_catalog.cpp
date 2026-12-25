#include "content/covering_catalog.hpp"

#include "content/catalog_sort.hpp"
#include "content/downloads.hpp"
#include "content/resource_index.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <map>
#include <optional>
#include <set>

namespace ts2::content {

namespace {

constexpr std::uint32_t kPatternProperties = 0xCCA8E925, kGroundPaintProperties = 0x4DCADB7E;
// Property sets are small. A larger one is broken and left out.
constexpr std::size_t kMostPropertyBytes = 64 * 1024;
// The game ships about 2,300 patterns. Far more is a broken install, and the rest are left out.
constexpr std::size_t kMostCoverings = 100000;

// A property's number, or `fallback` when it has none.
long long number(const std::map<std::string, std::string>& p, const char* key, long long fallback) {
    const auto it = p.find(key);
    if (it == p.end() || it->second.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const long long v = std::strtoll(it->second.c_str(), &end, 10);
    return end != it->second.c_str() ? v : fallback;
}

float decimal(const std::map<std::string, std::string>& p, const char* key, float fallback) {
    const auto it = p.find(key);
    char* end = nullptr;
    const float v = it != p.end() ? std::strtof(it->second.c_str(), &end) : fallback;
    return it != p.end() && (end == it->second.c_str() || !std::isfinite(v)) ? fallback : v;
}

std::string text(const std::map<std::string, std::string>& p, const char* key) {
    const auto it = p.find(key);
    return it != p.end() ? it->second : std::string{};
}

// The Catalog/Patterns packages beside an objects package, sorted by name.
std::vector<std::filesystem::path> packagesBeside(const std::filesystem::path& objects) {
    const auto folder = objects.parent_path().parent_path() / "Catalog" / "Patterns";
    std::error_code ec;
    std::vector<std::filesystem::path> packages;
    for (std::filesystem::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        if (it->path().extension() == ".package") {
            packages.push_back(it->path());
        }
    }
    std::sort(packages.begin(), packages.end());
    return packages;
}

// Each product's Catalog/Patterns packages, a folder at a time in load order, each sorted by name.
std::vector<std::vector<std::filesystem::path>> patternPackages(const std::vector<Product>& products) {
    std::vector<std::vector<std::filesystem::path>> out;
    std::set<std::filesystem::path> seen;
    for (const auto& objects : objectLoadOrder(products)) {
        if (seen.insert(objects.parent_path().parent_path() / "Catalog" / "Patterns").second) {
            out.push_back(packagesBeside(objects));
        }
    }
    return out;
}

// A property set, none when it is larger than any the game ships, stored or unpacked.
std::optional<std::map<std::string, std::string>> properties(dbpf::Package& package, const dbpf::IndexEntry& e) {
    if (e.size > kMostPropertyBytes) {
        return std::nullopt;
    }
    const auto data = package.read(e);
    if (data.size() > kMostPropertyBytes) {
        return std::nullopt;
    }
    return propset::parse(data);
}

std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Gives `use` each terrain paint set in the Downloads.
template <class Use>
void eachCustomGroundPaint(const Use& use) {
    ResourceIndex downloads;
    addDownloads(downloads);
    for (const auto& r : downloads.resources()) {
        if (r.entry.key.type != kGroundPaintProperties || r.entry.size > kMostPropertyBytes) {
            continue;
        }
        try {
            if (const auto data = downloads.read(r); data.size() <= kMostPropertyBytes) {
                use(propset::parse(data));
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("terrain paints: a custom one that can't be read is left out: ") + ex.what());
        }
    }
}

} // namespace

void addGroundSounds(const std::vector<Product>& products, std::map<std::string, std::string>& sounds) {
    const auto add = [&](const std::map<std::string, std::string>& set) {
        if (std::string name = lowered(text(set, "texturetname")); !name.empty() && sounds.size() < kMostCoverings) {
            sounds.insert_or_assign(std::move(name), lowered(text(set, "soundsuffix")));
        }
    };
    for (const auto& packages : patternPackages(products)) {
        for (const auto& path : packages) {
            try {
                dbpf::Package package{path};
                for (const auto& e : package.entries()) {
                    if (e.key.type == kGroundPaintProperties) {
                        if (const auto set = properties(package, e)) {
                            add(*set);
                        }
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("ground sounds: a pattern package that can't be read is left out: ") + ex.what());
            }
        }
    }
    eachCustomGroundPaint(add);
}

std::vector<Covering> loadCoverings(const std::vector<Product>& products, bool hidden) {
    std::map<std::uint32_t, Covering> byGuid;
    for (const auto& packages : patternPackages(products)) {
        for (const auto& path : packages) {
            try {
                dbpf::Package package{path};
                for (const auto& e : package.entries()) {
                    if (e.key.type != kPatternProperties || byGuid.size() >= kMostCoverings) {
                        continue;
                    }
                    const auto found = properties(package, e);
                    if (!found) {
                        continue;
                    }
                    const auto& p = *found;
                    const std::string type = text(p, "type");
                    const long long guid = number(p, "guid", -1);
                    if ((type != "wall" && type != "floor") || guid < 0 || guid > 0xFFFFFFFFll) {
                        continue;
                    }
                    const auto id = static_cast<std::uint32_t>(guid);
                    if (!hidden && (number(p, "showincatalog", 1) == 0 || number(p, "deprecated", 0) != 0)) {
                        byGuid.erase(id);
                        continue;
                    }
                    byGuid[id] = {type == "wall" ? CoveringKind::Wall : CoveringKind::Floor, id, text(p, "subsort"), text(p, "name"),
                                  text(p, "description"), text(p, "filename"), static_cast<int>(number(p, "cost", 0)),
                                  decimal(p, "nicenessmultiplier", 1), decimal(p, "crapscore", 0),
                                  decimal(p, "routingcost", 1), text(p, "surfacetype")};
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("build catalog: a pattern package that can't be read is left out: ") + ex.what());
            }
        }
    }
    // Each file name is lowered once, not at every comparison.
    std::vector<std::pair<std::string, Covering>> keyed;
    keyed.reserve(byGuid.size());
    for (auto& [guid, covering] : byGuid) {
        std::string key = lowered(covering.filename);
        keyed.emplace_back(std::move(key), std::move(covering));
    }
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Covering> out;
    out.reserve(keyed.size());
    for (auto& [key, covering] : keyed) {
        out.push_back(std::move(covering));
    }
    return out;
}

namespace {

constexpr std::uint32_t kFenceProperties = 0x2CB230B8, kRoofProperties = 0xACA8EA06;

// The property sets of type `kind` that `wanted` takes from the pattern packages of each folder in
// `folders`, within a package in the order their data lies in the file. With `unique`, a GUID listed
// already is passed over. `listed` tells which of them the catalog shows.
std::vector<CatalogFence> loadFenceSets(std::uint32_t kind, const std::vector<std::vector<std::filesystem::path>>& folders,
                                        bool (*wanted)(const std::map<std::string, std::string>&), bool unique,
                                        bool (*listed)(const std::map<std::string, std::string>&)) {
    // The game ships 191 fence sets. Far more is a broken install, and the rest are left out.
    constexpr std::size_t kMostFences = 10000;
    std::vector<CatalogFence> out;
    std::set<std::uint32_t> seen;
    for (const auto& folder : folders) {
        for (const auto& path : folder) {
            try {
                dbpf::Package package{path};
                std::vector<const dbpf::IndexEntry*> sets;
                std::map<std::pair<std::uint32_t, std::uint32_t>, const dbpf::IndexEntry*> tables;  // by group and instance
                for (const auto& e : package.entries()) {
                    if (e.key.type == kind) {
                        sets.push_back(&e);
                    } else if (e.key.type == types::kStringTable) {
                        tables.try_emplace({e.key.group, e.key.instance}, &e);
                    }
                }
                std::stable_sort(sets.begin(), sets.end(), [](const auto* a, const auto* b) { return a->offset < b->offset; });
                for (const auto* e : sets) {
                    if (out.size() >= kMostFences) {
                        break;
                    }
                    const auto found = properties(package, *e);
                    if (!found) {
                        continue;
                    }
                    const auto& p = *found;
                    const long long guid = number(p, "guid", -1);
                    if (!wanted(p) || guid < 0 || guid > 0xFFFFFFFFll || (unique && !seen.insert(static_cast<std::uint32_t>(guid)).second)) {
                        continue;
                    }
                    CatalogFence wall;
                    wall.guid = static_cast<std::uint32_t>(guid);
                    wall.listed = listed(p);
                    const long long group = number(p, "stringsetgroupid", -1), instance = number(p, "stringsetid", -1);
                    const auto s = group >= 0 && group <= 0xFFFFFFFFll && instance >= 0 && instance <= 0xFFFFFFFFll
                                       ? tables.find({static_cast<std::uint32_t>(group), static_cast<std::uint32_t>(instance)})
                                       : tables.end();
                    if (s != tables.end()) {
                        const auto table = str::parse(package.read(*s->second));
                        const auto texts = table.inLanguage(str::textLanguage());
                        if (!texts.empty()) {
                            wall.name = texts[0]->value;
                        }
                        if (texts.size() > 1) {
                            wall.description = texts[1]->value;
                        }
                        if (texts.size() > 2) {
                            wall.price = static_cast<int>(std::strtol(texts[2]->value.c_str(), nullptr, 10));
                        }
                    }
                    out.push_back(std::move(wall));
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("build catalog: a fence package that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

bool always(const std::map<std::string, std::string>&) {
    return true;
}

// Each product's Catalog/Patterns packages, the newest product's first as the game numbers them. Each
// product's patterns lie beside its objects.
std::vector<std::vector<std::filesystem::path>> newestPatternPackages(const std::vector<Product>& products) {
    std::vector<std::vector<std::filesystem::path>> folders;
    std::set<std::filesystem::path> seen;
    const auto ordered = inGameOrder(products);
    for (auto product = ordered.rbegin(); product != ordered.rend(); ++product) {
        for (const auto* paths : {&product->objectPackages, &product->objectBundles}) {
            for (const auto& objects : *paths) {
                if (seen.insert(objects.parent_path().parent_path() / "Catalog" / "Patterns").second) {
                    folders.push_back(packagesBeside(objects));
                }
            }
        }
    }
    return folders;
}

} // namespace

std::vector<CatalogFence> loadHalfWalls(const std::vector<Product>& products) {
    auto folders = patternPackages(products);
    std::reverse(folders.begin(), folders.end());
    return loadFenceSets(kFenceProperties, folders, [](const std::map<std::string, std::string>& p) { return number(p, "ishalfwall", 0) != 0; }, false, always);
}

std::vector<CatalogFence> loadFences(const std::vector<Product>& products, std::vector<CatalogFence> scriptFences, bool hidden) {
    auto sets = loadFenceSets(
        kFenceProperties, newestPatternPackages(products), [](const std::map<std::string, std::string>& p) { return number(p, "ishalfwall", 0) == 0; }, true,
        [](const std::map<std::string, std::string>& p) { return number(p, "isgreenhouse", 0) == 0; });
    std::vector<CatalogFence> all = std::move(scriptFences);
    all.insert(all.end(), std::make_move_iterator(sets.begin()), std::make_move_iterator(sets.end()));
    catalogSort(all, [](const CatalogFence& f) { return f.price; });
    std::erase_if(all, [hidden](const CatalogFence& f) { return !hidden && !f.listed; });
    return all;
}

std::vector<CatalogFence> loadRoofPatterns(const std::vector<Product>& products, std::vector<CatalogFence> scriptPatterns) {
    auto all = loadFenceSets(kRoofProperties, newestPatternPackages(products), always, true, always);
    all.insert(all.end(), std::make_move_iterator(scriptPatterns.begin()), std::make_move_iterator(scriptPatterns.end()));
    catalogSort(all, [](const CatalogFence& f) { return f.price; });
    std::erase_if(all, [](const CatalogFence& f) { return !f.listed; });
    return all;
}

std::vector<CatalogGroundPaint> loadGroundPaints(const std::vector<Product>& products) {
    // The game ships 37. Far more is a broken install, and the rest are left out.
    constexpr std::size_t kMostPaints = 10000;
    std::vector<CatalogGroundPaint> out;
    const auto add = [&](const std::map<std::string, std::string>& set) {
        CatalogGroundPaint paint{text(set, "name"), text(set, "description"), text(set, "texturetname"),
                                 static_cast<int>(std::clamp(number(set, "cost", 0), 0ll, 1'000'000ll))};
        if (!paint.texture.empty() && number(set, "showincatalog", 1) != 0 && number(set, "deprecated", 0) == 0 && out.size() < kMostPaints) {
            out.push_back(std::move(paint));
        }
    };
    eachCustomGroundPaint(add);
    for (const auto& folder : newestPatternPackages(products)) {
        for (const auto& path : folder) {
            try {
                dbpf::Package package{path};
                std::vector<const dbpf::IndexEntry*> sets;
                for (const auto& e : package.entries()) {
                    if (e.key.type == kGroundPaintProperties) {
                        sets.push_back(&e);
                    }
                }
                std::stable_sort(sets.begin(), sets.end(), [](const auto* a, const auto* b) { return a->offset < b->offset; });
                for (const auto* e : sets) {
                    if (const auto set = properties(package, *e)) {
                        add(*set);
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("terrain paints: a pattern package that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

std::string coveringPictureName(std::uint32_t guid) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%08x", guid);
    return buffer;
}

} // namespace ts2::content
