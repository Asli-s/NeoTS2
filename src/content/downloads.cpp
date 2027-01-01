#include "content/downloads.hpp"

#include "content/download_index.hpp"
#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/long_path.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>

namespace fs = std::filesystem;

namespace ts2::content {

namespace {

// The game has no limits here. These guard against a folder that links back into itself, and are
// far above real mod collections, which reach about 20,000 packages and 8 folders deep.
constexpr int kMostFolderDepth = 32;
constexpr std::size_t kMostPackages = 500000;
constexpr std::size_t kMostTexts = 20000;
// A saved index holds about 32 bytes per resource. A larger file is not read.
constexpr std::uintmax_t kMostIndexBytes = 1u << 30;
constexpr unsigned kMostReadingThreads = 8;

// Packages written or changed since the chosen ones were read (addWrittenDownload).
std::vector<fs::path>& written() {
    static std::vector<fs::path> packages;
    return packages;
}

std::vector<fs::path>& chosenTexts() {
    static std::vector<fs::path> texts;
    return texts;
}

std::vector<IndexedPackage>& chosen() {
    static std::vector<IndexedPackage> packages;
    return packages;
}

std::shared_ptr<const dbpf::PackageReader>& chosenReader() {
    static std::shared_ptr<const dbpf::PackageReader> reader;
    return reader;
}

// What the content indexes take of the chosen packages, made when the first one asks.
std::shared_ptr<const ResourceIndex::SharedPackages>& sharedPackages() {
    static std::shared_ptr<const ResourceIndex::SharedPackages> packages;
    return packages;
}

std::mutex& sharedLock() {
    static std::mutex lock;
    return lock;
}

// `readAgain` chooses the same again after a deletion, as the deleted package may have overridden
// other resources.
struct Choice {
    std::mutex lock;
    std::uint64_t number = 1;
    std::function<void()> readAgain;
    std::set<fs::path> deleted;
    bool outOfDate = false;
};
Choice& choice() {
    static Choice current;
    return current;
}

std::atomic<std::uint64_t> version = 1;

void chooseWith(std::function<void()> read) {
    ++version;
    {
        const std::lock_guard lock(choice().lock);
        ++choice().number;
        choice().readAgain = read;
        choice().deleted.clear();
        choice().outOfDate = false;
    }
    read();
}

// `reader` was made before the packages were read, so what changes from then on is kept.
void choose(std::vector<IndexedPackage> packages, std::vector<fs::path> texts, std::shared_ptr<const dbpf::PackageReader> reader) {
    if (packages.empty()) {
        reader.reset();
    }
    const std::lock_guard lock(sharedLock());
    chosen() = std::move(packages);
    chosenTexts() = std::move(texts);
    sharedPackages().reset();
    chosenReader() = std::move(reader);
}

std::string folded(const fs::path& name) {
    const std::u8string text = name.u8string();
    std::string out(text.begin(), text.end());
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

struct Found {
    std::vector<IndexedPackage> packages;
    std::vector<fs::path> texts;
};

void walk(const fs::path& folder, int depth, bool inDownloads, Found& found) {
    if (depth > kMostFolderDepth) {
        diag::warnOnce("downloads: folders nested more than 32 deep are left out");
        return;
    }
    struct Item {
        std::string name;
        std::u16string order;
        fs::directory_entry entry;
        bool isFolder;
    };
    std::vector<Item> items;
    std::error_code error;
    for (fs::directory_iterator it(files::longPath(folder), error), end; !error && it != end; it.increment(error)) {
        std::error_code kindError;
        const bool isFolder = it->is_directory(kindError);
        if (!kindError) {
            const fs::path name = it->path().filename();
            items.push_back({folded(name), paths::listingKey(name), *it, isFolder});
        }
    }
    if (error) {
        diag::warning("downloads: a folder can't be read: " + diag::utf8(folder) + ": " + error.message());
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        return a.order != b.order ? a.order < b.order : a.entry.path() < b.entry.path();
    });
    for (const Item& item : items) {
        if (item.isFolder) {
            const std::string extension = folded(item.entry.path().extension());
            // The game's scan skips these names at any depth.
            const bool skipped = item.name == "thumbnails" || item.name == "characters" || item.name == "lots" || item.name == "lotcatalog";
            if (!skipped && extension != ".files" && extension != ".sgfiles") {
                walk(files::plainPath(item.entry.path()), depth + 1, inDownloads || (depth == 0 && item.name == "downloads"), found);
            }
        } else if (const std::string extension = folded(item.entry.path().extension()); inDownloads && (extension == ".txt" || extension == ".nlo")) {
            if (found.texts.size() < kMostTexts) {
                found.texts.push_back(files::plainPath(item.entry.path()));
            }
        } else if (extension == ".package") {
            if (found.packages.size() >= kMostPackages) {
                diag::warnOnce("downloads: packages past the first 500,000 are left out");
                return;
            }
            IndexedPackage package;
            package.path = files::plainPath(item.entry.path());
            std::error_code statError;
            package.size = item.entry.file_size(statError);
            package.modified = statError ? 0 : static_cast<std::int64_t>(item.entry.last_write_time(statError).time_since_epoch().count());
            found.packages.push_back(std::move(package));
        }
    }
}

void readOne(IndexedPackage& package, std::string& problem) {
    try {
        const dbpf::Package file(package.path);
        package.usable = !file.appleDouble();
        package.entries = file.entries();
    } catch (const std::exception& ex) {
        package.usable = false;
        problem = ex.what();
    }
}

// Reads the packages' indexes on a few threads, as the first read of each file is slow.
void readAll(std::vector<IndexedPackage*>& packages) {
    if (packages.empty()) {
        return;
    }
    std::vector<std::string> problems(packages.size());
    std::atomic<std::size_t> next{0};
    auto work = [&] {
        for (std::size_t i = next++; i < packages.size(); i = next++) {
            readOne(*packages[i], problems[i]);
        }
    };
    const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, kMostReadingThreads);
    std::vector<std::thread> threads;
    for (unsigned i = 1; i < count && i < packages.size(); ++i) {
        threads.emplace_back(work);
    }
    work();
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (!problems[i].empty()) {
            diag::warning("downloads: a package that can't be read is left out: " + diag::utf8(packages[i]->path.filename()) + ": " + problems[i]);
        }
    }
}

