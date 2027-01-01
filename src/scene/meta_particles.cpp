#include "scene/meta_particles.hpp"

#include "diag/log.hpp"
#include "scene/effect_collision.hpp"
#include "scene/effect_motion.hpp"
#include "scene/effect_player.hpp"
#include "scene/effect_terrain.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace ts2::scene {

namespace {

using Block = effects::MetaParticleBlock;
using Vec3 = std::array<float, 3>;

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

constexpr float kLongestStep = 1.0f / 15.0f;
constexpr float kShortestCycle = 1e-6f;
constexpr float kOneStepDrag = 0.05f;  // a particle moves in one step unless its drag over that step passes this

// Blocks with these flags need small steps.
constexpr std::uint64_t kSmallStepFlags = 0x29000360;

// How particles meet the terrain. The first seven of the block's terrain values are in TerrainMeeting's order.
constexpr std::uint64_t kStayAboveGround = Block::kMeetsGround;  // a particle below the ground comes back up to it
constexpr std::uint64_t kOnGround = Block::kLiesOnGround;  // with kStayAboveGround: it always lies on the ground
constexpr std::uint64_t kAvoidShallows = Block::kAvoidsGround;  // it steers away from ground ahead
constexpr std::uint64_t kStayInside = Block::kDiesOffTerrain;  // it dies at the terrain's edge
constexpr std::uint64_t kPinned = Block::kPinnedToTerrain;  // it lies on the ground
constexpr std::uint64_t kStartOnGround = Block::kStartPinnedToTerrain;
constexpr std::uint64_t kStartOnWater = Block::kStartPinnedToWater;  // with kStartOnGround: on whichever is higher. A pulled particle's path lies on it
constexpr std::uint64_t kStartAtDepth = Block::kStartHeights;  // only where the ground lies between two heights above the water
constexpr std::uint64_t kAnyTerrainStart = 0x7C000;
constexpr std::uint64_t kTerrainFlags = kStayAboveGround | kOnGround | kAvoidShallows | kStayInside | kPinned | kAnyTerrainStart;
constexpr float kLeastPull = 0.001f;   // a weaker pull isn't steered
constexpr std::size_t kLowestDepth = 8, kHighestDepth = 9;  // with kStartAtDepth, the ground's height minus the water's

// Flags for behaviour not played yet: box sizes from the terrain (0x1000, 0x2000).
constexpr std::uint64_t kNotPlayedFlags = Block::kStartsOnTerrain | Block::kStartsOnWindySide;

// The effect script's align values for a particle's effect turned along its flight, by the axis that follows it.
constexpr std::uint8_t kAlignX = 2, kAlignY = 3, kAlignZ = 4;
constexpr float kAlignEase = 1.0f / 15.0f;  // times 1 / alignSmoothing, the share of the way eased each update

// Every particle starts an effect, so a broken file must not ask for too many. The game's files keep far fewer.
constexpr std::size_t kMostParticles = 2000;
constexpr int kMostStepsAnUpdate = 500000;

template <std::size_t N>
bool finite(const std::array<float, N>& values) {
    return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
}

bool finite(const effects::Curve& curve) {
    return std::all_of(curve.values.begin(), curve.values.end(), [](float v) { return std::isfinite(v); });
}

// False for a block with values that aren't numbers, or times too long to play.
bool playable(const Block& b) {
    constexpr float kLongest = 1e6f;
    return finite(b.life) && finite(std::array<float, 1>{b.prewarm}) && finite(b.delay) && finite(b.gap) && finite(b.directionLow) && finite(b.directionHigh) &&
           finite(b.speed) && finite(b.spawnLow) && finite(b.spawnHigh) && finite(b.count) && finite(std::array<float, 1>{b.interval}) && finite(b.gravity) &&
           finite(std::array<float, 3>{b.windShare, b.blast, b.damping}) && finite(std::array<float, 3>{b.sizeVary, b.rotationVary, b.alphaVary}) && finite(b.colourVary) &&
           std::abs(b.prewarm) <= kLongest && std::abs(b.life[0]) <= kLongest && std::abs(b.life[1]) <= kLongest &&
           playableMotion(b.path) && playableMotion(b.waves) && playableMotion(b.attractors) && std::isfinite(b.screw) && std::isfinite(b.pathSpeed) && finite(b.size) &&
           finite(b.terrain) && std::isfinite(b.alignSmoothing) && std::all_of(b.colliders.begin(), b.colliders.end(), playableCollider);
}

Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float lengthSquared(const Vec3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }

Vec3 turned(const Vec3& v, const std::array<float, 9>& r) {
    return {r[0] * v[0] + r[1] * v[1] + r[2] * v[2], r[3] * v[0] + r[4] * v[1] + r[5] * v[2], r[6] * v[0] + r[7] * v[1] + r[8] * v[2]};
}

// How many whole particles a count asks for: any part of one makes a whole one.
std::int64_t wholeCount(float count) { return static_cast<std::int64_t>(std::ceil(std::clamp(count, 0.0f, static_cast<float>(kMostParticles)))); }

// The rotation `r` turned further about its own vertical.
void turnAboutVertical(std::array<float, 9>& r, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    for (std::size_t row = 0; row < 3; ++row) {
        const float x = r[row * 3], y = r[row * 3 + 1];
        r[row * 3] = x * c + y * s;
        r[row * 3 + 1] = y * c - x * s;
    }
}

// The list's value at `t`, blended between its evenly spaced entries. White for an empty list.
Vec3 colourAt(const std::vector<Vec3>& list, float t) {
    if (list.empty()) {
        return {1, 1, 1};
    }
    const float x = static_cast<float>(list.size() - 1) * std::clamp(t, 0.0f, 1.0f);
    const auto i = static_cast<std::size_t>(x);
    const float part = x - static_cast<float>(i);
    if (part <= 0 || i + 1 >= list.size()) {
        return list[std::min(i, list.size() - 1)];
    }
    Vec3 out{};
    for (std::size_t k = 0; k < 3; ++k) {
        out[k] = list[i][k] + (list[i + 1][k] - list[i][k]) * part;
    }
    return out;
}

} // namespace

