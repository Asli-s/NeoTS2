#include "sim/new_neighborhood.hpp"

#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "sim/character_file.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <iterator>
#include <numeric>
#include <set>
#include <stdexcept>

namespace ts2::sim {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kGroup = 0xFFFFFFFF;
constexpr std::uint32_t kInstalledPacksType = 0xEBFEE342;
constexpr int kMostNeighborhoods = 999;  // the id has three digits
constexpr std::uint32_t kMainNeighborhood = 1, kDowntown = 3;
constexpr std::array<std::uint8_t, 4> kSeasons{1, 2, 3, 0};
constexpr std::uint32_t kRecordSize = 0x80;  // values 1 and 2 of every neighborhood's record

std::vector<std::uint8_t> infoRecord(const NewNeighborhood& made) {
    lotrecords::NeighborhoodInfo info;
    info.id = made.id;
    info.value1 = made.number;
    info.value2 = made.type;
    info.value3 = made.type == kDowntown ? 1 : 0;  // whether it is night, as it always starts in a downtown
    info.products = made.newestPack;
    info.value4 = made.type == kMainNeighborhood ? made.newestPack : made.pack;
    info.bytes = kSeasons;
    return lotrecords::writeNeighborhoodInfo(info);
}

std::vector<std::uint8_t> neighborhoodRecord(const std::string& ground) {
    ngbh::Record record;
    record.value1 = record.value2 = kRecordSize;
    record.terrain = ground;
    record.global.version = ngbh::kInventoryVersion;
    record.value3 = 1;
    return ngbh::writeRecord(record);
}

std::vector<std::uint8_t> typeAttributes(const NewNeighborhood& made) {
    lotrecords::KeyedLists lists;
    for (const auto& [type, count] : made.typeAttributes) {
        lists.lists.emplace_back(type, std::vector<std::uint16_t>(count, 0));
    }
    return lotrecords::writeKeyedLists(lists);
}

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

} // namespace

std::string firstFreeNeighborhoodId(const fs::path& neighborhoods) {
    std::set<std::string> taken;
    std::error_code error;
    for (fs::directory_iterator it(neighborhoods, error), end; !error && it != end; it.increment(error)) {
        const auto name = it->path().filename().u8string();
        std::string id(name.begin(), name.end());
        std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        taken.insert(std::move(id));
    }
    for (int n = 1; n <= kMostNeighborhoods; ++n) {
        std::string id = std::format("N{:03}", n);
        if (!taken.contains(id)) {
            return id;
        }
    }
    return {};
}

std::int32_t firstFreeNeighborhoodNumber(const fs::path& neighborhoods) {
    std::set<std::int32_t> used;
    for (const auto& record : content::neighborhoodRecords(neighborhoods)) {
        used.insert(record.id);
    }
    std::int32_t number = 1;
    while (used.contains(number)) {
        ++number;
    }
    return number;
}

std::map<std::uint32_t, std::uint16_t> typeAttributeCounts(const std::vector<fs::path>& packages) {
    std::map<std::uint32_t, std::uint16_t> out;
    for (const fs::path& path : packages) {
        std::ifstream in(path, std::ios::binary);
        const std::vector<std::uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        for (const auto& resource : dbpf::readImage(file).resources) {
            if (resource.key.type != lotrecords::kKeyedListsType) {
                continue;
            }
            if (const auto lists = lotrecords::readKeyedLists(bodyOf(resource))) {
                for (const auto& [type, values] : lists->lists) {
                    out[type] = static_cast<std::uint16_t>(values.size());
                }
            }
        }
    }
    return out;
}

std::vector<std::uint8_t> newNeighborhoodPackage(const NewNeighborhood& made, const CityNeighborhood& land) {
    str::Record names;
    names.entries = {{1, made.name, kNewNameComment}, {1, made.description, kNewNameComment}};

    dbpf::PackageImage image;
    const auto add = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        image.resources.push_back(dbpf::storeResource({type, kGroup, instance, 0}, body));
    };
    add(lotrecords::kNeighborhoodInfoType, 1, infoRecord(made));
    add(ngbh::kType, 1, neighborhoodRecord(land.terrain.type));
    add(nhood::kTerrainType, 0, nhood::writeTerrainRecord(land.terrain));
    add(nhood::kObjectsType, 0, nhood::writeObjectsRecord(land.objects));
    add(lotrecords::kKeyedListsType, 1, typeAttributes(made));
    if (made.type == kMainNeighborhood) {
        add(lotrecords::kShortRecordType, 0, lotrecords::writeShortRecord(1));
        add(lotrecords::kDnaIndexType, 0, lotrecords::writeDnaIndex({}));
        add(famt::kType, 0, famt::write({}));
    }
    add(types::kCatalogString, 1, str::writeRecord(names));
    add(kInstalledPacksType, 1, made.installedPacks);
    image.dataOrder.resize(image.resources.size());
    std::iota(image.dataOrder.begin(), image.dataOrder.end(), std::size_t{0});

    std::vector<std::uint8_t> file = dbpf::writeImage(image);
    dbpf::verifyImage(file, image);
    return file;
}

} // namespace ts2::sim
