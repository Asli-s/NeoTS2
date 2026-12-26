#include "content/resource_index.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace ts2::content {

namespace {

// The C runtime allows 512 open files by default, and an install plus a neighborhood's character
// files is more packages than that.
constexpr std::size_t kMaxOpenPackages = 16;

// Marks a resource's package number as one of the shared packages'.
constexpr std::size_t kSharedPackage = (std::numeric_limits<std::size_t>::max() >> 1) + 1;

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;

// The package number of a resource a refreshed package no longer holds. It is left out of every
// listing and lookup.
constexpr std::size_t kDroppedPackage = std::numeric_limits<std::size_t>::max();

// An empty slot of a key table. A list may hold one place fewer than this.
constexpr std::uint32_t kEmptySlot = std::numeric_limits<std::uint32_t>::max();

} // namespace

std::size_t ResourceIndex::KeyTable::slotOf(const dbpf::ResourceKey& key) const {
    // The hash's high bits, spread by a multiply, pick the slot.
    return static_cast<std::size_t>((static_cast<std::uint64_t>(dbpf::ResourceKeyHash{}(key)) * 0x9E3779B97F4A7C15ull) >> shift_);
}

std::size_t ResourceIndex::KeyTable::find(const dbpf::ResourceKey& key, std::span<const Resource> resources) const {
    if (slots_.empty()) {
        return kNone;
    }
    const std::size_t mask = slots_.size() - 1;
    // The table is never full, so an empty slot ends the search.
    for (std::size_t i = slotOf(key);; i = (i + 1) & mask) {
        const std::uint32_t place = slots_[i];
        if (place == kEmptySlot) {
            return kNone;
        }
        if (resources[place].entry.key == key) {
            return place;
        }
    }
}

void ResourceIndex::KeyTable::add(std::size_t place, std::span<const Resource> resources) {
    if (place >= kEmptySlot) {
        throw std::length_error("packages: more resources than an index can hold");
    }
    reserve(count_ + 1, resources);
    const std::size_t mask = slots_.size() - 1;
    std::size_t i = slotOf(resources[place].entry.key);
    while (slots_[i] != kEmptySlot) {
        i = (i + 1) & mask;
    }
    slots_[i] = static_cast<std::uint32_t>(place);
    ++count_;
}

void ResourceIndex::KeyTable::erase(const dbpf::ResourceKey& key, std::span<const Resource> resources) {
    if (slots_.empty()) {
        return;
    }
    const std::size_t mask = slots_.size() - 1;
    std::size_t hole = slotOf(key);
    for (;; hole = (hole + 1) & mask) {
        if (slots_[hole] == kEmptySlot) {
            return;
        }
        if (resources[slots_[hole]].entry.key == key) {
            break;
        }
    }
    slots_[hole] = kEmptySlot;
    --count_;
    // A key after the hole moves back into it when its search would otherwise stop at the hole.
    for (std::size_t j = (hole + 1) & mask; slots_[j] != kEmptySlot; j = (j + 1) & mask) {
        const std::size_t home = slotOf(resources[slots_[j]].entry.key);
        const bool stays = hole <= j ? (home > hole && home <= j) : (home > hole || home <= j);
        if (!stays) {
            slots_[hole] = slots_[j];
            slots_[j] = kEmptySlot;
            hole = j;
        }
    }
}

void ResourceIndex::KeyTable::reserve(std::size_t count, std::span<const Resource> resources) {
    // At most three quarters full, so searches stay short.
    if (count * 4 <= slots_.size() * 3) {
        return;
    }
    std::size_t slots = std::max<std::size_t>(16, slots_.size());
    while (slots * 3 < count * 4) {
        slots *= 2;
    }
    rebuild(slots, resources);
}

void ResourceIndex::KeyTable::rebuild(std::size_t slots, std::span<const Resource> resources) {
    std::vector<std::uint32_t> old(slots, kEmptySlot);
    old.swap(slots_);
    shift_ = 64 - std::countr_zero(slots);
    const std::size_t mask = slots - 1;
    for (const std::uint32_t place : old) {
        if (place == kEmptySlot) {
            continue;
        }
        std::size_t i = slotOf(resources[place].entry.key);
        while (slots_[i] != kEmptySlot) {
            i = (i + 1) & mask;
        }
        slots_[i] = place;
    }
}