MetaParticleEmitter::MetaParticleEmitter(const Block& block, EffectPlayer& player, std::uint32_t seed, int nesting)
    : block_(&block), player_(player), nesting_(nesting), playable_(playable(block) && player.knows(block.effect)), randomState_(seed == 0 ? 1 : seed) {
    clockRate_ = 1.0 / std::max(block.interval, kShortestCycle);
    if ((block.flags & kNotPlayedFlags) || block.screenEdge[0] != 0 || block.screenEdge[2] != 0) {
        diag::warnOnce("effects: metaparticles use motion not played yet (" + block.effect + ")");
    }
    findTerrainEffect();
}

void MetaParticleEmitter::setBlock(const Block& block) {
    if (&block == block_ || !playable(block) || !player_.knows(block.effect)) {
        return;
    }
    block_ = &block;
    playable_ = true;
    clockRate_ = 1.0 / std::max(block.interval, kShortestCycle);
    findTerrainEffect();
}

void MetaParticleEmitter::setNext(const std::shared_ptr<MetaParticleEmitter>& next) {
    if (!playable_) {
        return;
    }
    next_ = next;
    next->fed_ = true;
    next->playable_ = playable(*next->block_);
}

bool MetaParticleEmitter::passOn(Particle& p) {
    const auto next = next_.lock();
    if (hardStopped_ || !next || !next->playable_ || next->particles_.size() >= kMostParticles || p.age < p.life) {
        return false;
    }
    if (!next->running_) {
        next->start(false);
    }
    const Block& stage = *next->block_;
    if (stage.flags & Block::kRestartsPassedOn) {
        if (p.effect) {
            p.effect->stop(false);
        }
        next->terrain_ = terrain_;
        next->spawn(0);
        return true;
    }
    p.age = 0;
    p.life = random(stage.life[0], stage.life[1]);
    if (!stage.effect.empty() && stage.effect != block_->effect) {
        playNextEffect(p, stage.effect + "_slave");
    }
    next->particles_.push_back(std::move(p));
    return true;
}

void MetaParticleEmitter::playNextEffect(Particle& p, const std::string& name) {
    if (p.effect) {
        p.effect->stop(false);
        p.effect.reset();
    }
    p.effect = player_.knows(name) ? player_.createInside(name, nesting_ + 1) : nullptr;
    if (!p.effect) {
        return;
    }
    p.effect->setHidden(hidden_);
    if (!picture_.empty()) {
        p.effect->setPicture(picture_);
    }
    p.effect->placeIn(EmitterPlace::at(p.position), parent_);
    p.effect->start(startedPrewarmed_);
}

void MetaParticleEmitter::stopNext(bool hard) {
    if (const auto next = next_.lock()) {
        next->stop(hard);
    }
}

float MetaParticleEmitter::random(float low, float high) {
    randomState_ ^= randomState_ << 13;
    randomState_ ^= randomState_ >> 17;
    randomState_ ^= randomState_ << 5;
    const float share = static_cast<float>(randomState_ - 1) / 4294967296.0f;
    return low + (high - low) * share;
}

void MetaParticleEmitter::start(bool prewarm) {
    if (!playable_ || (prewarm && block_->burstLimit != 0 && !(block_->flags & Block::kSustain))) {
        return;
    }
    clock_ = 0;
    played_ = 0;
    cycle_ = 0;
    owed_ = 0;
    stopping_ = false;
    running_ = true;
    hardStopped_ = false;
    acceleration_ = block_->gravity;
    if (block_->flags & Block::kWanderAll) {
        const Vec3 direction{random(block_->directionLow[0], block_->directionHigh[0]), random(block_->directionLow[1], block_->directionHigh[1]),
                             random(block_->directionLow[2], block_->directionHigh[2])};
        for (std::size_t k = 0; k < sharedPulls_.size(); ++k) {
            startPull(sharedPulls_[k], block_->wander[k], direction);
        }
    }
    if (block_->delay[0] >= 0) {
        wait_ = random(block_->delay[0], block_->delay[1]);
    } else if (block_->gap[0] >= 0) {
        wait_ = random(block_->gap[0], block_->gap[1]);
    } else {
        wait_ = 0;
    }
    prewarmNext_ = prewarm;
    startedPrewarmed_ = prewarm;
}

