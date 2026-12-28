#include "house_light_key.hpp"

#include "content/downloads.hpp"
#include "content/install.hpp"
#include "content/lighting_state.hpp"
#include "diag/log.hpp"
#include "lot_casters.hpp"
#include "neots2_version.hpp"
#include "paths/any_case.hpp"
#include "scene/lit_ground.hpp"
#include "scene/model_detail.hpp"
#include "scene/object_lights.hpp"

#include <format>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <system_error>

namespace app {

namespace {

namespace fs = std::filesystem;

std::string installFiles(const fs::path& install) {
    std::string out;
    std::set<fs::path> folders;
    const auto add = [&](const fs::path& file) {
        std::error_code error;
        const auto size = fs::file_size(file, error);
        const auto time = fs::last_write_time(file, error);
        if (!error) {
            out += std::format("{} {} {}\n", ts2::diag::utf8(file.filename()), size, time.time_since_epoch().count());
        }
    };
    for (const auto& product : ts2::content::findProducts(install)) {
        for (const auto& objects : product.objectPackages) {
            add(objects);
            folders.insert(ts2::paths::anyCase(objects.parent_path().parent_path() / "Lights"));
        }
        for (const auto& added : product.addedPackages) {
            add(added);
        }
    }
    for (const fs::path& folder : folders) {
        std::error_code error;
        std::set<fs::path> files;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            files.insert(it->path());
        }
        for (const fs::path& file : files) {
            add(file);
        }
    }
    return out;
}

const std::string& keptInstallFiles(const fs::path& install) {
    static std::mutex lock;
    static std::map<fs::path, std::string> kept;
    const std::lock_guard held(lock);
    const auto [it, added] = kept.try_emplace(install);
    if (added) {
        it->second = installFiles(install);
    }
    return it->second;
}

std::string numbers(std::span<const float> values) {
    std::string out;
    for (const float value : values) {
        out += std::format("{} ", value);
    }
    return out;
}

} // namespace

std::string houseLightKey(const fs::path& install, const fs::path& lotPackage, const LotStanding& standing, const std::string& state,
                          const ts2::scene::SeasonLook& season, bool poolStylePonds, std::optional<std::uint8_t> beachSide, const std::array<float, 4>& own,
                          const std::vector<std::array<float, 4>>& taken) {
    const auto lot = lotFileState(lotPackage);
    const auto near = standing.casters && neighborhoodSun() ? standing.casters->nearFiles(standing.id) : std::optional<std::string>("");
    if (!lot || !near) {
        return {};
    }
    const auto detail = ts2::scene::modelDetail();
    std::string out = std::format("{}\n{}\n{} {} {} {}\n", NEOTS2_VERSION, *lot, state, ts2::scene::seasonNumber(season), poolStylePonds, beachSide ? int{*beachSide} : -1);
    out += std::format("{} {} {} {} {} {} {} {}\n", lotLightOptionsText(), neighborhoodSun(), ts2::scene::objectlights::lightsByType(), ts2::content::realisticNights(),
                       ts2::scene::litground::on(), detail.level, detail.firstJointOnly, ts2::content::customContentAllowed());
    out += numbers(standing.place.m) + "\n" + numbers(own) + "\n";
    for (const auto& box : taken) {
        out += numbers(box) + "\n";
    }
    return out + *near + std::format("downloads {:016x}\n", ts2::content::downloadsStamp()) + keptInstallFiles(install);
}

} // namespace app
