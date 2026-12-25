#include "content/nhood_catalog.hpp"

#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <span>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kCatalogEntry = 0x6D619378;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void addEntry(std::map<std::uint32_t, NeighborhoodObjectType>& out, std::span<const std::uint8_t> bytes) {
    try {
        auto p = propset::parse(bytes);
        const auto guid = p.find("guid");
        if (guid == p.end() || guid->second.empty()) {
            return;
        }
        const auto flag = [&](const char* key, bool missing) {
            const auto it = p.find(key);
            return it == p.end() || it->second.empty() ? missing : it->second != "0" && it->second != "false";
        };
        out[static_cast<std::uint32_t>(std::stoul(guid->second))] = {p["modelname"], p["sort"], flag("allowedinlot", true), flag("removeonlotplop", false),
                                                                     flag("allowedonroad", false), propset::number(p, "placementsurface")};
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("neighborhood objects: a broken catalog entry is left out: ") + ex.what());
    }
}

} // namespace

std::map<std::uint32_t, NeighborhoodObjectType> neighborhoodObjectTypes(const std::vector<Product>& products) {
    std::map<std::uint32_t, NeighborhoodObjectType> out;
    auto ordered = products;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Product& a, const Product& b) { return a.releaseOrder < b.releaseOrder; });
    std::set<fs::path> seen;
    for (const auto& product : ordered) {
        for (const auto& objects : product.objectPackages) {
            fs::path res = objects.parent_path();
            while (res.has_relative_path() && lower(res.filename().string()) != "res") {
                res = res.parent_path();
            }
            const fs::path folder = res / "Catalog" / "CANHObjects";
            std::error_code ec;
            if (!fs::is_directory(folder, ec) || !seen.insert(folder).second) {
                continue;
            }
            for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
                if (it->path().extension() != ".package") {
                    continue;
                }
                dbpf::Package package{it->path()};
                for (const auto& e : package.entries()) {
                    if (e.key.type != kCatalogEntry) {
                        continue;
                    }
                    try {
                        addEntry(out, package.read(e));
                    } catch (const std::exception& ex) {
                        diag::warnOnce(std::string("neighborhood objects: a catalog entry that can't be read is left out: ") + ex.what());
                    }
                }
            }
        }
    }
    // Custom decorations keep their catalog entry in their own package in Downloads.
    ResourceIndex downloads;
    if (addDownloads(downloads) > 0) {
        for (const auto& r : downloads.resources()) {
            if (r.entry.key.type != kCatalogEntry) {
                continue;
            }
            try {
                addEntry(out, downloads.read(r));
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("neighborhood objects: a catalog entry that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

namespace {

// The catalog sort names by their sort number.
constexpr const char* kDecorationSorts[] = {"flora", "stone", "landmark", "effects", "misc"};

// A catalog entry as the decorations bin lists it, or nothing for one it leaves out or that can't be
// read. `strings` finds the entry's string set by group and instance.
template <typename Strings>
std::optional<DecorationEntry> decorationEntry(std::span<const std::uint8_t> bytes, std::set<std::uint32_t>& listed, Strings strings) {
    try {
        const auto p = propset::parse(bytes);
        const auto guid = p.find("guid");
        if (guid == p.end() || guid->second.empty()) {
            return std::nullopt;
        }
        DecorationEntry entry;
        entry.guid = static_cast<std::uint32_t>(std::stoul(guid->second));
        // The first entry of a guid takes its place in the list, shown or not.
        const auto shownInCatalog = p.find("showincatalog");
        if (!listed.insert(entry.guid).second || (shownInCatalog != p.end() && propset::number(p, "showincatalog") == 0)) {
            return std::nullopt;
        }
        const auto sort = p.find("sort");
        const std::string name = sort == p.end() ? std::string{} : lower(sort->second);
        const auto known = std::find(std::begin(kDecorationSorts), std::end(kDecorationSorts), name);
        if (known == std::end(kDecorationSorts)) {
            return std::nullopt;
        }
        entry.sort = static_cast<int>(known - std::begin(kDecorationSorts));
        if (const auto model = p.find("modelname"); model != p.end()) {
            entry.model = model->second;
        }
        entry.pictureGroup = propset::number(p, "thumbnailgroupid");
        entry.picture = propset::number(p, "thumbnailinstanceid");
        if (const auto text = strings(propset::number(p, "stringsetgroupid"), propset::number(p, "stringsetid")); !text.empty()) {
            const auto table = str::parse(text);
            const auto shown = table.inLanguage(str::textLanguage());
            entry.name = !shown.empty() ? shown[0]->value : std::string{};
            entry.description = shown.size() > 1 ? shown[1]->value : std::string{};
        }
        if (entry.name.empty()) {
            const auto fallback = p.find("name");
            entry.name = fallback == p.end() ? std::string{} : fallback->second;
        }
        return entry;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("decorations bin: a broken catalog entry is left out: ") + ex.what());
        return std::nullopt;
    }
}

} // namespace

std::vector<DecorationEntry> decorationCatalog(const std::vector<Product>& products) {
    std::vector<DecorationEntry> out;
    std::set<std::uint32_t> listed;
    auto ordered = inGameOrder(products);
    std::reverse(ordered.begin(), ordered.end());
    std::set<fs::path> seen;
    for (const auto& product : ordered) {
        for (const auto& objects : product.objectPackages) {
            fs::path res = objects.parent_path();
            while (res.has_relative_path() && lower(res.filename().string()) != "res") {
                res = res.parent_path();
            }
            const fs::path folder = res / "Catalog" / "CANHObjects";
            std::error_code ec;
            if (!fs::is_directory(folder, ec) || !seen.insert(folder).second) {
                continue;
            }
            std::vector<fs::path> files;
            for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
                if (it->path().extension() == ".package") {
                    files.push_back(it->path());
                }
            }
            std::sort(files.begin(), files.end());
            for (const auto& file : files) {
                try {
                    dbpf::Package package{file};
                    std::vector<const dbpf::IndexEntry*> entries;
                    for (const auto& e : package.entries()) {
                        if (e.key.type == kCatalogEntry) {
                            entries.push_back(&e);
                        }
                    }
                    std::stable_sort(entries.begin(), entries.end(), [](const auto* a, const auto* b) { return a->offset < b->offset; });
                    const auto strings = [&](std::uint32_t group, std::uint32_t instance) {
                        for (const auto& e : package.entries()) {
                            if (e.key.type == types::kStringTable && e.key.group == group && e.key.instance == instance) {
                                return package.read(e);
                            }
                        }
                        return std::vector<std::uint8_t>{};
                    };
                    for (const auto* e : entries) {
                        if (auto entry = decorationEntry(package.read(*e), listed, strings)) {
                            out.push_back(std::move(*entry));
                        }
                    }
                } catch (const std::exception& ex) {
                    diag::warnOnce(std::string("decorations bin: a catalog package can't be read: ") + ex.what());
                }
            }
        }
    }
    ResourceIndex downloads;
    if (addDownloads(downloads) > 0) {
        const auto strings = [&](std::uint32_t group, std::uint32_t instance) {
            const auto* r = downloads.find({types::kStringTable, group, instance, 0});
            return r != nullptr ? downloads.read(*r) : std::vector<std::uint8_t>{};
        };
        for (const auto& r : downloads.resources()) {
            if (r.entry.key.type != kCatalogEntry) {
                continue;
            }
            try {
                if (auto entry = decorationEntry(downloads.read(r), listed, strings)) {
                    entry->custom = downloads.packagePath(r.package);
                    out.push_back(std::move(*entry));
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("decorations bin: a catalog entry that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

} // namespace ts2::content