void MetaParticleEmitter::stop(bool hard) {
    if (!running_) {
        return;
    }
    hardStopped_ = hard;
    stopping_ = !hard;
    if (hard) {
        running_ = false;
        for (Particle& p : particles_) {
            finish(p);
        }
        particles_.clear();
        for (const auto& effect : dying_) {
            if (effect->running()) {
                effect->stop(true);
            }
        }
        dying_.clear();
    }
    if (particles_.empty()) {
        stopNext(hard);
    }
}

void MetaParticleEmitter::place(const EmitterPlace& own, const EmitterPlace& parent) {
    own_ = own;
    parent_ = parent;
}

void MetaParticleEmitter::setDetailScales(float rate, float size) {
    rateByDetail_ = rate;
    sizeByDetail_ = size;
}

void MetaParticleEmitter::setHidden(bool hidden) {
    hidden_ = hidden;
    for (const Particle& p : particles_) {
        if (p.effect) {
            p.effect->setHidden(hidden);
        }
    }
    for (const auto& effect : dying_) {
        effect->setHidden(hidden);
    }
}

// Picks a pull's next wait and strength, and turns its headings by a random amount of at least the least turn.
// A pull straight up has no yaw to turn, and a flat one no pitch.
void MetaParticleEmitter::choosePull(Pull& pull, const Block::Wander& w) {
    pull.timer += random(w.retime[0], w.retime[1]);
    const float strength = random(w.speed[0], w.speed[1]);
    if (w.upward >= 0.5f) {
        pull.flatStrength = 2 * (1 - w.upward) * strength;
        pull.upwardStrength = strength;
    } else {
        pull.flatStrength = strength;
        pull.upwardStrength = 2 * strength * w.upward;
    }
    const float reach = w.turn + 1e-5f;
    if (w.upward < 1) {
        const float x = random(-reach, reach);
        pull.yaw += kTwoPi * x + (x >= 0 ? kTwoPi * w.leastTurn : -kTwoPi * w.leastTurn);
    }
    if (w.upward > 0) {
        const float x = random(-reach, reach);
        pull.pitch += kTwoPi * x + (x >= 0 ? kTwoPi * w.leastTurn : -kTwoPi * w.leastTurn);
    }
}

// A pull that first heads along `direction`.
void MetaParticleEmitter::startPull(Pull& pull, const Block::Wander& w, const Vec3& direction) {
    const float flat = direction[0] * direction[0] + direction[1] * direction[1];
    if (flat >= 1e-6f) {
        pull.yaw = std::atan2(direction[1], direction[0]);
        pull.pitch = std::asin(direction[2] / std::sqrt(flat + direction[2] * direction[2]));
    } else {
        pull.yaw = 0;
        pull.pitch = direction[2] < 0 ? -kHalfPi : kHalfPi;
    }
    if (block_->flags & Block::kWanderAtOnce) {
        pull.timer = random(w.retime[0], w.retime[1]);
        const float strength = random(w.speed[0], w.speed[1]);
        if (w.upward < 0.5f) {
            pull.flatStrength = strength;
            pull.upwardStrength = 2 * strength * w.upward;
        } else {
            pull.flatStrength = 2 * (1 - w.upward) * strength;
            pull.upwardStrength = strength;
        }
    } else {
        pull.timer = 0;
        choosePull(pull, w);
    }
}

namespace {

// Adds a pull's force.
template <typename Pull>
void addForce(const Pull& pull, Vec3& force) {
    if (pull.upwardStrength == 0) {
        force[0] += std::cos(pull.yaw) * pull.flatStrength;
        force[1] += std::sin(pull.yaw) * pull.flatStrength;
    } else if (pull.flatStrength == 0) {
        force[2] += std::sin(pull.pitch) * pull.upwardStrength;
    } else {
        const float c = std::cos(pull.pitch);
        force[0] += std::cos(pull.yaw) * c * pull.flatStrength;
        force[1] += std::sin(pull.yaw) * c * pull.flatStrength;
        force[2] += std::sin(pull.pitch) * pull.upwardStrength;
    }
}

} // namespace

// A point in the spawn box, or the ball or torus that fills it. The ball and torus are picked by rejection in -1..1.
Vec3 MetaParticleEmitter::randomSpawnPoint() {
    const Vec3& low = block_->spawnLow;
    const Vec3& high = block_->spawnHigh;
    if (block_->ring < 0 && !(block_->flags & Block::kBall)) {
        return {random(low[0], high[0]), random(low[1], high[1]), random(low[2], high[2])};
    }
    Vec3 unit{};
    for (int tries = 0; tries < 1000; ++tries) {
        unit = {random(-1, 1), random(-1, 1), random(-1, 1)};
        if (block_->ring < 0) {
            if (lengthSquared(unit) <= 1) {
                break;
            }
            continue;
        }
        const float flat = unit[0] * unit[0] + unit[1] * unit[1];
        const float off = std::sqrt(flat) - 0.5f;
        if (0.25f - off * off >= unit[2] * unit[2] && flat > 0) {
            const float k = (1 - block_->ring) / std::sqrt(flat) + block_->ring;
            unit = {unit[0] * k, unit[1] * k, unit[2] * block_->ring};
            break;
        }
    }
    Vec3 out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = (high[i] + low[i] + (high[i] - low[i]) * unit[i]) * 0.5f;
    }
    return out;
}

Vec3 MetaParticleEmitter::toWorld(const Vec3& at) const {
    const Vec3 turnedAt = turnToWorld(at);
    return {turnedAt[0] + parent_.position[0], turnedAt[1] + parent_.position[1], turnedAt[2] + parent_.position[2]};
}

