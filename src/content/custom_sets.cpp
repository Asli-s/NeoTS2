#include "content/custom_sets.hpp"

#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>

namespace ts2::content {

namespace {

// Property sets are small. A larger one is broken and left out.
constexpr std::size_t kMostPropertyBytes = 64 * 1024;
constexpr std::size_t kMostTextBytes = 1024 * 1024;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr unsigned kMostReadingThreads = 8;

std::optional<std::uint32_t> number(const std::map<std::string, std::string>& values, const char* key) {
    const auto it = values.find(key);
    if (it == values.end() || it->second.empty()) {
        return std::nullopt;
    }
    char* end = nullptr;
    const unsigned long long v = std::strtoull(it->second.c_str(), &end, 0);
    return end != it->second.c_str() && v <= 0xFFFFFFFFull ? std::optional(static_cast<std::uint32_t>(v)) : std::nullopt;
}

struct Wanted {
    dbpf::IndexEntry entry;
    std::size_t place;  // in the list given back
};

} // namespace

std::vector<CustomSet> readCustomSets(std::uint32_t type) {
    ResourceIndex index;
    addDownloads(index);
    // Each package is opened once, for all of its sets.
    std::map<std::size_t, std::vector<Wanted>> byPackage;
    std::size_t count = 0;
    for (const auto& r : index.resources()) {
        if (r.entry.key.type == type && r.entry.size <= kMostPropertyBytes) {
            byPackage[r.package].push_back({r.entry, count++});
        }
    }
    const std::vector<std::pair<std::size_t, std::vector<Wanted>>> packages(byPackage.begin(), byPackage.end());
    std::vector<std::optional<CustomSet>> found(count);
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next++; i < packages.size(); i = next++) {
            const auto& path = index.packagePath(packages[i].first);
            try {
                const auto package = index.openPackage(packages[i].first);
                for (const Wanted& w : packages[i].second) {
                    try {
                        const auto data = package->read(w.entry);
                        if (data.size() > kMostPropertyBytes) {
                            continue;
                        }
                        CustomSet set{w.entry.key, path, propset::parse(data), {}};
                        const auto group = number(set.values, "stringsetgroupid"), instance = number(set.values, "stringsetid");
                        // A package's own group is filed under its name.
                        const auto* table = group && instance
                                                ? index.find({types::kStringTable, *group == kLocalGroup ? packageNameGroup(path) : *group, *instance, 0})
                                                : nullptr;
                        if (table != nullptr && table->package == packages[i].first && table->entry.size <= kMostTextBytes) {
                            if (const auto bytes = package->read(table->entry); bytes.size() <= kMostTextBytes) {
                                const auto strings = str::parse(bytes);
                                for (const auto* line : strings.inLanguage(str::textLanguage())) {
                                    set.texts.push_back(line->value);
                                }
                            }
                        }
                        found[w.place] = std::move(set);
                    } catch (const std::exception& ex) {
                        diag::warnOnce(std::string("downloads: a property set that can't be read is left out: ") + ex.what());
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("downloads: a package can't be opened: ") + ex.what());
            }
        }
    };
    const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, kMostReadingThreads);
    std::vector<std::thread> others;
    for (unsigned i = 1; i < threads && i < packages.size(); ++i) {
        others.emplace_back(work);
    }
    work();
    for (std::thread& t : others) {
        t.join();
    }
    std::vector<CustomSet> out;
    out.reserve(count);
    for (auto& set : found) {
        if (set) {
            out.push_back(std::move(*set));
        }
    }
    return out;
}

std::vector<std::shared_ptr<const CustomSet>> customSets(std::uint32_t type) {
    struct Kept {
        std::uint64_t choice = 0;
        std::vector<std::shared_ptr<const CustomSet>> sets;
    };
    static std::mutex lock;
    static std::map<std::uint32_t, Kept> keptByType;
    const std::lock_guard guard(lock);
    Kept& kept = keptByType[type];
    if (const std::uint64_t now = downloadsChoice(); kept.choice != now) {
        kept.sets.clear();
        for (CustomSet& set : readCustomSets(type)) {
            kept.sets.push_back(std::make_shared<const CustomSet>(std::move(set)));
        }
        kept.choice = now;
    }
    std::erase_if(kept.sets, [](const auto& set) { return downloadDeleted(set->package); });
    return kept.sets;
}

} // namespace ts2::content
