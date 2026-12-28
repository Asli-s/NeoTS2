#include "skin_catalogs.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"

#include <chrono>
#include <format>
#include <utility>

namespace app {

bool SkinCatalogs::ready() const {
    const auto read = [](const auto& catalog) { return catalog.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    return valid() && read(babies) && read(outfits) && read(bins);
}

void SkinCatalogs::wait() const {
    babies.wait();
    outfits.wait();
    bins.wait();
}

SkinCatalogs readSkinCatalogs(SharedAssets assets, std::shared_ptr<const std::atomic<bool>> stop) {
    SkinCatalogs out;
    out.babies = std::async(std::launch::async, [assets, stop] { return ts2::scene::readBabyCatalog(assets.get()->skinPackages(), stop.get()); }).share();
    out.outfits = std::async(std::launch::async, [assets, stop] {
        const auto& opened = *assets.get();
        const auto start = std::chrono::steady_clock::now();
        auto catalog = ts2::scene::readOutfitCatalog(opened.skinCatalog(), opened.skinCatalogProducts(), stop.get());
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
        ts2::diag::info(std::format("clothes catalog: {} parts read in {:.1f} s", catalog.parts.size(), took.count()));
        return catalog;
    }).share();
    out.bins = std::async(std::launch::async, [assets, stop] { return ts2::scene::readCatalogBins(assets.get()->catalogBins(), stop.get()); }).share();
    return out;
}

SkinCatalogs KeptSkinCatalogs::latest(const SharedAssets& assets) {
    std::erase_if(outdated_, [](const SkinCatalogs& old) { return old.ready(); });
    // Taken before the reading starts, so a change during it is seen next time.
    if (const auto now = ts2::content::downloadsVersion(); !catalogs_.valid() || version_ != now) {
        if (catalogs_.valid() && !catalogs_.ready()) {
            outdated_.push_back(std::move(catalogs_));
        }
        version_ = now;
        catalogs_ = readSkinCatalogs(assets, stop_);
    }
    return catalogs_;
}

} // namespace app