Vec3 MetaParticleEmitter::fromWorld(const Vec3& at) const {
    return turnFromWorld({at[0] - parent_.position[0], at[1] - parent_.position[1], at[2] - parent_.position[2]});
}

Vec3 MetaParticleEmitter::turnToWorld(const Vec3& direction) const {
    const Vec3 out = turned(direction, parent_.rotation);
    return {out[0] * parent_.scale, out[1] * parent_.scale, out[2] * parent_.scale};
}

Vec3 MetaParticleEmitter::turnFromWorld(const Vec3& direction) const {
    const auto& r = parent_.rotation;
    const float k = parent_.scale != 0 ? 1 / parent_.scale : 0;
    const Vec3 out{r[0] * direction[0] + r[3] * direction[1] + r[6] * direction[2], r[1] * direction[0] + r[4] * direction[1] + r[7] * direction[2],
                   r[2] * direction[0] + r[5] * direction[1] + r[8] * direction[2]};
    return {out[0] * k, out[1] * k, out[2] * k};
}

// Where a new particle starts by the terrain: false where it may not start (off the terrain, or at the wrong
// depth). On the ground or the water, it is raised by a random height from the spawn box.
bool MetaParticleEmitter::onTerrain(Particle& p) {
    const Block& b = *block_;
    Vec3 w = toWorld(p.position);
    const auto from = terrain_->fromCorner(w[0], w[1]);
    if (!(from[0] >= 0 && from[1] >= 0 && from[0] < terrain_->width && from[1] < terrain_->depth)) {
        return false;
    }
    const float ground = terrain_->height(w[0], w[1]);
    const float depth = ground - terrain_->waterLevel;
    if ((b.flags & kStartAtDepth) && !(depth >= b.terrain[kLowestDepth] && depth <= b.terrain[kHighestDepth])) {
        return false;
    }
    if (b.flags & (kStartOnGround | kStartOnWater)) {
        if (b.flags & kStartOnGround) {
            w[2] = (b.flags & kStartOnWater) ? std::max(ground, terrain_->waterLevel) : ground;
        } else {
            w[2] = terrain_->waterLevel;
        }
        w[2] += random(b.spawnLow[2], b.spawnHigh[2]);
        p.position = fromWorld(w);
    }
    return true;
}

// Makes a particle that started `agedBy` seconds ago, and starts its effect. False when none was made. A
// particle the terrain doesn't let start counts as made.
bool MetaParticleEmitter::spawn(float agedBy) {
    if (particles_.size() >= kMostParticles) {
        diag::warnOnce("effects: metaparticles reached the most particles one may have (" + block_->effect + ")");
        return false;
    }
    const Block& b = *block_;
    Particle p;
    p.life = random(b.life[0], b.life[1]);
    p.position = randomSpawnPoint();
    const Vec3 direction{random(b.directionLow[0], b.directionHigh[0]), random(b.directionLow[1], b.directionHigh[1]), random(b.directionLow[2], b.directionHigh[2])};
    const float speed = random(b.speed[0], b.speed[1]);
    const float squared = lengthSquared(direction);
    if (squared > 1.4e-20f) {
        const float k = speed / std::sqrt(squared);
        p.velocity = {direction[0] * k, direction[1] * k, direction[2] * k};
    } else {
        p.velocity = {speed, 0, 0};
    }
    if (b.blast > 0) {
        const Vec3 away{p.position[0] - b.blastCentre[0], p.position[1] - b.blastCentre[1], p.position[2] - b.blastCentre[2]};
        const float distance = lengthSquared(away);
        if (distance > 1e-6f) {
            const float k = b.blast / std::sqrt(distance);
            for (std::size_t i = 0; i < 3; ++i) {
                p.velocity[i] += away[i] * k;
            }
        }
    }
    // On a path whose first point is at time 0, a particle starts there and lives until the last one.
    bool fromPath = false;
    if (const auto& along = path(); (b.flags & Block::kFollowsPath) && !along.empty() && along.front().time == 0) {
        fromPath = true;
        p.position = along.front().position;
        p.velocity = along.front().velocity;
        if (along.back().time > 0) {
            p.life = along.back().time;
        }
    }
    p.position = turned(p.position, own_.rotation);
    for (std::size_t i = 0; i < 3; ++i) {
        p.position[i] = p.position[i] * own_.scale + own_.position[i];
    }
    p.velocity = turned(p.velocity, own_.rotation);
    if ((b.flags & kAnyTerrainStart) && terrain_ && !onTerrain(p)) {
        return true;
    }
    if ((b.flags & Block::kHeadStart) && !fromPath && speed != 0) {
        const float k = 0.5f * b.size.at(0) / speed;
        for (std::size_t i = 0; i < 3; ++i) {
            p.position[i] += p.velocity[i] * k;
        }
    }

    p.size = random(1 - b.sizeVary, 1 + b.sizeVary) * sizeByDetail_;
    if (b.flags & Block::kScaleParticles) {
        p.size *= own_.scale;
    }
    p.alpha = random(1 - b.alphaVary, 1 + b.alphaVary);
    for (std::size_t i = 0; i < 3; ++i) {
        p.colour[i] = random(1 - b.colourVary[i], 1 + b.colourVary[i]);
    }
    p.rotation = b.rotationVary > 0 ? random(-b.rotationVary, b.rotationVary) : 1;
    const float heading = std::atan2(own_.rotation[3], own_.rotation[0]) / kTwoPi;
    if (b.alignment == 1) {
        p.rotation += heading;
    }
    p.heading = heading;

    p.effect = player_.createInside(b.effect, nesting_ + 1);
    if (p.effect) {
        p.effect->setHidden(hidden_);
        if (!picture_.empty()) {
            p.effect->setPicture(picture_);
        }
        if (firstFrame_ >= 0) {
            p.effect->setFirstFrame(firstFrame_);
        }
        EmitterPlace at;
        at.position = p.position;
        p.effect->placeIn(at, parent_);
        p.effect->start(false);
    }
    if (b.flags & Block::kWanderEach) {
        for (std::size_t k = 0; k < p.pulls.size(); ++k) {
            startPull(p.pulls[k], b.wander[k], direction);
        }
    }
    if (agedBy > 0 && !step(p, agedBy)) {
        finish(p);
        return true;
    }
    particles_.push_back(std::move(p));
    return true;
}

