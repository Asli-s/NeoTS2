#include "make_neighborhood.hpp"

#include "first_load.hpp"

#include "content/install.hpp"
#include "content/nhood_catalog.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/city_file.hpp"
#include "paths/names.hpp"
#include "paths/save_folders.hpp"
#include "scene/builder.hpp"
#include "sim/decoration_place.hpp"
#include "sim/new_neighborhood.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>

namespace app {

namespace fs = std::filesystem;

namespace {

using Result = MadeNeighborhood::Result;

// Far more than any small city's file, so a wrong file isn't read whole.
constexpr std::uintmax_t kMostCityBytes = 64u << 20;
// The folders of every neighborhood. A save writes only into folders that are there.
constexpr const char* kFolders[] = {"Characters", "Lots", "Storytelling", "Thumbnails"};

std::vector<std::uint8_t> readFile(const fs::path& path, std::uintmax_t most) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error || size > most) {
        return {};
    }
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Result resultOf(ts2::city::Problem problem) {
    return problem == ts2::city::Problem::NotSmall ? Result::NotSmall : Result::Unreadable;
}

// The ground models cover, worked out once for each catalog entry.
class Footprints {
public:
    Footprints(ts2::scene::Assets& assets, const std::map<std::uint32_t, ts2::content::NeighborhoodObjectType>& types)
        : builder_(assets), types_(types) {}

    std::array<float, 4> of(std::uint32_t type, const std::array<float, 3>& position, float angle) {
        auto found = extents_.find(type);
        if (found == extents_.end()) {
            found = extents_.emplace(type, measure(type)).first;
        }
        return ts2::sim::decorationBounds(found->second, position, angle);
    }

private:
    std::array<float, 4> measure(std::uint32_t type) {
        const auto entry = types_.find(type);
        const int mesh = entry == types_.end() ? -1 : builder_.model(entry->second.model, {});
        std::array<float, 4> e{FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX};
        if (mesh >= 0) {
            for (const auto& p : builder_.scene().meshes.at(static_cast<std::size_t>(mesh)).primitives) {
                for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
                    e = {std::min(e[0], p.positions[i]), std::min(e[1], p.positions[i + 1]), std::max(e[2], p.positions[i]),
                         std::max(e[3], p.positions[i + 1])};
                }
            }
        }
        return e[0] <= e[2] ? e : std::array<float, 4>{};
    }

    ts2::scene::SceneBuilder builder_;
    const std::map<std::uint32_t, ts2::content::NeighborhoodObjectType>& types_;
    std::map<std::uint32_t, std::array<float, 4>> extents_;
};

} // namespace

Result checkCityFile(const fs::path& city) {
    const auto problem = ts2::city::checkCity(readFile(city, kMostCityBytes));
    return problem ? resultOf(*problem) : Result::Made;
}

CityLand cityLand(const std::vector<ts2::content::Product>& products, const NeighborhoodOrder& order, ts2::scene::Assets& assets, std::uint32_t seed) {
    const auto read = ts2::city::readCity(readFile(order.city, kMostCityBytes));
    if (const auto* problem = std::get_if<ts2::city::Problem>(&read)) {
        return {resultOf(*problem), {}};
    }
    const auto types = ts2::content::neighborhoodObjectTypes(products);
    std::vector<std::uint32_t> flora;
    for (const auto& [guid, type] : types) {
        if (type.sort == "flora") {
            flora.push_back(guid);
        }
    }
    if (flora.empty()) {
        throw std::runtime_error("the catalog has no plants");
    }
    std::mt19937 random(seed != 0 ? seed : std::random_device{}());
    Footprints footprints(assets, types);
    ts2::sim::CityImport how;
    how.terrainType = ts2::sim::kNewNeighborhoodGrounds.at(order.ground);
    how.treeSeed = random();
    // The game draws each tree's kind anew, seeded by the clock's second, so all the trees it makes
    // within one second are of the same kind.
    std::optional<std::chrono::sys_seconds> drawnAt;
    std::uint32_t kind = 0;
    how.plant = [&] {
        const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        if (drawnAt != now) {
            drawnAt = now;
            kind = flora[random() % flora.size()];
        }
        return kind;
    };
    how.bounds = [&](std::uint32_t type, const std::array<float, 3>& position, float angle) { return footprints.of(type, position, angle); };
    return {Result::Made, ts2::sim::importCity(std::get<ts2::city::City>(read), how)};
}

