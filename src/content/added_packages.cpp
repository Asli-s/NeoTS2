#include "content/added_packages.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"
#include "paths/languages.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <exception>
#include <set>
#include <string>
#include <system_error>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

fs::path resFolderOf(const fs::path& package) {
    fs::path folder = package.parent_path();
    while (folder.has_relative_path() && paths::foldedName(folder.filename()) != "res") {
        folder = folder.parent_path();
    }
    return folder.has_relative_path() ? folder : fs::path();
}

std::set<fs::path> resFoldersOf(const Product& product) {
    std::set<fs::path> resFolders;
    for (const auto* packages : {&product.objectPackages, &product.objectBundles}) {
        for (const fs::path& package : *packages) {
            if (fs::path res = resFolderOf(package); !res.empty()) {
                resFolders.insert(std::move(res));
            }
        }
    }
    return resFolders;
}

} // namespace

std::vector<std::filesystem::path> addedPackages(const std::vector<Product>& products) {
    std::vector<std::filesystem::path> packages;
    for (const Product& product : openingOrder(products)) {
        packages.insert(packages.end(), product.addedPackages.begin(), product.addedPackages.end());
    }
    return packages;
}

std::vector<fs::path> catalogPackages(const Product& product, std::string_view folder) {
    std::vector<fs::path> packages = product.addedPackages;
    for (const fs::path& res : resFoldersOf(product)) {
        std::error_code error;
        for (fs::directory_iterator it(paths::anyCase(res / "Catalog" / folder), error), end; !error && it != end; it.increment(error)) {
            if (paths::foldedName(it->path().extension()) == ".package" && !isAddedPackage(it->path())) {
                packages.push_back(it->path());
            }
        }
    }
    std::sort(packages.begin(), packages.end(), opensBefore);
    return packages;
}

std::vector<fs::path> catalogPackages(const std::vector<Product>& products, std::string_view folder) {
    std::vector<fs::path> packages;
    for (const Product& product : openingOrder(products)) {
        const auto more = catalogPackages(product, folder);
        packages.insert(packages.end(), more.begin(), more.end());
    }
    return packages;
}

std::vector<fs::path> languagePackages(const Product& product, std::string_view folder) {
    std::vector<fs::path> packages;
    const std::string_view language = paths::languageName(str::textLanguage());
    if (language.empty()) {
        return packages;
    }
    for (const fs::path& res : resFoldersOf(product)) {
        std::error_code error;
        for (fs::directory_iterator it(paths::anyCase(res / "Locale" / language / folder), error), end; !error && it != end; it.increment(error)) {
            if (paths::foldedName(it->path().extension()) == ".package") {
                packages.push_back(it->path());
            }
        }
    }
    std::sort(packages.begin(), packages.end(), opensBefore);
    return packages;
}

std::vector<fs::path> languageModelPackages(const std::vector<Product>& products) {
    std::vector<fs::path> packages;
    for (const Product& product : openingOrder(products)) {
        const auto more = languagePackages(product, gameNumber(product) == 0 ? "Sims3D" : "3D");
        packages.insert(packages.end(), more.begin(), more.end());
    }
    return packages;
}

bool isLanguagePackage(const fs::path& package) {
    return paths::foldedName(package.parent_path().parent_path().parent_path().filename()) == "locale";
}

std::optional<std::uint32_t> addedPackageGroup(const fs::path& package) {
    return isAddedPackage(package) ? std::optional(packageNameGroup(package)) : std::nullopt;
}

dbpf::ResourceKey packageKey(const fs::path& package, dbpf::ResourceKey key) {
    if (key.group == 0xFFFFFFFF) {
        key.group = packageNameGroup(package);
    }
    return key;
}

LastCopies::LastCopies(const std::vector<fs::path>& packages, std::span<const std::uint32_t> types) {
    for (std::size_t i = 0; i < packages.size(); ++i) {
        try {
            dbpf::Package package{packages[i]};
            for (const auto& e : package.entries()) {
                if (std::find(types.begin(), types.end(), e.key.type) != types.end()) {
                    places_[packageKey(packages[i], e.key)] = i;
                }
            }
        } catch (const std::exception&) {
            continue;
        }
    }
}

bool LastCopies::isIn(std::size_t place, const fs::path& package, const dbpf::ResourceKey& key) const {
    const auto at = places_.find(packageKey(package, key));
    return at == places_.end() || at->second == place;
}

void addInstallPackages(ResourceIndex& index, const std::vector<fs::path>& packages) {
    for (const fs::path& package : packages) {
        try {
            index.addPackage(package, addedPackageGroup(package));
        } catch (const std::exception& ex) {
            diag::warnOnce("install: " + diag::utf8(package) + " can't be read and is left out: " + ex.what());
        }
    }
}

void addAddedPackages(ResourceIndex& index, const std::vector<Product>& products) {
    addInstallPackages(index, addedPackages(products));
}

} // namespace ts2::content