std::vector<IndexedPackage> readSavedIndex(const fs::path& file) {
    std::error_code error;
    const std::uintmax_t size = fs::file_size(file, error);
    if (error || size > kMostIndexBytes) {
        return {};
    }
    try {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        std::ifstream in(file, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            return {};
        }
        return readDownloadIndex(bytes);
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("downloads: the saved index can't be read: ") + ex.what());
        return {};
    }
}

// Written beside its place and moved there, so a closed game never leaves half a file.
void saveIndex(const fs::path& file, const std::vector<IndexedPackage>& packages) {
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    fs::path part = file;
    part += ".part";
    {
        const std::vector<std::uint8_t> bytes = writeDownloadIndex(packages);
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        if (!out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            diag::warnOnce("downloads: the index can't be saved, so the packages will be read again next time");
            return;
        }
    }
    fs::rename(part, file, error);
}

} // namespace

std::vector<fs::path> downloadPackages(const fs::path& saveFolder) {
    Found found;
    walk(saveFolder, 0, false, found);
    std::vector<fs::path> paths;
    paths.reserve(found.packages.size());
    for (IndexedPackage& p : found.packages) {
        paths.push_back(std::move(p.path));
    }
    return paths;
}

std::uint32_t packageNameGroup(const fs::path& package) {
    const std::string name = folded(package.filename());
    return hash::groupId(name.substr(0, name.find('.')));
}