// Meets the colliders with a particle that came from `from`. False when it dies of a hit.
bool MetaParticleEmitter::meetColliders(Particle& p, const Vec3& from) {
    std::vector<EffectHit> hits;
    const float size = block_->size.at(p.age / p.life) * p.size * parent_.scale;
    const bool lives = collide(block_->colliders, {own_, parent_, surfaces_, from, size}, [this] { return random(0, 1); }, p.position, p.velocity, hits);
    for (const EffectHit& hit : hits) {
        playAt(*hit.effect, hit.position);
    }
    return lives;
}

// Ages a particle and moves it. False when it died of age, a hit or the terrain.
bool MetaParticleEmitter::step(Particle& p, float seconds) {
    p.age += seconds;
    if (p.age >= p.life) {
        p.age = p.life;
        return false;
    }
    if (block_->flags & Block::kFollowsPath) {
        return followPath(p);
    }
    const float drag = block_->damping;
    if (!(block_->flags & kSmallStepFlags) && seconds * drag <= kOneStepDrag) {
        const Vec3 before = p.velocity;
        const float keep = 1 - seconds * drag;
        for (std::size_t i = 0; i < 3; ++i) {
            p.velocity[i] = (p.velocity[i] + acceleration_[i] * seconds) * keep;
            p.position[i] += (p.velocity[i] + before[i]) * seconds * 0.5f;
        }
        return true;
    }
    while (seconds > 0) {
        // Out of steps, what time is left goes in one.
        const float h = --budget_ > 0 ? std::min(seconds, kLongestStep) : seconds;
        const Vec3 from = p.position;
        if (block_->flags & Block::kPulledAlongPath) {
            PathStep along{h, block_->pathSpeed};
            const float water = (terrain_ ? terrain_->waterLevel : 0) - parent_.position[2];
            if (block_->flags & kStartOnWater) {
                along.height = &water;
            }
            pullAlongPath(path(), own_, along, p.life, p.age, p.position, p.velocity);
        } else {
            for (std::size_t i = 0; i < 3; ++i) {
                p.position[i] += p.velocity[i] * h;
            }
        }
        for (std::size_t i = 0; i < 3; ++i) {
            p.velocity[i] += acceleration_[i] * h;
        }
        if (block_->flags & Block::kWanderEach) {
            Vec3 force{};
            for (std::size_t k = 0; k < p.pulls.size(); ++k) {
                p.pulls[k].timer -= h;
                if (p.pulls[k].timer < 0) {
                    choosePull(p.pulls[k], block_->wander[k]);
                }
                addForce(p.pulls[k], force);
            }
            for (std::size_t i = 0; i < 3; ++i) {
                p.velocity[i] += force[i] * h;
            }
        }
        if (block_->flags & Block::kAttractor) {
            Vec3 force{};
            if (!addPull(block_->attractors, attractorPoints_, p.position, force)) {
                return false;
            }
            for (std::size_t i = 0; i < 3; ++i) {
                p.velocity[i] += force[i] * h;
            }
        }
        const float keep = 1 - h * drag;
        for (float& v : p.velocity) {
            v *= keep;
        }
        if (!block_->colliders.empty() && !meetColliders(p, from)) {
            return false;
        }
        if (terrain_ && (block_->flags & kTerrainFlags) && !meetTerrain(p, h)) {
            return false;
        }
        seconds -= h;
    }
    return true;
}

