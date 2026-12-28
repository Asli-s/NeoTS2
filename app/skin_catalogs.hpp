#pragma once

#include "scene/assets.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/sims.hpp"

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <vector>

namespace app {

struct SkinCatalogs {
    std::shared_future<ts2::scene::BabyCatalog> babies;
    std::shared_future<ts2::scene::OutfitCatalog> outfits;
    std::shared_future<ts2::scene::CatalogBins> bins;

    bool valid() const { return outfits.valid(); }
    bool ready() const;
    void wait() const;
};

using SharedAssets = std::shared_future<std::shared_ptr<ts2::scene::Assets>>;

// `assets` need not be open yet.
SkinCatalogs readSkinCatalogs(SharedAssets assets, std::shared_ptr<const std::atomic<bool>> stop = nullptr);

// Kept from lot to lot, as tens of thousands of downloads take many seconds to read.
class KeptSkinCatalogs {
public:
    KeptSkinCatalogs() = default;
    KeptSkinCatalogs(const KeptSkinCatalogs&) = delete;
    KeptSkinCatalogs& operator=(const KeptSkinCatalogs&) = delete;
    ~KeptSkinCatalogs() { stop(); }

    SkinCatalogs latest(const SharedAssets& assets);
    void stop() { *stop_ = true; }

private:
    std::shared_ptr<std::atomic<bool>> stop_ = std::make_shared<std::atomic<bool>>(false);
    SkinCatalogs catalogs_;
    std::uint64_t version_ = 0;
    // Still being read. Letting go of them would wait for the reading to end.
    std::vector<SkinCatalogs> outdated_;
};

} // namespace app