namespace {

void readPackages(const std::vector<fs::path>& packages) {
    auto reader = std::make_shared<const dbpf::PackageReader>();
    std::vector<IndexedPackage> list(packages.size());
    std::vector<IndexedPackage*> toRead;
    for (std::size_t i = 0; i < packages.size(); ++i) {
        list[i].path = packages[i];
        std::error_code error;
        list[i].size = fs::file_size(files::longPath(packages[i]), error);
        toRead.push_back(&list[i]);
    }
    readAll(toRead);
    choose(std::move(list), {}, std::move(reader));
}

void readFolder(const fs::path& saveFolder, const fs::path& indexFile) {
    const auto start = std::chrono::steady_clock::now();
    auto reader = std::make_shared<const dbpf::PackageReader>();
    Found found;
    walk(saveFolder, 0, false, found);
    std::vector<IndexedPackage>& list = found.packages;

    std::vector<IndexedPackage> saved;
    if (!list.empty() && !indexFile.empty()) {
        saved = readSavedIndex(indexFile);
    }
    std::unordered_map<std::string, IndexedPackage*> savedByPath;
    savedByPath.reserve(saved.size());
    for (IndexedPackage& p : saved) {
        savedByPath.emplace(folded(p.path), &p);
    }
    // A package that couldn't be read last time is tried again, as it may only have been locked or still copying.
    std::vector<IndexedPackage*> toRead;
    bool changed = saved.size() != list.size();
    std::vector<const IndexedPackage*> triedAgain;
    for (IndexedPackage& p : list) {
        const auto it = savedByPath.find(folded(p.path));
        const bool same = it != savedByPath.end() && it->second->size == p.size && it->second->modified == p.modified;
        if (same && it->second->usable) {
            p.usable = true;
            p.entries = std::move(it->second->entries);
            continue;
        }
        changed = changed || !same;
        if (same) {
            triedAgain.push_back(&p);
        }
        toRead.push_back(&p);
    }
    readAll(toRead);
    changed = changed || std::ranges::any_of(triedAgain, &IndexedPackage::usable);
    if (!indexFile.empty() && changed) {
        saveIndex(indexFile, list);
    }
    std::size_t leftOut = 0, resources = 0;
    for (const IndexedPackage& p : list) {
        leftOut += p.usable ? 0 : 1;
        resources += p.entries.size();
    }
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (!list.empty()) {
        diag::info("downloads: " + std::to_string(list.size()) + " packages, " + std::to_string(leftOut) + " left out, " + std::to_string(resources) + " resources, " +
                   std::to_string(toRead.size()) + " read anew, in " + std::to_string(took) + " ms");
    }
    choose(std::move(list), std::move(found.texts), std::move(reader));
}

} // namespace

void useDownloads(const std::vector<fs::path>& packages) {
    chooseWith([packages] {
        std::vector<fs::path> left = packages;
        std::erase_if(left, downloadDeleted);
        readPackages(left);
    });
}

void loadDownloads(const fs::path& saveFolder, const fs::path& indexFile) {
    chooseWith([saveFolder, indexFile] { readFolder(saveFolder, indexFile); });
}

bool deleteDownload(const fs::path& package) {
    {
        const std::lock_guard lock(sharedLock());
        if (std::ranges::find(chosen(), package, &IndexedPackage::path) == chosen().end() &&
            std::ranges::find(written(), package) == written().end()) {
            return false;
        }
    }
    try {
        dbpf::Package::keepBytes(package);
        if (!fs::remove(files::longPath(package))) {
            return false;
        }
    } catch (const std::exception& ex) {
        diag::warning("downloads: " + diag::utf8(package.filename()) + " can't be deleted: " + ex.what());
        return false;
    }
    diag::info("downloads: deleted " + diag::utf8(package.filename()));
    {
        const std::lock_guard lock(sharedLock());
        std::erase(written(), package);
    }
    const std::lock_guard lock(choice().lock);
    choice().deleted.insert(package);
    choice().outOfDate = true;
    ++version;
    return true;
}

void downloadChanged() {
    const std::lock_guard lock(choice().lock);
    choice().outOfDate = true;
    ++version;
}

bool downloadDeleted(const fs::path& package) {
    const std::lock_guard lock(choice().lock);
    return choice().deleted.contains(package);
}

std::uint64_t downloadsChoice() {
    const std::lock_guard lock(choice().lock);
    return choice().number;
}

std::uint64_t downloadsVersion() { return version; }