// One small step's meeting with the terrain. False when the particle dies of it.
bool MetaParticleEmitter::meetTerrain(Particle& p, float seconds) {
    const Block& b = *block_;
    const auto& t = b.terrain;
    const TerrainMeeting meeting{t[0], t[1], t[2], t[3], t[4], t[5], t[6]};
    Vec3 w = toWorld(p.position);
    if ((b.flags & kStayInside) && !terrain_->holds(w[0], w[1])) {
        return false;
    }
    if (b.flags & kAvoidShallows) {
        Vec3 force{};
        if (!pushFromGround(*terrain_, meeting, toWorld(pointAhead(meeting, p.position, p.velocity)), seconds, parent_.rotation, force)) {
            return false;
        }
        if (force != Vec3{}) {
            if (b.flags & Block::kWanderEach) {
                // It turns its first pull's heading instead of being pushed.
                Pull& pull = p.pulls[0];
                if (pull.flatStrength > kLeastPull) {
                    pull.yaw = std::atan2(std::sin(pull.yaw) + force[1] / pull.flatStrength, std::cos(pull.yaw) + force[0] / pull.flatStrength);
                }
                if (pull.upwardStrength > kLeastPull) {
                    diag::warnOnce("effects: metaparticles steering their climb from the ground aren't played yet (" + b.effect + ")");
                }
            } else {
                for (std::size_t i = 0; i < 3; ++i) {
                    p.velocity[i] += force[i];
                }
            }
        }
    }
    if (b.flags & (kStayAboveGround | kPinned)) {
        const float ground = terrain_->height(w[0], w[1]);
        if (!terrainEffect_.empty() && meeting.bounce != 0 && w[2] < ground) {
            playTerrainEffect({w[0], w[1], ground});
        }
        const bool comesUp = (b.flags & kStayAboveGround) && (w[2] < ground || (b.flags & kOnGround));
        if (comesUp || (b.flags & kPinned)) {
            w[2] = ground;
            p.position = fromWorld(w);
        }
        if (comesUp) {
            return meetGround(*terrain_, meeting, w, parent_.rotation, [this] { return random(0, 1); }, p.velocity);
        }
    }
    return true;
}

void MetaParticleEmitter::setPath(std::span<const Vec3> points) {
    path_.clear();
    const float speed = block_->speed[0];
    if (!(speed > 0) || !std::all_of(points.begin(), points.end(), [](const Vec3& p) { return finite(p); })) {
        return;
    }
    const auto between = [](const Vec3& a, const Vec3& b) { return Vec3{b[0] - a[0], b[1] - a[1], b[2] - a[2]}; };
    float time = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        // It passes each point heading from the point before to the one after.
        const Vec3 heading = between(points[i > 0 ? i - 1 : i], points[std::min(i + 1, points.size() - 1)]);
        const float length = std::sqrt(lengthSquared(heading));
        effects::PathPoint p;
        p.position = points[i];
        if (length > 1e-6f) {
            p.velocity = {heading[0] * speed / length, heading[1] * speed / length, heading[2] * speed / length};
        }
        if (i > 0) {
            time += std::sqrt(lengthSquared(between(points[i - 1], points[i]))) / speed;
        }
        p.time = time;
        path_.push_back(p);
    }
}

// Puts a particle on its path for its age, on the smooth curve between the two points around it, which meets
// each point's position and velocity. The first stretch starts in the middle of the spawn box, moving along the
// middle of the direction box at the lowest speed. The path moves with the effect. False when the age is past the
// path's end.
bool MetaParticleEmitter::followPath(Particle& p) const {
    const auto& path = this->path();
    if (path.empty()) {
        return true;
    }
    std::size_t next = 0;
    while (next + 1 < path.size() && path[next].time <= p.age) {
        ++next;
    }
    const effects::PathPoint& to = path[next];
    float end = to.time;
    if (end == 0) {
        end = p.life;
    } else if (end < p.age) {
        return false;
    }
    effects::PathPoint from;
    if (next > 0) {
        from = path[next - 1];
    } else {
        for (std::size_t i = 0; i < 3; ++i) {
            from.position[i] = (block_->spawnLow[i] + block_->spawnHigh[i]) * 0.5f;
            from.velocity[i] = (block_->directionLow[i] + block_->directionHigh[i]) * 0.5f * block_->speed[0];
        }
    }
    const float span = end - from.time;
    if (!(span > 1e-6f)) {
        return true;
    }
    const effects::PathPoint now = between(from, to, span, (p.age - from.time) / span);
    p.position = placed(now.position, own_);
    p.velocity = pathVelocity(now.velocity, own_);
    return true;
}

// Ends a dead particle's effect. The effect of a particle that died in a soft stop is watched until it ends, and the
// block's effect with "_death" after its name plays where it died.
void MetaParticleEmitter::finish(Particle& p) {
    if (passOn(p)) {
        return;
    }
    if (p.effect) {
        p.effect->stop(hardStopped_);
        if (!hardStopped_ && p.effect->running()) {
            dying_.push_back(p.effect);
        }
        p.effect.reset();
    }
    if (hardStopped_) {
        return;
    }
    playAt(block_->effect + "_death", p.position);
}

// Plays an effect at a place, if there is one of that name, and watches it until it ends.
void MetaParticleEmitter::playAt(const std::string& name, const Vec3& position) {
    if (!player_.knows(name)) {
        return;
    }
    if (const auto effect = player_.createInside(name, nesting_ + 1)) {
        effect->setHidden(hidden_);
        effect->placeIn(EmitterPlace::at(position), parent_);
        effect->start(false);
        dying_.push_back(effect);
    }
}

void MetaParticleEmitter::findTerrainEffect() {
    terrainEffect_.clear();
    if ((block_->flags & (kStayAboveGround | kAvoidShallows | kPinned)) == kStayAboveGround && player_.knows(block_->effect + "_terrain")) {
        terrainEffect_ = block_->effect + "_terrain";
    }
}