void ResourceIndex::SharedPackages::add(const std::filesystem::path& path, std::uintmax_t fileSize, std::span<const dbpf::IndexEntry> entries, std::uint32_t localGroup) {
    const std::size_t package = kSharedPackage | paths_.size();
    byKey_.reserve(resources_.size() + entries.size(), resources_);
    for (dbpf::IndexEntry entry : entries) {
        if (entry.key.group == kLocalGroup) {
            entry.key.group = localGroup;
        }
        ++stats_.entriesSeen;
        if (const std::size_t at = byKey_.find(entry.key, resources_); at != KeyTable::kNone) {
            overridden_.push_back({entry.key.type, static_cast<std::uint32_t>(resources_[at].package & ~kSharedPackage)});
            resources_[at] = {entry, package};
            ++stats_.overridden;
        } else {
            resources_.push_back({entry, package});
            byKey_.add(resources_.size() - 1, resources_);
        }
    }
    paths_.push_back(path);
    sizes_.push_back(fileSize);
}

std::vector<std::filesystem::path> ResourceIndex::SharedPackages::packagesWith(std::uint32_t type) const {
    std::vector<std::size_t> packages;
    for (const Resource& resource : resources_) {
        if (resource.entry.key.type == type) {
            packages.push_back(resource.package & ~kSharedPackage);
        }
    }
    for (const Overridden& resource : overridden_) {
        if (resource.type == type) {
            packages.push_back(resource.package);
        }
    }
    std::ranges::sort(packages);
    packages.erase(std::ranges::unique(packages).begin(), packages.end());
    std::vector<std::filesystem::path> paths;
    paths.reserve(packages.size());
    for (const std::size_t package : packages) {
        paths.push_back(paths_[package]);
    }
    return paths;
}

bool ResourceIndex::addPackage(const std::filesystem::path& path,
                               std::optional<std::uint32_t> localGroup) {
    auto package = std::make_unique<dbpf::Package>(path);
    if (package->appleDouble()) {
        diag::warnOnce("packages: AppleDouble metadata is left out: " + diag::utf8(path.filename()));
        return false;
    }
    keepPackage(std::move(package), path, localGroup);
    return true;
}

void ResourceIndex::addPackage(const std::filesystem::path& path, std::span<const std::uint8_t> bytes, std::optional<std::uint32_t> localGroup) {
    keepPackage(std::make_unique<dbpf::Package>(bytes), path, localGroup);
}

void ResourceIndex::keepPackage(std::unique_ptr<dbpf::Package> package, const std::filesystem::path& path, std::optional<std::uint32_t> localGroup) {
    addEntries(package->entries(), localGroup);
    // The index now holds them, and reading a resource takes its entry from there.
    package->forgetEntries();
    packages_.push_back(std::move(package));
    paths_.push_back(path);
    localGroups_.push_back(localGroup);
}

bool ResourceIndex::refreshPackage(const std::filesystem::path& path) {
    std::error_code error;
    bool held = false;
    for (std::size_t i = 0; i < paths_.size(); ++i) {
        if (paths_[i] != path && !std::filesystem::equivalent(paths_[i], path, error)) {
            continue;
        }
        auto fresh = std::make_unique<dbpf::Package>(path);
        std::erase(openPackages_, i);
        packages_[i]->close();
        std::unordered_map<dbpf::ResourceKey, dbpf::IndexEntry, dbpf::ResourceKeyHash> now;
        for (dbpf::IndexEntry entry : fresh->entries()) {
            if (localGroups_[i] && entry.key.group == kLocalGroup) {
                entry.key.group = *localGroups_[i];
            }
            now[entry.key] = entry;
        }
        for (std::size_t r = 0; r < resources_.size(); ++r) {
            Resource& resource = resources_[r];
            if (resource.package != i) {
                continue;
            }
            if (const auto it = now.find(resource.entry.key); it != now.end()) {
                resource.entry = it->second;
                now.erase(it);
            } else {
                if (byKey_.find(resource.entry.key, resources_) == r) {
                    byKey_.erase(resource.entry.key, resources_);
                }
                resource.package = kDroppedPackage;
            }
        }
        // A key a later package already holds stays that package's, as the load order gives it.
        std::vector<dbpf::IndexEntry> added;
        for (const auto& [key, entry] : now) {
            const std::size_t at = byKey_.find(key, resources_);
            const std::size_t owner = at != KeyTable::kNone ? resources_[at].package : kDroppedPackage;
            const bool laterPackage = owner != kDroppedPackage && (owner & kSharedPackage) == 0 && owner > i;
            if (!laterPackage) {
                added.push_back(entry);
            }
        }
        // Already in the index's own groups, so filed as they are.
        addEntriesOf(i, added, std::nullopt);
        fresh->forgetEntries();
        packages_[i] = std::move(fresh);
        const std::lock_guard lock(*listLock_);
        listed_ = false;
        held = true;
    }
    return held;
}

