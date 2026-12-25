#include "scene/collection_edit.hpp"

#include "content/downloads.hpp"
#include "content/household_wardrobes.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/image.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "scene/assets.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <system_error>

namespace ts2::scene {

namespace {

namespace fs = std::filesystem;
using scenegraph::Link;
using Properties = std::map<std::string, std::string>;

constexpr std::uint32_t kThisPackage = 0xFFFFFFFF;
constexpr std::uint32_t kImage = 0x856DDBAC, kStringTable = 0x53545223;
// Far more than a collection's package needs, so that a broken file can't take much memory.
constexpr std::uintmax_t kMaxPackageBytes = 64u << 20;

std::vector<std::uint8_t> readFile(const fs::path& file) {
    std::error_code error;
    const std::uintmax_t size = fs::file_size(file, error);
    if (error || size > kMaxPackageBytes) {
        throw std::runtime_error("the collection's package can't be read");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream in(file, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("the collection's package can't be read");
    }
    return bytes;
}

// Written beside the file and then put in its place, so a full disk can't lose the collection.
void writeFile(const fs::path& file, const std::vector<std::uint8_t>& bytes) {
    fs::path written = file;
    written += ".new";
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    std::error_code error;
    if (out) {
        fs::rename(written, file, error);
    }
    if (!out || error) {
        std::error_code ignored;
        fs::remove(written, ignored);
        throw std::runtime_error("the collection's package can't be written");
    }
}

// A collection's package, changed in memory and written as a whole.
class CollectionFile {
public:
    CollectionFile() = default;
    explicit CollectionFile(const fs::path& file) : group_(content::packageNameGroup(file)) {
        before_ = readFile(file);
        package_ = dbpf::readImage(before_);
        dbpf::Package reader{std::span<const std::uint8_t>(before_)};
        for (const auto& entry : reader.entries()) {
            if (entry.key.type == content::kCollectionType || entry.key.type == content::kBinaryIndexType || entry.key.type == reflist::kType ||
                entry.key.type == kStringTable) {
                bodies_.emplace_back(entry.key, reader.read(entry));
            }
        }
    }

    // The key a resource of this package has in the file, for the group its name gives it.
    std::optional<dbpf::ResourceKey> find(std::uint32_t type, std::uint32_t instance, std::uint32_t instanceHigh = 0) const {
        for (const auto& r : package_.resources) {
            if (r.key.type == type && r.key.instance == instance && r.key.instanceHigh == instanceHigh && own(r.key.group)) {
                return r.key;
            }
        }
        return std::nullopt;
    }

    const std::vector<std::uint8_t>* body(const dbpf::ResourceKey& key) const {
        const auto it = std::ranges::find_if(bodies_, [&](const auto& b) { return b.first == key; });
        return it != bodies_.end() ? &it->second : nullptr;
    }

    void put(const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
        for (auto& r : package_.resources) {
            if (r.key == key) {
                r = dbpf::storeResource(key, body);
                return;
            }
        }
        package_.resources.push_back(dbpf::storeResource(key, body));
        package_.dataOrder.push_back(package_.resources.size() - 1);
    }

    void drop(const dbpf::ResourceKey& key) {
        dbpf::removeResources(package_, [&](const dbpf::ResourceKey& k) { return k == key; });
    }

    void write(const fs::path& file) const {
        const auto bytes = dbpf::writeImage(package_);
        dbpf::verifyImage(bytes, package_);
        writeFile(file, bytes);
    }

    // Puts the file back as it was read.
    void undo(const fs::path& file) const { writeFile(file, before_); }

private:
    bool own(std::uint32_t group) const { return group == kThisPackage || group == group_; }

    std::uint32_t group_ = 0;
    std::vector<std::uint8_t> before_;
    dbpf::PackageImage package_;
    std::vector<std::pair<dbpf::ResourceKey, std::vector<std::uint8_t>>> bodies_;
};

// The keys a record names, equal ones listed once.
class Keys {
public:
    std::uint32_t place(const Link& key) {
        const auto it = std::ranges::find_if(links_, [&](const Link& l) {
            return l.type == key.type && l.group == key.group && l.instance == key.instance && l.instanceHigh == key.instanceHigh;
        });
        if (it != links_.end()) {
            return static_cast<std::uint32_t>(it - links_.begin());
        }
        links_.push_back(key);
        return static_cast<std::uint32_t>(links_.size() - 1);
    }
    std::vector<std::uint8_t> bytes() const { return reflist::write(links_); }

private:
    std::vector<Link> links_;
};

propset::Property number(const char* name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}

propset::Property text(const char* name, const std::string& value) {
    return {propset::kStringType, name, 0, value, {}};
}

propset::Property sortIndexProperty(std::int32_t value) {
    return {propset::kIntType, "sortindex", static_cast<std::uint32_t>(value), {}, {}};
}

// What a collection's and an item's record have in common.
struct Common {
    Link icon{}, strings{};
    std::string creator = "00000000-0000-0000-0000-000000000000";
    std::int32_t sortIndex = 0;
    std::uint32_t stringIndex = 0;
};

struct CollectionRecord : Common {
    std::string type;
    std::uint32_t flags = 0;
};

struct ItemRecord : Common {
    Link collection{}, object{};
};

// A key a record names by its place in the reference list, or in older ones by fields of its own.
Link namedKey(const Properties& p, const std::vector<Link>& links, const char* place, const char* type, const char* group, const char* instance) {
    if (p.contains(place)) {
        const std::uint32_t at = propset::number(p, place);
        return at < links.size() ? links[at] : Link{};
    }
    return {propset::number(p, type), propset::number(p, group), propset::number(p, instance), 0};
}

std::pair<Properties, std::vector<Link>> recordOf(const CollectionFile& file, const dbpf::ResourceKey& key) {
    const auto* body = file.body(key);
    if (body == nullptr) {
        throw std::runtime_error("the collection's package doesn't hold one of its records");
    }
    const auto* refs = file.body({reflist::kType, key.group, key.instance, key.instanceHigh});
    return {propset::parse(*body), refs != nullptr ? reflist::parse(*refs) : std::vector<Link>{}};
}

void readCommon(Common& record, const Properties& p, const std::vector<Link>& links) {
    record.icon = namedKey(p, links, "iconidx", "iconrestypeid", "icongroupid", "iconid");
    record.strings = namedKey(p, links, "stringsetidx", "stringsetrestypeid", "stringsetgroupid", "stringsetid");
    if (const auto creator = p.find("creatorid"); creator != p.end()) {
        record.creator = creator->second;
    }
    record.sortIndex = sortIndexOf(p);
    record.stringIndex = propset::number(p, "stringindex");
}

CollectionRecord readCollectionRecord(const CollectionFile& file, const dbpf::ResourceKey& key) {
    const auto [p, links] = recordOf(file, key);
    CollectionRecord record;
    readCommon(record, p, links);
    const auto type = p.find("type");
    record.type = type != p.end() ? type->second : std::string();
    record.flags = propset::number(p, "flags");
    return record;
}

ItemRecord readItemRecord(const CollectionFile& file, const dbpf::ResourceKey& key) {
    const auto [p, links] = recordOf(file, key);
    const auto keys = content::binaryIndexKeys(p, links);
    if (!keys) {
        throw std::runtime_error("one of the collection's items can't be read");
    }
    ItemRecord record;
    readCommon(record, p, links);
    record.collection = keys->collection;
    record.object = keys->object;
    return record;
}

// The records below are written with all their fields, in the game's order. The game writes older
// ones in this form too when it changes them.
void putRecord(CollectionFile& file, const dbpf::ResourceKey& key, const std::vector<propset::Property>& properties, const Keys& keys) {
    file.put(key, propset::writeBinary(properties));
    file.put({reflist::kType, key.group, key.instance, key.instanceHigh}, keys.bytes());
}

void putCollection(CollectionFile& file, const dbpf::ResourceKey& key, const CollectionRecord& record) {
    Keys keys;
    const std::uint32_t icon = keys.place(record.icon), strings = keys.place(record.strings);
    putRecord(file, key,
              {text("type", record.type), number("iconidx", icon), number("stringsetidx", strings), text("creatorid", record.creator),
               sortIndexProperty(record.sortIndex), number("flags", record.flags), number("stringindex", record.stringIndex)},
              keys);
}

void putItem(CollectionFile& file, const dbpf::ResourceKey& key, const ItemRecord& record) {
    Keys keys;
    const std::uint32_t icon = keys.place(record.icon), strings = keys.place(record.strings);
    const std::uint32_t collection = keys.place(record.collection), object = keys.place(record.object);
    putRecord(file, key,
              {number("iconidx", icon), number("stringsetidx", strings), number("binidx", collection), number("objectidx", object),
               text("creatorid", record.creator), sortIndexProperty(record.sortIndex), number("stringindex", record.stringIndex)},
              keys);
}

const char* typeOf(std::uint32_t kind) {
    switch (kind) {
    case kHomeCollection: return "collection";
    case kCommunityCollection: return "communitylotcollection";
    case kHomeCollection | kCommunityCollection: return "lotcollection";
    default: throw std::runtime_error("a collection is for homes, community lots or both");
    }
}

// The icon as the game's own are kept: a plain 32-bit Targa image, its rows from the bottom.
std::vector<std::uint8_t> iconBytes(const tga::Pixels& icon) {
    const std::size_t row = std::size_t{icon.width} * 4;
    if (icon.width == 0 || icon.height == 0 || icon.width > 0xFFFF || icon.height > 0xFFFF || icon.rgba.size() != row * icon.height) {
        throw std::runtime_error("the collection's icon is empty or broken");
    }
    std::vector<std::uint8_t> out{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (const std::uint32_t side : {icon.width, icon.height}) {
        out.push_back(static_cast<std::uint8_t>(side));
        out.push_back(static_cast<std::uint8_t>(side >> 8));
    }
    out.push_back(32);
    out.push_back(8);
    out.reserve(out.size() + icon.rgba.size());
    for (std::uint32_t y = icon.height; y-- > 0;) {
        const auto* p = icon.rgba.data() + y * row;
        for (std::uint32_t x = 0; x < icon.width; ++x, p += 4) {
            out.insert(out.end(), {p[2], p[1], p[0], p[3]});
        }
    }
    return out;
}

// Sets text `place` of the game's language. A language without texts starts as a copy of US English.
std::vector<std::uint8_t> withText(const std::vector<std::uint8_t>* table, std::size_t place, const std::string& value) {
    constexpr std::uint8_t kUsEnglish = 1;
    // Far more texts than a collection's table has.
    constexpr std::size_t kMaxPlace = 256;
    if (place > kMaxPlace) {
        throw std::runtime_error("the collection's name has no place in its table");
    }
    std::map<int, std::vector<str::Entry>> languages;
    str::Record record;
    if (table != nullptr) {
        const auto read = str::parse(*table);
        record.name = read.name;
        for (const auto& e : read.entries) {
            languages[str::languageOrder(e.language)].push_back(e);
        }
    }
    const std::uint8_t language = str::textLanguage();
    auto& own = languages[str::languageOrder(language)];
    if (own.empty() && language != kUsEnglish) {
        own = languages[str::languageOrder(kUsEnglish)];
        for (auto& e : own) {
            e.language = language;
        }
    }
    while (own.size() <= place) {
        own.push_back({language, {}, {}});
    }
    own[place].value = value;
    for (auto& [order, entries] : languages) {
        record.entries.insert(record.entries.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    }
    return str::writeRecord(record);
}

dbpf::ResourceKey ownKey(const CollectionFile& file, std::uint32_t type, std::uint32_t instance, std::uint32_t instanceHigh) {
    const auto key = file.find(type, instance, instanceHigh);
    if (!key) {
        throw std::runtime_error("the collection's package doesn't hold one of its records");
    }
    return *key;
}

dbpf::ResourceKey collectionKey(const CollectionFile& file, const BuyCollection& c) {
    return ownKey(file, content::kCollectionType, c.collection.key.instance, c.collection.key.instanceHigh);
}

Link objectKey(CollectionItem::Kind kind, std::uint32_t id) {
    constexpr std::uint32_t kObject = 0x69DA3F9F, kCovering = 0xE9DA450E, kFloorGroup = 1, kWallGroup = 2;
    switch (kind) {
    case CollectionItem::Kind::Floor: return {kCovering, kFloorGroup, id, 0};
    case CollectionItem::Kind::Wall: return {kCovering, kWallGroup, id, 0};
    default: return {kObject, 0, id, 0};
    }
}

const fs::path& packageOf(const BuyCollection& collection, const CollectionItem& item) {
    return item.elsewhere.empty() ? collection.package : item.elsewhere;
}

// Writes the sort indexes that differ from the items' own, and takes them over.
void setSortIndexes(BuyCollection& collection, std::vector<CollectionItem> items) {
    std::map<std::pair<fs::path, std::uint32_t>, std::int32_t> before;
    for (const auto& item : collection.items) {
        before.emplace(std::pair(item.elsewhere, item.record), item.sortIndex);
    }
    std::map<fs::path, CollectionFile> files;
    for (const auto& item : items) {
        if (before.at({item.elsewhere, item.record}) != item.sortIndex) {
            auto& file = files.try_emplace(packageOf(collection, item), packageOf(collection, item)).first->second;
            const auto key = ownKey(file, content::kBinaryIndexType, item.record, 0);
            auto record = readItemRecord(file, key);
            record.sortIndex = item.sortIndex;
            putItem(file, key, record);
        }
    }
    for (auto it = files.begin(); it != files.end(); ++it) {
        try {
            it->second.write(it->first);
        } catch (...) {
            for (auto written = files.begin(); written != it; ++written) {
                written->second.undo(written->first);
            }
            throw;
        }
    }
    collection.items = std::move(items);
}

} // namespace

BuyCollection makeCollection(const fs::path& folder, const std::string& name, const tga::Pixels& icon, std::uint32_t kind, std::int32_t sortIndex) {
    constexpr std::uint32_t kFlags = 0x12;
    std::error_code error;
    fs::create_directories(folder, error);
    std::random_device random;
    BuyCollection made;
    do {
        made.package = folder / std::format("0x{:08x}.package", static_cast<std::uint32_t>(random()));
    } while (fs::exists(made.package, error));

    CollectionFile file;
    CollectionRecord record;
    record.icon = {kImage, kThisPackage, 1, 0};
    record.strings = {kStringTable, kThisPackage, 1, 0};
    record.type = typeOf(kind);
    record.flags = kFlags;
    record.sortIndex = sortIndex;
    file.put({kImage, kThisPackage, 1, 0}, iconBytes(icon));
    file.put({kStringTable, kThisPackage, 1, 0}, withText(nullptr, 0, name));
    putCollection(file, {content::kCollectionType, kThisPackage, 1, 0}, record);
    file.write(made.package);

    made.collection = {{content::kCollectionType, content::packageNameGroup(made.package), 1, 0}, kind, kFlags, sortIndex, {}};
    made.name = name;
    made.icon = icon;
    return made;
}

std::int32_t nextSortIndex(const std::vector<BuyCollection>& collections, const CatalogBins& bins, std::uint32_t kind) {
    CatalogBins every;
    every.collections = bins.collections;
    for (const auto& c : collections) {
        every.collections.push_back(c.collection);
    }
    std::int32_t next = 0;
    for (const auto& c : rankedCollections(every)) {
        next = (c.kind & kind) != 0 ? c.sortIndex + 1 : next;
    }
    return next;
}

void changeCollection(BuyCollection& collection, const CollectionChange& change) {
    CollectionFile file(collection.package);
    const auto key = collectionKey(file, collection);
    auto record = readCollectionRecord(file, key);
    if (change.kind) {
        record.type = typeOf(*change.kind);
    }
    if (change.sortIndex) {
        record.sortIndex = *change.sortIndex;
    }
    // A collection without a name or an icon of its own in this package gets one there.
    const auto ownResource = [&](Link& named, std::uint32_t type) {
        if (const auto found = named.type == type ? file.find(type, named.instance, named.instanceHigh) : std::nullopt) {
            return *found;
        }
        std::uint32_t instance = 1;
        while (file.find(type, instance)) {
            ++instance;
        }
        named = {type, kThisPackage, instance, 0};
        return dbpf::ResourceKey{type, kThisPackage, instance, 0};
    };
    if (change.name) {
        const auto strings = ownResource(record.strings, kStringTable);
        file.put(strings, withText(file.body(strings), record.stringIndex, *change.name));
    }
    if (change.icon) {
        file.put(ownResource(record.icon, kImage), iconBytes(*change.icon));
    }
    putCollection(file, key, record);
    file.write(collection.package);
    collection.name = change.name.value_or(collection.name);
    collection.icon = change.icon ? change.icon : collection.icon;
    collection.collection.kind = change.kind.value_or(collection.collection.kind);
    collection.collection.sortIndex = change.sortIndex.value_or(collection.collection.sortIndex);
}

void deleteCollection(const BuyCollection& collection) {
    std::error_code error;
    if (!fs::remove(collection.package, error) || error) {
        throw std::runtime_error("the collection's package can't be deleted");
    }
}

bool holds(const BuyCollection& collection, CollectionItem::Kind kind, std::uint32_t id) {
    return std::ranges::any_of(collection.items, [&](const CollectionItem& item) { return item.kind == kind && item.id == id; });
}

void addCollectionItem(BuyCollection& collection, CollectionItem::Kind kind, std::uint32_t id) {
    if (holds(collection, kind, id)) {
        return;
    }
    CollectionFile file(collection.package);
    const auto key = collectionKey(file, collection);
    CollectionItem item{kind, id, 1, collection.items.empty() ? 0 : collection.items.back().sortIndex + 1, {}};
    while (file.find(content::kBinaryIndexType, item.record) || file.find(reflist::kType, item.record)) {
        ++item.record;
    }
    ItemRecord record;
    record.collection = {key.type, key.group, key.instance, key.instanceHigh};
    record.object = objectKey(kind, id);
    record.sortIndex = item.sortIndex;
    putItem(file, {content::kBinaryIndexType, key.group, item.record, 0}, record);
    file.write(collection.package);
    collection.items.push_back(item);
}

void removeCollectionItem(BuyCollection& collection, std::size_t place) {
    if (place >= collection.items.size()) {
        return;
    }
    const auto& item = collection.items[place];
    CollectionFile file(packageOf(collection, item));
    const auto key = ownKey(file, content::kBinaryIndexType, item.record, 0);
    file.drop(key);
    file.drop({reflist::kType, key.group, key.instance, key.instanceHigh});
    file.write(packageOf(collection, item));
    collection.items.erase(collection.items.begin() + static_cast<std::ptrdiff_t>(place));
}

std::size_t moveCollectionItem(BuyCollection& collection, std::size_t place, CollectionMove move) {
    const std::size_t count = collection.items.size();
    const bool earlier = move == CollectionMove::Earlier || move == CollectionMove::ToFront;
    if (place >= count || (earlier ? place == 0 : place + 1 == count)) {
        return place;
    }
    auto items = collection.items;
    const auto first = items.begin();
    const auto at = static_cast<std::ptrdiff_t>(place);
    std::size_t to = place;
    switch (move) {
    case CollectionMove::Earlier:
        to = place - 1;
        items[place].sortIndex = items[to].sortIndex++;
        std::swap(items[place], items[to]);
        break;
    case CollectionMove::Later:
        to = place + 1;
        items[place].sortIndex = items[to].sortIndex--;
        std::swap(items[place], items[to]);
        break;
    case CollectionMove::ToFront:
        to = 0;
        items[place].sortIndex = items.front().sortIndex - 1;
        std::rotate(first, first + at, first + at + 1);
        break;
    case CollectionMove::ToBack:
        to = count - 1;
        items[place].sortIndex = items.back().sortIndex + 1;
        std::rotate(first + at, first + at + 1, items.end());
        break;
    }
    // Items that share a sort index would not keep this order, so each is put after the one before it.
    for (std::size_t i = 1; i < count; ++i) {
        items[i].sortIndex = std::max(items[i].sortIndex, items[i - 1].sortIndex + 1);
    }
    setSortIndexes(collection, std::move(items));
    return to;
}

std::vector<std::size_t> organizedCollections(std::vector<BuyCollection>& collections, const CatalogBins& bins) {
    std::vector<std::size_t> order;
    for (const std::size_t place : rankedPlaces(collections, bins)) {
        auto& c = collections[place];
        if ((c.collection.kind & (kHomeCollection | kCommunityCollection)) == 0) {
            continue;
        }
        if (!order.empty()) {
            const std::int32_t before = collections[order.back()].collection.sortIndex;
            if (c.collection.sortIndex <= before) {
                changeCollection(c, {{}, {}, {}, before + 1});
            }
        }
        order.push_back(place);
    }
    return order;
}

std::size_t moveCollection(std::vector<BuyCollection>& collections, std::vector<std::size_t>& order, std::size_t place, CollectionMove move) {
    const std::size_t count = order.size();
    const bool earlier = move == CollectionMove::Earlier || move == CollectionMove::ToFront;
    if (place >= count || (earlier ? place == 0 : place + 1 == count)) {
        return place;
    }
    auto& moved = collections[order[place]];
    const std::int32_t own = moved.collection.sortIndex;
    if (move == CollectionMove::ToFront || move == CollectionMove::ToBack) {
        const auto& end = collections[earlier ? order.front() : order.back()].collection;
        changeCollection(moved, {{}, {}, {}, end.sortIndex + (earlier ? -1 : 1)});
        const auto first = order.begin();
        const auto at = static_cast<std::ptrdiff_t>(place);
        if (earlier) {
            std::rotate(first, first + at, first + at + 1);
        } else {
            std::rotate(first + at, first + at + 1, order.end());
        }
        return earlier ? 0 : count - 1;
    }
    const std::size_t to = earlier ? place - 1 : place + 1;
    auto& other = collections[order[to]];
    const std::int32_t theirs = other.collection.sortIndex;
    changeCollection(moved, {{}, {}, {}, theirs});
    try {
        changeCollection(other, {{}, {}, {}, own});
    } catch (...) {
        // Neither moves when the other can't be written.
        changeCollection(moved, {{}, {}, {}, own});
        throw;
    }
    std::swap(order[place], order[to]);
    return to;
}

std::vector<tga::Pixels> playerCollectionIcons(const fs::path& folder) {
    // A folder of ordinary pictures would make the window slow to open, so the count and size are limited.
    constexpr std::size_t kMostFiles = 1000;
    constexpr std::uintmax_t kMostBytes = 1u << 20;
    constexpr std::uint32_t kMostSide = 512;
    std::vector<fs::path> files;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end && files.size() < kMostFiles; it.increment(error)) {
        const std::u8string ending = it->path().extension().u8string();
        const std::string extension = lower(std::string(ending.begin(), ending.end()));
        std::error_code ignored;
        if ((extension == ".bmp" || extension == ".tga" || extension == ".jpg" || extension == ".png") && it->is_regular_file(ignored)) {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);
    std::vector<tga::Pixels> icons;
    for (const auto& file : files) {
        const std::uintmax_t size = fs::file_size(file, error);
        if (error || size > kMostBytes) {
            continue;
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        std::ifstream in(file, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            continue;
        }
        if (auto picture = image::decode(bytes, kMostSide)) {
            icons.push_back(std::move(*picture));
        }
    }
    return icons;
}

} // namespace ts2::scene
