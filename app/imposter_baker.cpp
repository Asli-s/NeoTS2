#include "imposter_baker.hpp"

#include "lot_light.hpp"

#include "content/lot.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/imposters.hpp"
#include "scene/lot_parts.hpp"
#include "scene/terrain_water.hpp"
#include "scene/lot_scene.hpp"
#include "scene/view.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>

namespace app {

namespace {

using namespace ts2;

template <typename T>
bool ready(const std::future<T>& job) {
    return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

render::Camera cameraOf(const scene::ImposterShot& shot) {
    render::Camera camera;
    camera.eye = {shot.eye[0], shot.eye[1], shot.eye[2]};
    camera.target = {shot.target[0], shot.target[1], shot.target[2]};
    camera.up = {shot.up[0], shot.up[1], shot.up[2]};
    camera.orthographic = shot.orthographic;
    camera.nearPlane = shot.nearPlane;
    camera.farPlane = shot.farPlane;
    return camera;
}

// The lot's tiles with water over any corner, as ponds drawn like pools take them, by tile x then y
// in a square of `side` tiles. Empty when the lot has no water.
std::vector<std::uint8_t> wetTiles(const content::Lot& lot, int& side) {
    side = 0;
    const auto water = lot.flatGrids.find(content::kWaterHeightGridInstance);
    // A lot is at most 64 tiles a side. A larger water grid in a broken file is left out.
    constexpr std::uint32_t kMostCorners = 65;
    if (water == lot.flatGrids.end() || water->second.width > kMostCorners || water->second.height > kMostCorners) {
        return {};
    }
    const scene::Heights heights(lot);
    const int level = content::groundGridLevel(lot);
    side = static_cast<int>(kMostCorners);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
    bool any = false;
    for (int y = 0; y + 1 < static_cast<int>(water->second.height); ++y) {
        for (int x = 0; x + 1 < static_cast<int>(water->second.width); ++x) {
            for (const auto& [dx, dy] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{1, 1}, std::pair{0, 1}}) {
                const auto w = scene::terrainwater::cornerHeight(water->second, x + dx, y + dy);
                if (w && heights.corner(level, static_cast<float>(x + dx), static_cast<float>(y + dy)) < *w) {
                    out[static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] = 1;
                    any = true;
                }
            }
        }
    }
    if (!any) {
        side = 0;
        out.clear();
    }
    return out;
}

} // namespace

ImposterBaker::ImposterBaker(std::filesystem::path install, render::IRenderer& renderer, scene::ImposterFolders folders, std::vector<Lot> lots,
                             float zOffset, bool high, bool poolStylePonds, const scene::SeasonLook& season)
    : install_(std::move(install)), renderer_(renderer), folders_(std::move(folders)), zOffset_(zOffset), high_(high), poolStylePonds_(poolStylePonds), season_(season) {
    if (renderer_.capabilities().threadedPrepare || !high_) {
        waiting_.assign(std::make_move_iterator(lots.begin()), std::make_move_iterator(lots.end()));
    }
}

ImposterBaker::~ImposterBaker() {
    // The worker's results hold GPU objects and the worker uses the assets: wait for both.
    if (building_.valid()) {
        building_.wait();
    }
    if (finishing_.valid()) {
        finishing_.wait();
    }
}

bool ImposterBaker::done() const {
    return waiting_.empty() && !building_.valid() && !drawing_ && !finishing_.valid();
}

std::optional<ImposterBaker::Baked> ImposterBaker::placed(const Lot& lot, const scene::DrawnImposter* drawn) {
    std::vector<std::string> warnings;
    Baked baked{lot.lot.id, {}};
    baked.top = lot.lot.elevation;
    std::vector<scene::ImposterObject> objects;
    if (!scene::addImposter(baked.imposter, lot.file, lot.lot, zOffset_, warnings, &baked.top, drawn, &objects)) {
        return std::nullopt;
    }
    if (lot.redraw) {
        if (!assets_) {
            assets_ = std::make_unique<scene::Assets>(install_);
        }
        scene::SceneBuilder builder(*assets_);
        builder.setSeason(season_);
        baked.topWithObjects = std::max(baked.top, scene::placeImposterObjects(builder, objects, lot.lot.id).value_or(baked.top));
        baked.objects = std::move(builder.scene());
    }
    return baked;
}

std::unique_ptr<ImposterBaker::Job> ImposterBaker::build(const Lot& lot) {
    auto job = std::make_unique<Job>(high_ ? scene::kHighImposterSide : scene::kImposterSide);
    job->lot = lot;
    const auto key = scene::imposterCacheKey(lot.file, season_);
    if (!key) {
        return nullptr;
    }
    job->key = *key;
    std::vector<std::string> warnings;
    if (!high_ && !lot.redraw) {
        job->cached = placed(lot, nullptr);
        return job->cached ? std::move(job) : nullptr;
    }
    // Pictures already kept for the lot as it is now are used as they are.
    if (const auto kept = scene::readImposterCache(scene::imposterCacheFile(folder(), lot.file), *key); kept && kept->layout.has_value() == lot.redraw) {
        job->cached = placed(lot, &*kept);
        return job->cached ? std::move(job) : nullptr;
    }
    std::optional<scene::LotImposter> imposter;
    if (!lot.redraw) {
        dbpf::Package package{lot.file};
        imposter = scene::readImposter(package, warnings);
        if (!imposter) {
            return nullptr;
        }
    }
    if (!assets_) {
        assets_ = std::make_unique<scene::Assets>(install_);
    }
    // Lit as the game lights a lot it draws an imposter from, walls up and every storey shown.
    scene::SceneBuilder builder(*assets_);
    // Pictures at the game's own size show the ponds as the game's do.
    const bool poolStylePonds = high_ && poolStylePonds_;
    builder.setPoolStylePonds(poolStylePonds);
    builder.setSeason(season_);
    auto saved = content::loadLot(lot.file);
    scene::useFallbackTypes(saved, *assets_);
    scene::addLot(builder, saved, lot.file);
    lightLot(*assets_, builder.scene(), saved, lot.file, kImposterLighting, false);
    scene::Scene& lotScene = builder.scene();
    if (lot.redraw) {
        job->plan = scene::planImposter(*assets_, saved, lotScene, lot.lot.roadSides);
    }
    if (poolStylePonds) {
        job->wet = wetTiles(saved, job->wetSide);
        if (job->wetSide > 0) {
            scene::keepImposterCanvas(lotScene, [&job = *job](int x, int y) { return job.isWet(x, y); });
        }
    }
    scene::prepareImposterScene(lotScene);
    scene::View view;
    view.level = scene::everyLevel(lotScene);
    view.walls = scene::WallView::Up;
    const auto visible = scene::visibleInstances(lotScene, view);
    job->pools = visible;
    for (int layer = 0; layer < 4; ++layer) {
        auto& shown = job->layers[layer];
        shown.resize(lotScene.instances.size());
        for (std::size_t i = 0; i < shown.size(); ++i) {
            const bool inLayer = scene::inImposterLayer(lotScene.instances[i], static_cast<scene::ImposterShot::Layer>(layer), lotScene.groundLevel);
            shown[i] = i < visible.size() && inLayer ? visible[i] : std::uint8_t{0};
        }
    }
    for (const auto& instance : lotScene.instances) {
        if (instance.part == scene::Part::Other && instance.lightMapMultiply && instance.lightMap >= 0 &&
            static_cast<std::size_t>(instance.lightMap) < lotScene.images.size()) {
            job->groundLightMap = lotScene.images[static_cast<std::size_t>(instance.lightMap)];
            break;
        }
    }
    job->lotWidth = static_cast<int>(lotScene.lotSize[0]);
    job->lotDepth = static_cast<int>(lotScene.lotSize[1]);
    if (job->plan) {
        job->cutting = true;
        job->shots = scene::imposterCutShots(job->plan->cuts);
        for (const float height : job->plan->cuts) {
            job->cuts.push_back({height, {}});
        }
    } else {
        job->shots = scene::imposterShots(*imposter, scene::imposterSliceHeights(*imposter));
    }
    job->gpu = renderer_.prepare(lotScene);
    return job;
}

ImposterBaker::Baked ImposterBaker::finish(std::unique_ptr<Job> job) {
    // Without a ground light map the bake has no terrain light map, as the game's drops it when the
    // lot's floor light map is missing.
    const scene::Image* groundLightMap = job->groundLightMap.width ? &job->groundLightMap : nullptr;
    if (job->wetSide > 0) {
        job->pages.makeTerrainOpaque([&job = *job](int x, int y) { return job.isWet(x, y); });
    }
    scene::DrawnImposter drawn;
    drawn.pictures = scene::compressedImposterPictures(job->pages.finish(groundLightMap, job->lotWidth, job->lotDepth));
    if (job->plan) {
        drawn.layout = std::move(job->plan->imposter);
        drawn.objects = std::move(job->plan->objects);
    }
    if (!scene::writeImposterCache(scene::imposterCacheFile(folder(), job->lot.file), job->key, drawn)) {
        diag::warnOnce("lot imposters: pictures could not be kept in " + diag::utf8(folder()));
    }
    auto baked = placed(job->lot, &drawn).value_or(Baked{job->lot.lot.id, {}});
    if (renderer_.capabilities().threadedPrepare) {
        baked.textures = renderer_.prepareImposterTextures(baked.imposter.imposterTextures);
    }
    return baked;
}

void ImposterBaker::takeFinished(std::vector<Baked>& out) {
    if (ready(finishing_)) {
        try {
            out.push_back(finishing_.get());
        } catch (const std::exception& ex) {
            diag::warning(std::string("lot imposters: a lot's pictures could not be finished: ") + ex.what());
        }
    }
}

void ImposterBaker::takeBuilt(std::vector<Baked>& out) {
    if (drawing_ || !ready(building_)) {
        return;
    }
    try {
        if (auto job = building_.get()) {
            if (job->cached) {
                out.push_back(std::move(*job->cached));
            } else {
                drawing_ = std::move(job);
            }
        }
    } catch (const std::exception& ex) {
        diag::warning(std::string("lot imposters: a lot could not be built: ") + ex.what());
    }
}

// The shots the GPU has drawn go into the pages on another thread, once it is done with the ones
// before, so that the drawing thread never waits for it.
void ImposterBaker::putDrawnShots(Job& job) {
    if (job.putting.valid() && !ready(job.putting)) {
        return;
    }
    // Reading a picture back copies it, so a step takes about a terrain's worth at most.
    constexpr std::size_t kMostPixelsTaken = std::size_t{1} << 22;
    std::size_t taken = 0;
    std::vector<std::size_t> drawn;
    std::vector<scene::Image> pictures;
    while (!job.pictures.empty() && (drawn.empty() || taken < kMostPixelsTaken)) {
        auto picture = renderer_.takePreparedImages(*job.pictures.front().pictures);
        if (!picture) {
            break;
        }
        drawn.push_back(job.pictures.front().shot);
        pictures.push_back(picture->empty() ? scene::Image{} : std::move(picture->front()));
        taken += std::size_t{pictures.back().width} * pictures.back().height;
        job.pictures.pop_front();
    }
    if (drawn.empty()) {
        return;
    }
    if (job.putting.valid()) {
        job.putting.get();
    }
    job.putting = std::async(std::launch::async, [&job, drawn = std::move(drawn), pictures = std::move(pictures)]() mutable {
        for (std::size_t i = 0; i < drawn.size(); ++i) {
            if (job.cutting) {
                job.cuts[drawn[i]].picture = std::move(pictures[i]);
                continue;
            }
            job.pages.put(job.shots[drawn[i]], pictures[i], scene::kImposterSupersample);
        }
    });
}

bool ImposterBaker::startShots(Job& job, std::chrono::steady_clock::time_point started, std::chrono::nanoseconds budget) {
    // More in flight than this waits for the GPU to catch up.
    constexpr std::size_t kMostInFlight = 16;
    // A GPU call can fail for a moment, and one that keeps failing means the renderer cannot draw them.
    constexpr int kMostFailedStarts = 60;
    // The scene's textures get their smaller levels a few at a time before the first shot.
    const bool levelsMade = renderer_.makePreparedLevels(job.gpu, kStepLevels);
    bool first = levelsMade;
    while (levelsMade && job.next < job.shots.size() && job.pictures.size() < kMostInFlight &&
           (first || std::chrono::steady_clock::now() - started < budget)) {
        const std::size_t at = job.next++;
        const auto& shot = job.shots[at];
        const auto rect = scene::texelRect(shot, job.cutting ? scene::kImposterSide : job.pages.side());
        const unsigned supersample = job.cutting ? 1 : scene::kImposterSupersample;
        const auto width = static_cast<unsigned>(std::max(0, rect.width())) * supersample;
        const auto height = static_cast<unsigned>(std::max(0, rect.height())) * supersample;
        if (width == 0 || height == 0) {
            continue;
        }
        first = false;
        auto inFlight = renderer_.startPreparedImages(job.gpu, {{cameraOf(shot), width, height, job.layers[static_cast<int>(shot.layer)], job.pools}});
        if (!inFlight) {
            job.next = at;
            return ++failedStarts_ < kMostFailedStarts;
        }
        failedStarts_ = 0;
        job.pictures.push_back({std::move(inFlight), at});
    }
    return true;
}

std::vector<ImposterBaker::Baked> ImposterBaker::step(std::chrono::nanoseconds budget) {
    const auto started = std::chrono::steady_clock::now();
    std::vector<Baked> out;
    takeFinished(out);
    takeBuilt(out);
    if (drawing_) {
        Job& job = *drawing_;
        putDrawnShots(job);
        if (!startShots(job, started, budget)) {
            diag::warnOnce("lot imposters: the renderer can't draw new ones");
            waiting_.clear();
            drawing_.reset();
            return out;
        }
        if (job.next >= job.shots.size() && job.pictures.empty() && !finishing_.valid() && (!job.putting.valid() || ready(job.putting))) {
            if (job.putting.valid()) {
                job.putting.get();
            }
            if (job.cutting) {
                job.cutting = false;
                job.next = 0;
                auto& parts = job.plan->imposter.parts;
                for (auto& part : scene::imposterSlices(job.cuts)) {
                    parts.push_back(std::move(part));
                }
                job.shots = scene::imposterShots(job.plan->imposter, job.plan->cuts);
                return out;
            }
            job.gpu = {};
            finishing_ = std::async(std::launch::async, [this, done = std::move(drawing_)]() mutable { return finish(std::move(done)); });
        }
    }
    // The next lot is built once the last is handed back: its upload on the worker would hold up the
    // drawing thread's upload of the last lot's pictures for as long as it takes.
    if (!building_.valid() && !drawing_ && !finishing_.valid() && out.empty() && !waiting_.empty()) {
        building_ = std::async(std::launch::async, [this, lot = waiting_.front()] { return build(lot); });
        waiting_.pop_front();
    }
    return out;
}

} // namespace app