void ResourceIndex::addIndexed(const std::filesystem::path& path, std::uintmax_t fileSize, std::span<const dbpf::IndexEntry> entries, std::uint32_t localGroup) {
    addEntries(entries, localGroup);
    packages_.push_back(std::make_unique<dbpf::Package>(path, fileSize));
    paths_.push_back(path);
    localGroups_.push_back(localGroup);
}

// Call before adding the package to packages_, whose new place the resources name.
void ResourceIndex::addEntries(std::span<const dbpf::IndexEntry> entries, std::optional<std::uint32_t> localGroup) {
    addEntriesOf(packages_.size(), entries, localGroup);
}

void ResourceIndex::addEntriesOf(std::size_t packageIndex, std::span<const dbpf::IndexEntry> entries, std::optional<std::uint32_t> localGroup) {
    byKey_.reserve(resources_.size() + entries.size(), resources_);
    for (dbpf::IndexEntry entry : entries) {
        if (localGroup && entry.key.group == kLocalGroup) {
            entry.key.group = *localGroup;
        }
        ++stats_.entriesSeen;
        if (const std::size_t at = byKey_.find(entry.key, resources_); at != KeyTable::kNone) {
            resources_[at] = {entry, packageIndex};
            ++stats_.overridden;
        } else {
            resources_.push_back({entry, packageIndex});
            byKey_.add(resources_.size() - 1, resources_);
            stats_.overridden += shared_ && shared_->byKey_.contains(entry.key, shared_->resources_) ? 1 : 0;
        }
    }
    const std::lock_guard lock(*listLock_);
    listed_ = false;
}

void ResourceIndex::addShared(std::shared_ptr<const SharedPackages> packages) {
    for (std::size_t package : openPackages_) {
        if ((package & kSharedPackage) != 0) {
            sharedFiles_[package & ~kSharedPackage]->close();
        }
    }
    std::erase_if(openPackages_, [](std::size_t package) { return (package & kSharedPackage) != 0; });
    sharedFiles_.clear();
    shared_ = std::move(packages);
    sharedAt_ = resources_.size();
    firstPackageAfterShared_ = packages_.size();
    if (shared_) {
        sharedFiles_.resize(shared_->packageCount());
        stats_.entriesSeen += shared_->stats_.entriesSeen;
        stats_.overridden += shared_->stats_.overridden;
        for (const Resource& own : resources_) {
            stats_.overridden += shared_->byKey_.contains(own.entry.key, shared_->resources_) ? 1 : 0;
        }
    }
    const std::lock_guard lock(*listLock_);
    listed_ = false;
}

