#include "game.hpp"

#include "card_sims.hpp"
#include "diag/log.hpp"
#include "lot_view.hpp"
#include "object_materials.hpp"
#include "portraits.hpp"
#include "scene/animation_library.hpp"
#include "scene/portrait.hpp"
#include "scene/sims.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <random>
#include <thread>
#include <tuple>

namespace app {

// The portraits being drawn for an open neighborhood's lot cards. A thread dresses the Sims,
// which with many downloads takes a tenth of a second or more each, and reads their poses. The main
// thread draws them.
struct Game::TenantPortraits {
    // A Sim dressed in a scene of its own, to be added to the neighborhood's for its portrait.
    struct Dressed {
        std::uint32_t guid = 0;
        ts2::scene::Scene scene;
        ts2::scene::Actor actor;
        std::shared_ptr<const ts2::scene::RigAnimation> pose;
    };

    std::shared_ptr<ts2::scene::Assets> assets;
    std::map<std::uint32_t, PortraitSim> sims;  // by Sim GUID, all asked for
    std::map<std::uint32_t, ts2::tga::Pixels> drawn;              // by Sim GUID, for cards read again
    std::mutex mutex;
    std::condition_variable asked;
    std::vector<std::pair<std::uint32_t, PortraitSim>> waiting;  // under `mutex`, the next one last
    std::vector<Dressed> ready;  // under `mutex`
    std::atomic<bool> stop = false;
    std::thread thread;

    explicit TenantPortraits(std::shared_ptr<ts2::scene::Assets> from) : assets(std::move(from)) {
        thread = std::thread([this] { dress(); });
    }
    TenantPortraits(const TenantPortraits&) = delete;
    TenantPortraits& operator=(const TenantPortraits&) = delete;
    // The thread stops after the Sim it is dressing.
    ~TenantPortraits() {
        {
            const std::lock_guard lock(mutex);
            stop = true;
        }
        asked.notify_one();
        thread.join();
    }

    // Sims not asked for before come first, as they are on a card just opened.
    void ask(const std::map<std::uint32_t, PortraitSim>& wanted) {
        {
            const std::lock_guard lock(mutex);
            for (const auto& sim : wanted) {
                if (sims.insert(sim).second) {
                    waiting.emplace_back(sim);
                }
            }
        }
        asked.notify_one();
    }

    void dress() {
        constexpr std::uint32_t kEveryday = 0x01;
        // A neighborhood's scene has no lot storeys, so its Sims stand on level 0 (Scene::groundLevel).
        constexpr int kHoodGroundLevel = 0;
        ts2::scene::AnimationLibrary animations(*assets);
        std::mt19937 poseRandom(std::random_device{}());
        while (true) {
            std::uint32_t guid = 0;
            PortraitSim from;
            {
                std::unique_lock lock(mutex);
                asked.wait(lock, [this] { return stop || !waiting.empty(); });
                if (stop) {
                    return;
                }
                std::tie(guid, from) = std::move(waiting.back());
                waiting.pop_back();
            }
            try {
                const ts2::scene::Assets::CharacterInUse inUse(*assets, from.file);
                const ts2::scene::SimLook look = ts2::scene::simLook(*assets, from.file, kEveryday);
                if (look.parts.empty()) {
                    continue;
                }
                Dressed sim;
                sim.guid = guid;
                std::vector<std::size_t> reuse;
                // Each Sim has its own materials, so its scene holds everything it is drawn with.
                ObjectMaterials materials(*assets);
                sim.actor = materials.sim(look, "portrait", ts2::scene::Transform{}, kHoodGroundLevel,
                                          ts2::scene::standingIdle(*assets, look.age, look.species), sim.scene, reuse);
                sim.actor.heldMorphs = ts2::scene::bodyShapes(from.age, from.bodyFlags);
                sim.actor.lifeStates = static_cast<std::uint16_t>(from.lifeStates);
                const ts2::scene::PortraitKind kind = ts2::scene::portraitKind(sim.actor);
                std::uniform_int_distribution<int> pick(1, ts2::scene::portraitPoseCount(kind));
                sim.pose = animations.bound(sim.actor.rig, ts2::scene::portraitPose(kind, pick(poseRandom)));
                const std::lock_guard lock(mutex);
                ready.push_back(std::move(sim));
            } catch (const std::exception& ex) {
                ts2::diag::warnOnce(std::string("neighborhood: a Sim's portrait can't be drawn: ") + ex.what());
            }
        }
    }
};

void Game::startTenantPortraits() {
    auto missing = hoodUi_.simsWithoutPortraits();
    if (missing.empty()) {
        return;
    }
    if (!tenantPortraits_) {
        tenantPortraits_ = std::make_shared<TenantPortraits>(assets_.get());
    }
    // Cards read again get the portraits drawn before, and the thread goes on with the rest.
    for (const auto& [guid, portrait] : tenantPortraits_->drawn) {
        if (missing.erase(guid) != 0) {
            hoodUi_.setSimPortrait(guid, portrait);
        }
    }
    tenantPortraits_->ask(missing);
}

void Game::drawTenantPortrait() {
    if (hoodUi_.takeNewCardSims()) {
        startTenantPortraits();
    }
    if (!tenantPortraits_) {
        return;
    }
    TenantPortraits::Dressed sim;
    {
        const std::lock_guard lock(tenantPortraits_->mutex);
        if (tenantPortraits_->ready.empty()) {
            return;
        }
        sim = std::move(tenantPortraits_->ready.back());
        tenantPortraits_->ready.pop_back();
    }
    ts2::scene::Scene& scene = hood_.scene;
    const std::size_t firstInstance = scene.instances.size(), firstImage = scene.images.size();
    app::appendScene(scene, std::move(sim.scene), ts2::scene::Transform{});
    for (auto& s : sim.actor.skinned) {
        s.instance += firstInstance;
    }
    for (auto& held : sim.actor.held) {
        held.instance += firstInstance;
    }
    const auto send = [&] {
        for (std::size_t i = firstInstance; i < scene.instances.size(); ++i) {
            renderer_.setInstance(scene, i);
        }
    };
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    send();
    auto portrait = app::drawPortrait(scene, renderer_, sim.actor, sim.pose.get());
    // The Sim leaves the scene at once, so it is never drawn in the neighborhood. Its skin and
    // clothes are large, so each of its images is left one transparent pixel.
    for (std::size_t i = firstInstance; i < scene.instances.size(); ++i) {
        scene.instances[i] = ts2::scene::Instance{};
    }
    send();
    std::vector<int> released;
    for (std::size_t i = firstImage; i < scene.images.size(); ++i) {
        scene.images[i] = ts2::scene::Image{1, 1, std::vector<std::uint8_t>(4, 0), {}, 0, {}};
        released.push_back(static_cast<int>(i));
    }
    renderer_.setImages(scene, released);
    renderer_.show(hoodShown());
    if (portrait) {
        hoodUi_.setSimPortrait(sim.guid, *portrait);
        tenantPortraits_->drawn[sim.guid] = std::move(*portrait);
    }
}

} // namespace app
