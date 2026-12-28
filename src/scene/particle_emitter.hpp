#pragma once

#include "formats/effects.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ts2::scene {

// One particle system of a playing visual effect: it makes particles as its block says and moves
// them, with nothing drawn here.
// A block with behaviour not played yet plays without it and says so in the log.

// Where an emitter sits: rows of a rotation, then a uniform scale, then a position.
struct EmitterPlace {
    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    float scale = 1;
    std::array<float, 3> position{};

    static EmitterPlace at(const std::array<float, 3>& point) {
        EmitterPlace place;
        place.position = point;
        return place;
    }
};

// The values an effect's messages and level of detail set on one emitter. All 1 means no change.
struct EmitterScales {
    float rate = 1;   // times the particles made
    float size = 1;   // times the particles' size
    float alpha = 1;
    float speed = 1;  // times new particles' speed
    std::array<float, 3> colour{1, 1, 1};
};

// The ground and water effects meet. Heights, normals and places are in the world the effects play in.
struct EffectTerrain {
    float width = 0, depth = 0;
    EmitterPlace place;  // where its corner stands, turned about the upright only
    float waterLevel = 0;
    std::function<float(float x, float y)> height;
    std::function<std::array<float, 3>(float x, float y)> normal;  // unit, pointing up

    // A point from the terrain's corner, along its width and its depth.
    std::array<float, 2> fromCorner(float x, float y) const {
        const auto& r = place.rotation;
        const float dx = x - place.position[0], dy = y - place.position[1];
        return {r[0] * dx + r[3] * dy, r[1] * dx + r[4] * dy};
    }
    bool holds(float x, float y) const {
        const auto at = fromCorner(x, y);
        return at[0] > 0 && at[1] > 0 && at[0] < width && at[1] < depth;
    }
};

struct EffectSurfaces;
struct EffectHit;

// What all effects share, from the Graphic Effects setting and the weather.
struct EffectConditions {
    float density = 1;        // particleDensity in Graphics Rules, lowered while over the particle target
    float particleScale = 1;  // particleScale in Graphics Rules
    std::array<float, 3> wind{};  // pushes in proportion to a block's windShare
    const EffectTerrain* terrain = nullptr;
    const EffectSurfaces* surfaces = nullptr;  // a lot's floors and walls, none elsewhere
    // The camera's sides, as unit directions in the world. Particles with a head start take it across the view.
    bool hasCamera = false;
    std::array<float, 3> cameraRight{}, cameraUp{};
};

struct Particle {
    float age = 0, life = 0;  // seconds
    std::array<float, 3> position{}, velocity{};
    std::uint8_t firstFrame = 0;  // of its atlas
    float size = 1, aspect = 1, rotation = 1, alpha = 1;  // its random factors, set when it starts
    std::array<float, 3> pivot{0.5f, 0.5f, 0};
    std::array<float, 3> colour{1, 1, 1};
    float secondRotation = 1, spiralRadius = 1, spiralTurn = 1;
    std::array<float, 3> facing{};  // the direction a still shape lines up along
    std::array<float, 3> pathPosition{}, pathVelocity{};  // where its path had it last, before the emitter places it
};

class ParticleEmitter {
public:
    // Keeps a reference to `block`, which must outlive the emitter. `seed` picks its random values.
    ParticleEmitter(const effects::ParticleBlock& block, std::uint32_t seed);
    ~ParticleEmitter();

    // Starts or restarts making particles. Particles still alive stay. With `prewarm` the first update also
    // plays the block's prewarm seconds. A restart with `prewarm` does nothing to a block with a cycle
    // limit unless it holds its last cycle.
    void start(bool prewarm);

    // A soft stop makes no more particles and lets the living finish. A hard stop removes them at once
    // and plays no death effects.
    void stop(bool hard);

    // Where it sits now. Placing it again before the next update moves new particles along the way.
    // Particles move in the space of `parent`, which only matters where they meet the lot.
    void place(const EmitterPlace& where, const EmitterPlace& parent = {}) {
        place_ = where;
        parent_ = parent;
    }
    const EmitterPlace& where() const { return place_; }
    void setScales(const EmitterScales& scales) { scales_ = scales; }