void MetaParticleEmitter::playTerrainEffect(const Vec3& ground) {
    if (hidden_) {
        return;
    }
    if (const auto effect = player_.createInside(terrainEffect_, nesting_ + 1)) {
        effect->placeIn(EmitterPlace::at(fromWorld(ground)), parent_);
        effect->start(false);
    }
}

// Keeps the count alive, replacing the dead, with no aging and no say for the rate.
void MetaParticleEmitter::hold(float seconds) {
    clock_ += seconds * clockRate_;
    if (clock_ < cycle_) {
        return;
    }
    for (std::int64_t missing = wholeCount(block_->count.at(0)) - static_cast<std::int64_t>(particles_.size()); missing > 0; --missing) {
        if (!spawn(0)) {
            return;
        }
    }
}

// Makes the count at the start of every cycle, each one as old as the cycle is late.
void MetaParticleEmitter::burst(float seconds) {
    clock_ += seconds * clockRate_;
    if (clock_ < cycle_) {
        return;
    }
    const std::int64_t count = wholeCount(block_->count.at(0) * rateByDetail_);
    do {
        const float late = static_cast<float>(clock_ - cycle_) * block_->interval;
        if (late < block_->life[1]) {
            for (std::int64_t i = 0; i < count; ++i) {
                if (!spawn(late)) {
                    break;
                }
            }
        }
        ++cycle_;
        if (block_->burstLimit != 0 && block_->burstLimit <= cycle_) {
            stop(false);
            return;
        }
        if (block_->gap[0] >= 0) {
            clock_ -= static_cast<double>(random(block_->gap[0], block_->gap[1])) * clockRate_;
            if (clock_ < cycle_) {
                wait_ = static_cast<float>(cycle_ - clock_) * block_->interval;
                clock_ = cycle_;
                return;
            }
        }
    } while (static_cast<double>(cycle_) <= clock_ && --budget_ > 0);
}

// Makes particles at a rate that follows the count curve over a cycle, in steps of at most 1/15 second.
void MetaParticleEmitter::flow(float seconds) {
    const Block& b = *block_;
    float rate = rateByDetail_;
    const float s = own_.scale;
    if (b.flags & Block::kScaleWithSize) {
        rate *= s;
    } else if (b.flags & Block::kScaleWithArea) {
        rate *= s * s;
    } else if (b.flags & Block::kScaleWithVolume) {
        rate *= s * s * s;
    }
    bool gapping = false;
    while (seconds > 0 && --budget_ > 0) {
        float h = std::min(seconds, kLongestStep);
        clock_ += static_cast<double>(h) * clockRate_;
        if (clock_ > static_cast<double>(cycle_) + 1) {
            ++cycle_;
            if (b.burstLimit != 0 && cycle_ == b.burstLimit) {
                if (!(b.flags & Block::kSustain)) {
                    stop(false);
                    return;
                }
                cycle_ = b.burstLimit - 1;
                clock_ = static_cast<float>(b.burstLimit) - 1e-6f;
            } else if (b.gap[0] >= 0) {
                gapping = true;
                h -= static_cast<float>(clock_ - cycle_) * b.interval;
                clock_ = cycle_;
            }
        }
        owed_ += b.count.at(static_cast<float>(clock_ - cycle_)) * h * rate;
        const float whole = std::floor(owed_);
        owed_ -= whole;
        const auto count = static_cast<std::int64_t>(std::clamp(whole, 0.0f, static_cast<float>(kMostParticles)));
        if (count > 0) {
            const float apart = h / static_cast<float>(count);
            float age = seconds;
            for (std::int64_t i = 0; i < count; ++i) {
                if (!spawn(age)) {
                    break;
                }
                age -= apart;
            }
        }
        seconds -= h;
        if (gapping) {
            gapping = false;
            seconds -= random(b.gap[0], b.gap[1]);
            if (seconds < 0) {
                wait_ = -seconds;
                return;
            }
        }
    }
}

void MetaParticleEmitter::emit(float seconds) {
    if (stopping_ || fed_) {
        return;
    }
    if (wait_ > 0) {
        wait_ -= seconds;
        if (wait_ > 0) {
            return;
        }
        seconds = -wait_;
    }
    if (block_->prewarm > 0) {
        seconds = std::min(seconds, block_->prewarm - 0.01f);
    }
    if (block_->flags & Block::kHoldCount) {
        hold(seconds);
    } else if (block_->flags & Block::kBursts) {
        burst(seconds);
    } else {
        flow(seconds);
    }
}

// The rotation with one axis along the unit direction `d`: x with y level, y with x level, or z with whichever of the
// other two that keeps level. A particle at rest has no direction, and the original's turn for z is then not a number, so it
// stays unturned here.
std::array<float, 9> MetaParticleEmitter::rotationAlong(const Vec3& d) const {
    const auto columns = [](const Vec3& x, const Vec3& y, const Vec3& z) {
        return std::array<float, 9>{x[0], y[0], z[0], x[1], y[1], z[1], x[2], y[2], z[2]};
    };
    if (block_->alignment == kAlignZ) {
        const bool alongX = std::abs(d[1]) < std::abs(d[0]);
        const float level = alongX ? std::hypot(d[0], d[2]) : std::hypot(d[1], d[2]);
        if (level == 0) {
            return {1, 0, 0, 0, 1, 0, 0, 0, 1};
        }
        if (alongX) {
            const Vec3 x{d[2] / level, 0, -d[0] / level};
            return columns(x, cross(d, x), d);
        }
        const Vec3 y{0, d[2] / level, -d[1] / level};
        return columns(cross(y, d), y, d);
    }
    const float flat = std::hypot(d[0], d[1]);
    if (block_->alignment == kAlignX) {
        if (flat == 0) {
            return columns(d, {1, 0, 0}, {0, 1, 0});
        }
        const Vec3 y{-d[1] / flat, d[0] / flat, 0};
        return columns(d, y, cross(d, y));
    }
    if (flat == 0) {
        return columns({0, 1, 0}, d, {1, 0, 0});
    }
    const Vec3 x{d[1] / flat, -d[0] / flat, 0};
    return columns(x, d, cross(x, d));
}

