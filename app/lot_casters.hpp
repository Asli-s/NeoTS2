// With the neighborhood's sun on (not in the original game): the building heights of a neighborhood's
// lots, kept while a lot is shown, so sun shadows cross from lot to lot.
#pragma once

#include "content/user_props.hpp"
#include "scene/lot_shadow.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace app {

std::optional<std::string> lotFileState(const std::filesystem::path& file);

class LotCasters {
public:
    struct Lot {
        std::uint32_t id = 0;
        std::filesystem::path file;
        ts2::scene::Transform place;               // from its own tiles to the neighborhood
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;      // the ground it covers in the neighborhood
    };
    explicit LotCasters(std::vector<Lot> lots);

    // The heights of the lots within kReach tiles of lot `id`, each placed over that lot's tiles. A lot
    // not kept yet is read from its package here, without its fences. `sun` points toward the sun in the
    // neighborhood's directions. Empty for a lot it doesn't know. Called on any thread.
    std::vector<ts2::scene::lotshadow::Caster> nearLot(std::uint32_t id, const std::array<float, 3>& sun, const ts2::content::PagodaTuning& pagodas);
    // Keeps a lot's heights as its own light worked them out under that sun.
    void keep(std::uint32_t id, const std::array<float, 3>& sun, std::shared_ptr<const ts2::scene::lotshadow::Grid> grid);

    void noteChanged(std::uint32_t id);
    // Nullopt when a package can't be read or its lot was changed while played.
    std::optional<std::string> nearFiles(std::uint32_t id);

    // In tiles: how far from a lot other lots' buildings count, and so how far around it its shadow
    // is worked out.
    static constexpr int kReach = 24;

private:
    std::vector<const Lot*> lotsNear(const Lot& self) const;
    struct Kept {
        std::array<float, 3> sun{};
        std::shared_ptr<const ts2::scene::lotshadow::Grid> grid;
    };
    std::shared_ptr<const ts2::scene::lotshadow::Grid> heightsOf(const Lot& lot, const std::array<float, 3>& sun, const ts2::content::PagodaTuning& pagodas);

    const std::vector<Lot> lots_;
    std::mutex mutex_;
    std::map<std::uint32_t, Kept> kept_;
    std::set<std::uint32_t> changed_;
};

} // namespace app