std::vector<std::uint8_t> orderPicture(const NeighborhoodOrder& order, const std::vector<std::uint8_t>& otherwise) {
    constexpr std::uintmax_t kMostPictureBytes = 16u << 20;
    auto picture = order.picture.empty() ? otherwise : readFile(order.picture, kMostPictureBytes);
    return picture.empty() ? otherwise : picture;
}

MadeNeighborhood makeNeighborhood(const fs::path& install, const NeighborhoodOrder& order, const ts2::paths::SaveFolderLock* lock,
                                  ts2::scene::Assets& assets, const std::vector<std::string>& packTitles,
                                  const std::vector<std::uint8_t>& pictureOtherwise, std::uint32_t seed) {
    try {
        if (lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        ts2::diag::Timer timer("neighborhood: Create Custom Neighborhood");
        const auto products = ts2::content::inGameOrder(ts2::content::findProducts(install));
        const auto [result, land] = cityLand(products, order, assets, seed);
        if (result != Result::Made) {
            return {result, {}};
        }
        const fs::path neighborhoods = lock->folder() / "Neighborhoods";
        ts2::sim::NewNeighborhood made;
        made.id = ts2::sim::firstFreeNeighborhoodId(neighborhoods);
        if (made.id.empty()) {
            throw std::runtime_error("the save folder has no room for another neighborhood");
        }
        made.number = ts2::sim::firstFreeNeighborhoodNumber(neighborhoods);
        made.name = order.name;
        made.description = order.description;
        const std::uint32_t mask = ts2::content::installedPacksMask(products);
        made.newestPack = mask == 0 ? 0 : 31u - static_cast<std::uint32_t>(std::countl_zero(mask));
        made.typeAttributes = ts2::sim::typeAttributeCounts(templatePackages(products));
        made.installedPacks = installedPacksRecordOf(install, packTitles);
        if (made.installedPacks.empty()) {
            throw std::runtime_error("the newest pack's title or version can't be read");
        }

        const fs::path folder = neighborhoods / made.id;
        const auto package = ts2::sim::newNeighborhoodPackage(made, land);
        try {
            fs::create_directory(folder);
            for (const char* inside : kFolders) {
                fs::create_directory(folder / inside);
            }
            ts2::content::SaveWriter writer(*lock);
            writer.add(folder / (made.id + "_Neighborhood.package"), package, ts2::content::SaveTarget::Create);
            writer.commit();
        } catch (...) {
            // Each goes only while it is empty.
            std::error_code error;
            for (const char* inside : kFolders) {
                fs::remove(folder / inside, error);
            }
            fs::remove(folder, error);
            throw;
        }

        const auto picture = orderPicture(order, pictureOtherwise);
        std::ofstream out(folder / (made.id + "_Neighborhood.png"), std::ios::binary);
        out.write(reinterpret_cast<const char*>(picture.data()), static_cast<std::streamsize>(picture.size()));
        if (!out) {
            ts2::diag::warning("the new neighborhood's picture could not be written");
        }
        ts2::diag::info(std::format("Create Custom Neighborhood: made {} from {} ({} road tiles, {} bridges, {} trees)", made.id,
                                    ts2::paths::utf8Text(order.city.filename()), land.objects.roads.size(), land.objects.bridges.size(),
                                    land.objects.flora.size()));
        return {Result::Made, folder};
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood could not be made: ") + ex.what());
        return {};
    }
}

} // namespace app