    // The texture a script gave it, which a block with kAcceptsPicture draws instead of its own.
    void setPicture(const std::string& name) { picture_ = name; }
    const std::string& texture() const;

    // The atlas frame new particles start at, and that a frame cycle runs from.
    void setFirstFrame(int frame) { firstFrame_ = static_cast<std::uint8_t>(frame); }
    std::uint8_t firstFrame() const { return firstFrame_; }

    const effects::ParticleBlock& block() const { return *block_; }
    // `block` must outlive the emitter.
    void setBlock(const effects::ParticleBlock& block);
    void setNext(const std::shared_ptr<ParticleEmitter>& next);

    // Moves the particles on by `seconds`, then makes new ones.
    void update(float seconds, const EffectConditions& conditions);

    // True from start until stopped and every particle is gone.
    bool running() const { return running_; }
    float playedSeconds() const { return static_cast<float>(played_); }
    const std::vector<Particle>& particles() const { return particles_; }

    // The size factor of particles already alive, which only a block with kScaleExisting changes.
    float liveSize() const { return liveSize_; }
    float alpha() const { return scales_.alpha; }
    const std::array<float, 3>& colour() const { return scales_.colour; }

    // Where particles with a death effect died since the last call, cleared by it.
    std::vector<std::array<float, 3>> takeDeaths();
    // The effects to play where particles hit something since the last call, cleared by it.
    std::vector<EffectHit> takeHits();

private:
    float random(float low, float high);
    std::array<float, 3> randomSpawnPoint();
    Particle makeParticle();
    void pin(std::array<float, 3>& position) const;
    bool step(Particle& particle, float seconds);
    bool meetColliders(Particle& particle, const std::array<float, 3>& from);
    bool meetTerrain(Particle& particle, float seconds);
    void addAged(Particle particle, float seconds);
    void prepare();
    void finish(const Particle& particle);
    bool passOn(const Particle& particle);
    void stopNext(bool hard);
    void removeAll();
    void hold(float seconds);
    void burst(float seconds);
    void flow(float seconds);
    void emit(float seconds);
    void walk(float seconds);
    bool followPath(Particle& particle) const;
    void joinPath(Particle& particle, std::array<float, 3>& velocity) const;
    void headStart(Particle& particle, float speed) const;

    const effects::ParticleBlock* block_;
    std::weak_ptr<ParticleEmitter> next_;
    bool fed_ = false;
    bool playable_ = false;
    std::uint32_t randomState_ = 0;
    std::vector<Particle> particles_;
    std::vector<std::array<float, 3>> deaths_;
    std::vector<EffectHit> hits_;
    const EffectSurfaces* surfaces_ = nullptr;
    const EffectTerrain* terrain_ = nullptr;
    bool hasCamera_ = false;
    std::array<float, 3> cameraRight_{}, cameraUp_{};
    double played_ = 0;  // seconds since it was started, for the block's waves
    EmitterPlace place_, parent_;
    EmitterScales scales_;
    std::array<float, 3> lastPosition_{};
    std::array<float, 3> acceleration_{};
    std::vector<std::array<float, 3>> attractorPoints_;  // where each attractor is now
    std::array<float, 3> walkForce_{};
    std::array<float, 2> walkHeadings_{};
    float walkTimer_ = 0;
    double clock_ = 0;       // cycles played
    double clockRate_ = 1;   // cycles per second
    std::uint32_t cycle_ = 0;
    float owed_ = 0;         // the part of a particle not yet made
    float wait_ = 0;         // seconds until it makes particles again
    float rate_ = 1;
    float newSize_ = 1;
    float liveSize_ = 1;
    int budget_ = 0;         // small steps left in this update, a guard against broken files
    std::string picture_;
    std::uint8_t firstFrame_ = 0;
    bool running_ = false;
    bool stopping_ = false;
    bool hardStopped_ = false;
    bool prewarmNext_ = false;
};

} // namespace ts2::scene
