// Lot imposters drawn while a neighborhood is open: those of lots saved with changes, as the game draws
// them, and for the Lot Imposters option's High (not in the original game) every lot's, sharper.
#pragma once

#include "formats/lot_description.hpp"
#include "render/irenderer.hpp"
#include "scene/assets.hpp"
#include "scene/imposter_bake.hpp"
#include "scene/imposter_cache.hpp"
#include "scene/imposter_layout.hpp"
#include "scene/neighborhood_scene.hpp"
#include "scene/season_look.hpp"
#include "scene/scene.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <vector>

namespace app {

// Bakes lots' imposters one lot at a time: a lot is built and lit on another thread, its shots
// are drawn a batch between frames, and its pictures are finished, kept in the cache folder and
// handed back on that thread again. A lot to redraw is laid out from the lot itself, any other keeps
// the layout of its package's imposter. With `high` off, those are handed back with the game's own
// pictures instead. With `poolStylePonds` the pictures show the lots' ponds drawn like
// pools, as lot view draws them with Water Realistic (see scene::addNeighborhoodPonds).
class ImposterBaker {
public:
    struct Lot {
        ts2::nhood::LotDescription lot;
        std::filesystem::path file;
        bool redraw = false;  // see scene::imposterOutdated
    };
    // A lot's imposter with its new pictures, as addImposter makes it into a terrain of its own, and
    // its textures uploaded ahead (see IRenderer::prepareImposterTextures).
    struct Baked {
        std::uint32_t lot = 0;
        ts2::scene::PaintedTerrain imposter;
        ts2::render::IRenderer::ImposterTextures textures;
        // Of a lot redrawn: the models it carries, in the neighborhood, and the height of its highest point.
        std::optional<ts2::scene::Scene> objects;
        float top = 0;
    };

    // Nothing is baked by a renderer that can't upload on another thread.
    ImposterBaker(std::filesystem::path install, ts2::render::IRenderer& renderer, ts2::scene::ImposterFolders folders, std::vector<Lot> lots,
                  float zOffset, bool high = true, bool poolStylePonds = false, const ts2::scene::SeasonLook& season = {});
    ~ImposterBaker();
    ImposterBaker(const ImposterBaker&) = delete;
    ImposterBaker& operator=(const ImposterBaker&) = delete;

    // Moves the baking on: takes the pictures the GPU has drawn since, and starts drawing more shots
    // for about `budget` of the drawing thread's time (at least one). Called between frames on the
    // drawing thread, which never waits for the GPU here. Returns the lots whose pictures are done.
    std::vector<Baked> step(std::chrono::nanoseconds budget);
    bool done() const;

    // A step's share of a frame: each shot takes the drawing thread a millisecond or two, and each
    // texture's smaller levels a fraction of one.
    static constexpr std::chrono::nanoseconds kStepBudget = std::chrono::milliseconds(3);
    static constexpr std::size_t kStepLevels = 16;

private:
    // A lot being baked: its shots and which instances each layer shows, its scene on the GPU, and
    // its pages being filled.
    struct Job {
        Lot lot;
        ts2::scene::ImposterCacheKey key;
        std::vector<ts2::scene::ImposterShot> shots;
        std::vector<std::uint8_t> layers[4];  // by ImposterShot::Layer
        // The lot as seen with its walls up, whose pool water lights the pools' floors and walls with
        // its caustics in every picture, as the game's bake draws them.
        std::vector<std::uint8_t> pools;
        ts2::render::IRenderer::Prepared gpu;
        ts2::scene::Image groundLightMap;
        int lotWidth = 0, lotDepth = 0;
        // With ponds drawn like pools, the tiles under their water, wetSide a row, for their bed.
        std::vector<std::uint8_t> wet;
        int wetSide = 0;
        bool isWet(int x, int y) const {
            return x >= 0 && y >= 0 && x < wetSide && y < wetSide && wet[static_cast<std::size_t>(y) * static_cast<std::size_t>(wetSide) + static_cast<std::size_t>(x)] != 0;
        }
        std::size_t next = 0;  // the next shot to draw
        ts2::scene::ImposterPages pages;
        // A lot redrawn: its layout, still without its floor slices while its cuts are drawn, by the
        // shots that then stand in `shots`.
        std::optional<ts2::scene::ImposterPlan> plan;
        std::vector<ts2::scene::ImposterCut> cuts;
        bool cutting = false;
        std::optional<Baked> cached;  // when its pictures were already kept
        // The shots the GPU is drawing, oldest first, and the pages being filled from the ones drawn
        // before (on another thread, a batch at a time). Last, so that it is waited for before the
        // pages go.
        struct Drawing {
            ts2::render::IRenderer::Pictures pictures;
            std::size_t shot = 0;
        };
        std::deque<Drawing> pictures;
        std::future<void> putting;
        explicit Job(unsigned side) : pages(side) {}
    };
    std::unique_ptr<Job> build(const Lot& lot);
    Baked finish(std::unique_ptr<Job> job);
    // The imposter with its pictures as the neighborhood shows it. Nullopt when there is none.
    std::optional<Baked> placed(const Lot& lot, const ts2::scene::DrawnImposter* drawn);
    const std::filesystem::path& folder() const { return high_ ? folders_.high : folders_.redrawn; }
    void takeFinished(std::vector<Baked>& out);
    void takeBuilt(std::vector<Baked>& out);
    void putDrawnShots(Job& job);
    // Starts the next shots within the step's budget. False once the renderer keeps failing to.
    bool startShots(Job& job, std::chrono::steady_clock::time_point started, std::chrono::nanoseconds budget);

    std::filesystem::path install_;
    ts2::render::IRenderer& renderer_;
    ts2::scene::ImposterFolders folders_;
    float zOffset_ = 0;
    bool high_ = true;
    bool poolStylePonds_ = false;
    ts2::scene::SeasonLook season_;  // what the lots' plants wear
    std::deque<Lot> waiting_;
    std::unique_ptr<ts2::scene::Assets> assets_;  // used on the worker thread only
    std::future<std::unique_ptr<Job>> building_;
    std::unique_ptr<Job> drawing_;
    std::future<Baked> finishing_;
    int failedStarts_ = 0;  // steps in a row the renderer could not start a picture
};

} // namespace app