std::uint64_t downloadsStamp() {
    std::uint64_t stamp = 0xCBF29CE484222325ull;
    const auto add = [&](std::string_view bytes) {
        for (const char byte : bytes) {
            stamp = (stamp ^ static_cast<std::uint8_t>(byte)) * 0x100000001B3ull;
        }
    };
    // In an order of their own, so a package written during play leaves the stamp the next run gets.
    std::map<fs::path, std::pair<std::uintmax_t, std::int64_t>> files;
    const auto addNow = [&](const fs::path& file) {
        std::error_code error;
        const fs::path opened = files::longPath(file);
        const auto size = fs::file_size(opened, error);
        const auto time = fs::last_write_time(opened, error);
        files[file] = {error ? 0 : size, error ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count())};
    };
    const std::lock_guard lock(sharedLock());
    for (const IndexedPackage& package : chosen()) {
        const bool neighborhoodFile = folded(package.path.parent_path().filename()) == "neighborhoods" ||
                                      folded(package.path.parent_path().parent_path().filename()) == "neighborhoods";
        if (!neighborhoodFile && !downloadDeleted(package.path)) {
            files[package.path] = {package.size, package.modified};
        }
    }
    std::ranges::for_each(written(), addNow);
    std::ranges::for_each(chosenTexts(), addNow);
    for (const auto& [file, state] : files) {
        add(diag::utf8(file) + "|" + std::to_string(state.first) + "|" + std::to_string(state.second) + "|");
    }
    return stamp;
}

void addWrittenDownload(const fs::path& package) {
    const std::lock_guard lock(sharedLock());
    if (std::ranges::find(written(), package) == written().end()) {
        written().push_back(package);
    }
    ++version;
}

std::vector<fs::path> writtenDownloads() {
    const std::lock_guard lock(sharedLock());
    return written();
}

namespace {

// Call with sharedLock held.
std::shared_ptr<const ResourceIndex::SharedPackages> madeShared() {
    if (!sharedPackages()) {
        auto made = std::make_shared<ResourceIndex::SharedPackages>();
        made->reader = chosenReader();
        for (IndexedPackage& package : chosen()) {
            if (package.usable) {
                made->add(package.path, package.size, package.entries, packageNameGroup(package.path));
            }
            std::vector<dbpf::IndexEntry>{}.swap(package.entries);
        }
        sharedPackages() = std::move(made);
    }
    return sharedPackages();
}

} // namespace

std::vector<fs::path> downloadTexts() {
    const std::lock_guard lock(sharedLock());
    return chosenTexts();
}

std::vector<fs::path> downloadsWith(std::uint32_t type) {
    std::shared_ptr<const ResourceIndex::SharedPackages> packages;
    {
        const std::lock_guard lock(sharedLock());
        packages = madeShared();
    }
    std::vector<fs::path> found = packages->packagesWith(type);
    std::erase_if(found, downloadDeleted);
    return found;
}

std::size_t addDownloads(ResourceIndex& index) {
    {
        // One thread reads again after a deletion. The others wait for it, as the shared packages still
        // hold the deleted one until then.
        static std::mutex reading;
        const std::lock_guard oneReader(reading);
        std::function<void()> readAgain;
        {
            const std::lock_guard lock(choice().lock);
            if (std::exchange(choice().outOfDate, false)) {
                readAgain = choice().readAgain;
            }
        }
        if (readAgain) {
            readAgain();
        }
    }
    std::vector<fs::path> changed;
    std::shared_ptr<const ResourceIndex::SharedPackages> packages;
    {
        const std::lock_guard lock(sharedLock());
        packages = madeShared();
        changed = written();
    }
    const std::size_t added = packages->packageCount();
    if (added > 0 || !changed.empty()) {
        index.addShared(std::move(packages));
    }
    for (const fs::path& package : changed) {
        try {
            index.addPackage(package, packageNameGroup(package));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("downloads: a package written during play can't be read: ") + ex.what());
        }
    }
    return added;
}

namespace {
std::atomic<bool> customAllowed = true;
} // namespace

void allowCustomContent(bool allowed) { customAllowed = allowed; }

bool customContentAllowed() { return customAllowed; }

} // namespace ts2::content