// Turns a particle's effect along its flight. With smoothing it only turns about the vertical, easing toward its heading
// by a share of the way each update (not each second).
void MetaParticleEmitter::alignAlongFlight(Particle& p, std::array<float, 9>& r) const {
    Vec3 d = p.velocity;
    if (const float length = std::sqrt(lengthSquared(d)); length > 0) {
        d = {d[0] / length, d[1] / length, d[2] / length};
    }
    r = rotationAlong(d);
    if (!(block_->alignSmoothing > 0)) {
        return;
    }
    const float toward = std::atan2(r[3], r[0]) / kTwoPi;
    float& turn = p.alignTurn;
    if (turn == kNoAlignTurn) {
        turn = toward;
    } else {
        if (toward - turn > 0.5f) {
            turn += 1;
        } else if (toward - turn < -0.5f) {
            turn -= 1;
        }
        turn += (toward - turn) / block_->alignSmoothing * kAlignEase;
        if (turn > 0.5f) {
            turn -= 1;
        } else if (turn < -0.5f) {
            turn += 1;
        }
    }
    r = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    turnAboutVertical(r, kTwoPi * turn);
}

// Each living particle's effect goes where the particle is, turned and sized for its age.
void MetaParticleEmitter::moveEffects() {
    for (Particle& p : particles_) {
        if (!p.effect || !p.effect->running()) {
            continue;
        }
        const float t = p.age / p.life;
        EmitterPlace at;
        at.position = p.position;
        addScrew(block_->screw, own_.position, at.position);
        addWaves(block_->waves, static_cast<float>(block_->interval * played_), own_.position, at.position);
        at.scale = block_->size.at(t) * p.size;
        if (block_->alignment >= kAlignX && block_->alignment <= kAlignZ) {
            alignAlongFlight(p, at.rotation);
        } else {
            turnAboutVertical(at.rotation, kTwoPi * p.heading);
        }
        turnAboutVertical(at.rotation, block_->rotation.at(t) * p.rotation * kTwoPi);
        const Vec3 colour = colourAt(block_->colours, t);
        p.effect->setMessages(block_->alpha.at(t) * alpha_ * p.alpha, {colour[0] * p.colour[0], colour[1] * p.colour[1], colour[2] * p.colour[2]});
        p.effect->placeIn(at, parent_);
    }
    // A dead particle's effect stays where the particle was, inside the emitter as it moves, as a
    // thought balloon stays over a Sim's bending head after its rise ends.
    for (const auto& effect : dying_) {
        effect->moveParent(parent_);
    }
}

void MetaParticleEmitter::update(float seconds, const EffectConditions& conditions) {
    if (!running_ || !playable_) {
        return;
    }
    if (prewarmNext_) {
        seconds += block_->prewarm;
        prewarmNext_ = false;
    }
    budget_ = kMostStepsAnUpdate;
    played_ += seconds;
    terrain_ = conditions.terrain;
    surfaces_ = conditions.surfaces;
    for (std::size_t i = 0; i < 3; ++i) {
        acceleration_[i] = block_->gravity[i] + conditions.wind[i] * block_->windShare;
    }
    if (block_->flags & Block::kAttractor) {
        placeAttractors(block_->attractors, own_, attractorPoints_);
    }
    if (block_->flags & Block::kWanderAll) {
        for (const Pull& pull : sharedPulls_) {
            addForce(pull, acceleration_);
        }
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < particles_.size(); ++i) {
        if (step(particles_[i], seconds)) {
            if (kept != i) {
                particles_[kept] = std::move(particles_[i]);
            }
            ++kept;
        } else {
            finish(particles_[i]);
        }
    }
    particles_.resize(kept);

    if (seconds > 0) {
        emit(seconds);
    }
    moveEffects();
    std::erase_if(dying_, [](const std::shared_ptr<PlayingEffect>& effect) { return !effect->running(); });
    if (stopping_ && particles_.empty()) {
        // BUGFIX: the original counts a particle passed on as still here, so the last one never stops the next part.
        stopNext(false);
    }
    if (stopping_ && particles_.empty() && dying_.empty()) {
        running_ = false;
        return;
    }
    if (block_->flags & Block::kWanderAll) {
        for (std::size_t k = 0; k < sharedPulls_.size(); ++k) {
            sharedPulls_[k].timer -= seconds;
            for (int changes = 0; sharedPulls_[k].timer < 0 && changes < 1000; ++changes) {
                choosePull(sharedPulls_[k], block_->wander[k]);
            }
        }
    }
}

} // namespace ts2::scene
