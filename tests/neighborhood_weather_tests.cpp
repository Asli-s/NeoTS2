#include "test_support.hpp"

#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/str.hpp"
#include "formats/weather.hpp"
#include "sim/hood_save.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/witch_lots.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using ts2::weather::Weather;
using Values = std::array<std::int32_t, Weather::kValueCount>;

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr ts2::dbpf::ResourceKey kHoodKey{0xB21BE28B, kLocalGroup, 1, 1}, kLotKey{0xB21BE28B, kLocalGroup, 1, 2};
constexpr Values kWinterDay{3, 1, 5, 2, 1, 3, 2, 1, -4, 1, 2};

void putNumber(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::vector<std::uint8_t> gameRecord(std::string_view name, const Values& values) {
    std::vector<std::uint8_t> bytes;
    putNumber(bytes, 3);
    putNumber(bytes, static_cast<std::uint32_t>(name.size()));
    bytes.insert(bytes.end(), name.begin(), name.end());
    for (const std::int32_t value : values) {
        putNumber(bytes, static_cast<std::uint32_t>(value));
    }
    return bytes;
}

std::vector<std::uint8_t> olderRecord(std::uint32_t version, const Values& values) {
    std::vector<std::uint8_t> bytes;
    putNumber(bytes, version);
    for (std::size_t i = 0; i < values.size() - (version < 2 ? 1u : 0u); ++i) {
        putNumber(bytes, static_cast<std::uint32_t>(values[i]));
    }
    return bytes;
}

void put(ts2::dbpf::PackageImage& image, const ts2::dbpf::ResourceKey& key, const std::vector<std::uint8_t>& body) {
    image.resources.push_back(ts2::dbpf::storeResource(key, body));
    image.dataOrder.push_back(image.resources.size() - 1);
}

ts2::dbpf::PackageImage namedNeighborhood() {
    ts2::dbpf::PackageImage image;
    ts2::str::Record texts;
    texts.entries = {{1, "Veronaville", ""}, {1, "Two feuding families", ""}, {5, "Belladonna", ""}};
    put(image, {ts2::types::kCatalogString, kLocalGroup, 1, 0}, ts2::str::writeRecord(texts));
    put(image, {0x12345678, kLocalGroup, 1, 0}, std::vector<std::uint8_t>(400, 7));
    put(image, {0x12345678, kLocalGroup, 2, 0}, {1, 2, 3});
    return image;
}

const ts2::dbpf::StoredResource* find(const ts2::dbpf::PackageImage& image, const ts2::dbpf::ResourceKey& key) {
    for (const auto& resource : image.resources) {
        if (resource.key == key) {
            return &resource;
        }
    }
    return nullptr;
}

std::vector<std::uint8_t> bodyAt(const ts2::dbpf::PackageImage& image, const ts2::dbpf::ResourceKey& key) {
    const auto* resource = find(image, key);
    return resource != nullptr ? ts2::sim::hoodsave::bodyOf(*resource) : std::vector<std::uint8_t>{};
}

bool same(const ts2::dbpf::StoredResource& a, const ts2::dbpf::StoredResource& b) {
    return a.key == b.key && a.bytes == b.bytes && a.compressed == b.compressed && a.uncompressedSize == b.uncompressedSize;
}

bool keeps(const ts2::dbpf::PackageImage& after, const ts2::dbpf::PackageImage& before) {
    return after.resources.size() >= before.resources.size() &&
           std::equal(before.resources.begin(), before.resources.end(), after.resources.begin(), same) &&
           std::equal(before.dataOrder.begin(), before.dataOrder.end(), after.dataOrder.begin());
}

void playLot(ts2::sim::World& world, std::int32_t lot) {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotOwners = {{1, 5}};
    world.setNeighborhood(hood);
    world.setLotNumber(lot);
    world.weather().values = kWinterDay;
}

ts2::sim::HoodSaveCounts save(ts2::dbpf::PackageImage& image, const ts2::sim::World& world,
                              ts2::sim::HoodPart part = ts2::sim::HoodPart::All) {
    return ts2::sim::fillNeighborhoodPackage(image, {}, 1, world, {}, std::nullopt, part);
}

void aShippedWeatherRecordIsWrittenBackTheSame() {
    const auto shipped = gameRecord("WeatherInfo for neighborhood Tsamland", {1, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0});
    CHECK(shipped.size() == 89 && ts2::weather::write(ts2::weather::parse(shipped)) == shipped);
}

void aHomeGivesItsNeighborhoodAWeatherRecord() {
    ts2::sim::World world;
    playLot(world, 1);
    const ts2::dbpf::PackageImage before = namedNeighborhood();
    ts2::dbpf::PackageImage image = before;
    CHECK(save(image, world).weather);
    CHECK(image.resources.size() == before.resources.size() + 1 && image.dataOrder.size() == image.resources.size());
    CHECK(keeps(image, before) && image.dataOrder.back() == image.resources.size() - 1);
    const auto expected = gameRecord("WeatherInfo for neighborhood Veronaville", kWinterDay);
    CHECK(image.resources.back().key == kHoodKey && bodyAt(image, kHoodKey) == expected);

    const auto file = ts2::dbpf::writeImage(image);
    ts2::dbpf::verifyImage(file, image);
    const ts2::dbpf::PackageImage read = ts2::dbpf::readImage(file);
    CHECK(read.resources.size() == image.resources.size() && keeps(read, before) && bodyAt(read, kHoodKey) == expected);

    ts2::dbpf::PackageImage again = image;
    CHECK(!save(again, world).weather && again.resources.size() == image.resources.size() && keeps(again, image));
}

void aNewWeatherRecordHasTheShownName() {
    ts2::sim::World world;
    playLot(world, 1);
    const std::uint8_t language = ts2::str::textLanguage();
    ts2::str::setTextLanguage(5);
    ts2::dbpf::PackageImage italian = namedNeighborhood();
    save(italian, world);
    ts2::str::setTextLanguage(7);
    ts2::dbpf::PackageImage untranslated = namedNeighborhood();
    save(untranslated, world);
    ts2::str::setTextLanguage(language);
    CHECK(bodyAt(italian, kHoodKey) == gameRecord("WeatherInfo for neighborhood Belladonna", kWinterDay));
    CHECK(bodyAt(untranslated, kHoodKey) == gameRecord("WeatherInfo for neighborhood Veronaville", kWinterDay));

    ts2::dbpf::PackageImage broken;
    put(broken, {ts2::types::kCatalogString, kLocalGroup, 1, 0}, {1, 2, 3});
    CHECK(save(broken, world).weather);
    CHECK(bodyAt(broken, kHoodKey) == gameRecord("WeatherInfo for neighborhood ", kWinterDay));
}

void aWeatherRecordKeepsItsName() {
    ts2::sim::World world;
    playLot(world, 1);
    ts2::dbpf::PackageImage image = namedNeighborhood();
    put(image, kHoodKey, gameRecord("WeatherInfo for neighborhood Old Name", {1, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0}));
    const ts2::dbpf::PackageImage before = image;
    CHECK(save(image, world).weather && image.resources.size() == before.resources.size());
    CHECK(bodyAt(image, kHoodKey) == gameRecord("WeatherInfo for neighborhood Old Name", kWinterDay));
    image.resources.back() = before.resources.back();
    CHECK(keeps(image, before));
}

void olderAndBrokenWeatherRecordsAreReplaced() {
    ts2::sim::World world;
    playLot(world, 1);
    for (const std::uint32_t version : {1u, 2u}) {
        for (const Values& held : {Values{1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0}, kWinterDay}) {
            ts2::dbpf::PackageImage image = namedNeighborhood();
            put(image, kHoodKey, olderRecord(version, held));
            CHECK(save(image, world).weather && image.resources.size() == 4);
            CHECK(bodyAt(image, kHoodKey) == gameRecord("WeatherInfo", kWinterDay));
        }
    }
    const std::vector<std::vector<std::uint8_t>> broken{{}, {3, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 1}, {2, 0, 0, 0, 1}};
    for (const auto& bytes : broken) {
        ts2::dbpf::PackageImage image = namedNeighborhood();
        put(image, kHoodKey, bytes);
        CHECK(save(image, world).weather && image.resources.size() == 4);
        CHECK(bodyAt(image, kHoodKey) == gameRecord("WeatherInfo for neighborhood Veronaville", kWinterDay));
    }
    ts2::dbpf::PackageImage damaged = namedNeighborhood();
    put(damaged, kHoodKey, {9, 0, 0, 0, 1, 2, 3, 4, 5, 6});
    damaged.resources.back().compressed = true;
    CHECK(save(damaged, world).weather && damaged.resources.size() == 4);
    CHECK(bodyAt(damaged, kHoodKey) == gameRecord("WeatherInfo for neighborhood Veronaville", kWinterDay));
}

void otherWeatherRecordsStay() {
    ts2::sim::World world;
    playLot(world, 1);
    ts2::dbpf::PackageImage image = namedNeighborhood();
    for (const std::uint32_t instance : {2u, 3u, 0x2Au}) {
        put(image, {0xB21BE28B, kLocalGroup, instance, 0}, olderRecord(2, {2, 1, 5, 0, 0, 0, 0, 0, 0, 0, 0}));
    }
    put(image, {0xB21BE28B, kLocalGroup, 1, 0}, olderRecord(1, {2, 1, 5, 0, 0, 0, 0, 0, 0, 0, 0}));
    const ts2::dbpf::PackageImage before = image;
    CHECK(save(image, world).weather && image.resources.size() == before.resources.size() + 1 && keeps(image, before));
    CHECK(!bodyAt(image, kHoodKey).empty());
}

void onlyAHomeChangesTheNeighborhoodsWeather() {
    ts2::sim::World world;
    playLot(world, 2);
    const ts2::dbpf::PackageImage before = namedNeighborhood();
    ts2::dbpf::PackageImage image = before;
    CHECK(!save(image, world).weather && image.resources.size() == before.resources.size() && keeps(image, before));

    playLot(world, 1);
    CHECK(!save(image, world, ts2::sim::HoodPart::Sims).weather && image.resources.size() == before.resources.size());
    CHECK(save(image, world, ts2::sim::HoodPart::Place).weather && image.resources.size() == before.resources.size() + 1);
}

void writeFile(const fs::path& path, const ts2::dbpf::PackageImage& image) {
    const auto bytes = ts2::dbpf::writeImage(image);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void weatherIsReadFromItsOwnRecord() {
    const fs::path folder = fs::temp_directory_path() / ("neots2-weather-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(folder);
    const auto leftover = olderRecord(2, {2, 3, 5, 0, 0, 0, 0, 0, 77, 0, 0});
    const ts2::dbpf::ResourceKey leftoverKey{0xB21BE28B, kLocalGroup, 2, 0};
    ts2::dbpf::PackageImage hood, lot, others;
    put(others, leftoverKey, leftover);
    for (auto* image : {&hood, &lot}) {
        put(*image, leftoverKey, leftover);
        put(*image, image == &hood ? kHoodKey : kLotKey, gameRecord("WeatherInfo", kWinterDay));
        put(*image, {0xB21BE28B, kLocalGroup, 3, 0}, leftover);
    }
    writeFile(folder / "hood.package", hood);
    writeFile(folder / "lot.package", lot);
    writeFile(folder / "others.package", others);

    const auto read = ts2::content::neighborhoodWeather(folder / "hood.package");
    CHECK(read && read->values == kWinterDay);
    CHECK(!ts2::content::neighborhoodWeather(folder / "others.package") && !ts2::content::neighborhoodWeather(folder / "lot.package"));

    Values expected = kWinterDay;
    expected[Weather::kSeason] = 2;
    CHECK(ts2::content::lotWeather(folder / "lot.package", {1, 2, 3, 0}, true).values == expected);
    CHECK(ts2::content::lotWeather(folder / "others.package", {1, 2, 3, 0}, true).values[Weather::kTemperature] == 0);
    std::error_code error;
    fs::remove_all(folder, error);
}

struct MagicalWorld {
    static constexpr std::uint32_t kPacks = 0x10080;
    static constexpr Values kBefore{1, 3, 5, 1, 1, 1, 1, 1, 20, 0, 1};
    static constexpr std::array<std::int32_t, 4> kSeasons{1, 2, 3, 0};

    std::shared_ptr<ts2::sim::SavedNeighborhood> hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    std::int32_t flags = 4;

    explicit MagicalWorld(std::string lotName) {
        hood->id = 2;
        hood->lotTypes[40] = 10;
        hood->lotNames[40] = std::move(lotName);
        hood->lotNeighborhoods = {{40, 8}};
    }

    bool visit(ts2::sim::World& world, std::uint32_t packs = kPacks) const {
        std::map<std::int32_t, ts2::nhoodid::NeighborhoodId> all;
        all[2].id = 2;
        all[8].id = 8;
        all[8].flags = flags;
        hood->allNeighborhoods = std::make_shared<const std::map<std::int32_t, ts2::nhoodid::NeighborhoodId>>(std::move(all));
        world.setNeighborhood(hood);
        world.setLotNumber(40);
        world.setWitchLotNames([] { return std::array<std::string, 2>{"Fortress", "Palace"}; });
        world.weather().values = kBefore;
        return ts2::sim::setWitchLotWeather(world, packs);
    }
    bool staysAsItIs(std::uint32_t packs = kPacks) const {
        ts2::sim::World world;
        return !visit(world, packs) && world.weather().values == kBefore && world.neighborhoodById(8)->seasons == kSeasons;
    }
};

void theWitchLotsHaveTheirOwnWeather() {
    for (const auto& [name, expected] : {std::pair<std::string, Values>{"Fortress", {2, 3, 5, 1, 2, 3, 2, 2, 20, 1, 1}},
                                        std::pair<std::string, Values>{"Palace", {0, 3, 5, 1, 0, 0, 0, 0, 20, 0, 1}}}) {
        const MagicalWorld magical(name);
        ts2::sim::World world;
        CHECK(magical.visit(world) && world.weather().values == expected);
        const std::int32_t season = expected[Weather::kSeason];
        CHECK((world.neighborhoodById(8)->seasons == std::array<std::int32_t, 4>{season, season, season, season}));
        CHECK(world.neighborhoodById(2)->seasons == MagicalWorld::kSeasons);
        CHECK(magical.hood->allNeighborhoods->at(8).seasons == MagicalWorld::kSeasons);
    }
}

void otherLotsKeepTheirWeather() {
    for (const char* name : {"fortress", "PALACE", "Fortress ", "Fort", "My Lot", ""}) {
        CHECK(MagicalWorld(name).staysAsItIs());
    }
    const MagicalWorld fortress("Fortress");
    CHECK(fortress.staysAsItIs(0) && fortress.staysAsItIs(0x80) && fortress.staysAsItIs(0x10000));
    MagicalWorld ordinary("Fortress");
    ordinary.flags = 8;
    CHECK(ordinary.staysAsItIs());
    MagicalWorld community("Fortress");
    community.hood->lotTypes[40] = 1;
    CHECK(community.staysAsItIs());
}

void anUnknownNeighborhoodTakesNoSeasons() {
    ts2::sim::World world;
    world.setNeighborhoodSeasons(8, {2, 2, 2, 2});
    CHECK(!ts2::sim::setWitchLotWeather(world, MagicalWorld::kPacks));
    MagicalWorld("My Lot").visit(world);
    world.setNeighborhoodSeasons(9, {2, 2, 2, 2});
    CHECK(world.neighborhoodById(9) == nullptr && world.neighborhoodById(8)->seasons == MagicalWorld::kSeasons);
}

} // namespace

std::vector<Test> neighborhoodWeatherTests() {
    return {{"a shipped weather record is written back the same", aShippedWeatherRecordIsWrittenBackTheSame},
            {"a home gives its neighborhood a weather record", aHomeGivesItsNeighborhoodAWeatherRecord},
            {"a new weather record has the neighborhood's shown name", aNewWeatherRecordHasTheShownName},
            {"a weather record keeps its name", aWeatherRecordKeepsItsName},
            {"older and broken weather records are replaced", olderAndBrokenWeatherRecordsAreReplaced},
            {"other weather records stay", otherWeatherRecordsStay},
            {"only a home changes the neighborhood's weather", onlyAHomeChangesTheNeighborhoodsWeather},
            {"weather is read from its own record", weatherIsReadFromItsOwnRecord},
            {"the witch lots have their own weather", theWitchLotsHaveTheirOwnWeather},
            {"other lots keep their weather", otherLotsKeepTheirWeather},
            {"an unknown neighborhood takes no seasons", anUnknownNeighborhoodTakesNoSeasons}};
}