// The order the resources would have if the shared packages were added to the index one by one: a
// resource overriding an earlier one takes its place, and new ones follow.
const ResourceIndex::ResourceList& ResourceIndex::resources() const {
    const std::lock_guard lock(*listLock_);
    if (listed_) {
        return list_;
    }
    auto& items = list_.items;
    items.clear();
    if (!shared_) {
        items.reserve(resources_.size());
        for (const Resource& r : resources_) {
            if (r.package != kDroppedPackage) {
                items.push_back(&r);
            }
        }
    } else {
        items.reserve(resources_.size() + shared_->resources_.size());
        for (std::size_t i = 0; i < sharedAt_; ++i) {
            if (resources_[i].package == kDroppedPackage) {
                continue;
            }
            const std::size_t over = shared_->byKey_.find(resources_[i].entry.key, shared_->resources_);
            const bool sharedWins = over != KeyTable::kNone && resources_[i].package < firstPackageAfterShared_;
            items.push_back(sharedWins ? &shared_->resources_[over] : &resources_[i]);
        }
        for (const Resource& r : shared_->resources_) {
            const std::size_t own = byKey_.find(r.entry.key, resources_);
            if (own == KeyTable::kNone) {
                items.push_back(&r);
            } else if (own >= sharedAt_) {
                items.push_back(&resources_[own]);
            }
        }
        for (std::size_t i = sharedAt_; i < resources_.size(); ++i) {
            if (resources_[i].package != kDroppedPackage && !shared_->byKey_.contains(resources_[i].entry.key, shared_->resources_)) {
                items.push_back(&resources_[i]);
            }
        }
    }
    listed_ = true;
    return list_;
}

const ResourceIndex::Resource* ResourceIndex::find(const dbpf::ResourceKey& key) const {
    const std::size_t own = byKey_.find(key, resources_);
    if (shared_ && (own == KeyTable::kNone || resources_[own].package < firstPackageAfterShared_)) {
        if (const std::size_t over = shared_->byKey_.find(key, shared_->resources_); over != KeyTable::kNone) {
            return &shared_->resources_[over];
        }
    }
    return own != KeyTable::kNone ? &resources_[own] : nullptr;
}

std::vector<std::uint8_t> ResourceIndex::read(const Resource& resource) {
    return use(resource.package).read(resource.entry);
}

std::vector<std::uint8_t> ResourceIndex::readRaw(const Resource& resource) {
    return use(resource.package).readRaw(resource.entry);
}

std::unique_ptr<dbpf::Package> ResourceIndex::openPackage(std::size_t package) const {
    if ((package & kSharedPackage) != 0) {
        const std::size_t at = package & ~kSharedPackage;
        return std::make_unique<dbpf::Package>(shared_->paths_[at], shared_->sizes_[at]);
    }
    return std::make_unique<dbpf::Package>(paths_.at(package));
}

std::optional<std::filesystem::path> ResourceIndex::customPackage(const dbpf::ResourceKey& key) const {
    const std::size_t own = byKey_.find(key, resources_);
    if (!shared_ || (own != KeyTable::kNone && own < sharedAt_)) {
        return std::nullopt;
    }
    const Resource* found = find(key);
    return found != nullptr ? std::optional(packagePath(found->package)) : std::nullopt;
}

const std::filesystem::path& ResourceIndex::packagePath(std::size_t package) const {
    if ((package & kSharedPackage) != 0) {
        return shared_->paths_[package & ~kSharedPackage];
    }
    return package < paths_.size() ? paths_[package] : shared_->paths_[package - paths_.size()];
}

std::size_t ResourceIndex::packageNumber(std::size_t package) const {
    return (package & kSharedPackage) != 0 ? paths_.size() + (package & ~kSharedPackage) : package;
}

dbpf::Package& ResourceIndex::packageAt(std::size_t package) {
    if ((package & kSharedPackage) == 0) {
        return *packages_[package];
    }
    const std::size_t at = package & ~kSharedPackage;
    if (!sharedFiles_[at]) {
        sharedFiles_[at] = std::make_unique<dbpf::Package>(shared_->paths_[at], shared_->sizes_[at]);
    }
    return *sharedFiles_[at];
}

dbpf::Package& ResourceIndex::use(std::size_t package) {
    if (const auto it = std::find(openPackages_.begin(), openPackages_.end(), package);
        it != openPackages_.end()) {
        openPackages_.erase(it);
    } else if (openPackages_.size() == kMaxOpenPackages) {
        packageAt(openPackages_.front()).close();
        openPackages_.erase(openPackages_.begin());
    }
    openPackages_.push_back(package);
    return packageAt(package);
}

} // namespace ts2::content
