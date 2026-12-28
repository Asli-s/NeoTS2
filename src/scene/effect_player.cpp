#include "scene/effect_player.hpp"

#include "diag/log.hpp"
#include "scene/effect_collision.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ts2::scene {

namespace {

using effects::Component;
using effects::VisualEffect;

// Limits that keep a broken file from taking over the game. A chain of effects naming each other would
// otherwise grow without end. The game's own files stay far below both.
constexpr int kMostNesting = 16;
constexpr std::size_t kMostEffects = 20000;

// A change to these state bits starts the parts it brings with a prewarm, as they should look long started.
constexpr std::uint32_t kPrewarmedState = 0x80800;

// Effects placed by something this player doesn't do yet: applyCursor and clampScreenSize.
constexpr std::uint32_t kNotPlaced = VisualEffect::kApplyCursor | VisualEffect::kClampScreenSize;

// These are placed anew every update, as the camera moves.
constexpr std::uint32_t kFollowsCamera = VisualEffect::kViewRelative | VisualEffect::kCameraFacing | VisualEffect::kCameraAttached;

constexpr std::array<float, 9> kNoTurn{1, 0, 0, 0, 1, 0, 0, 0, 1};

constexpr std::uint8_t kSkyboxScreen = 5;  // a screen block's mode 5, the skybox

std::array<float, 9> product(const std::array<float, 9>& a, const std::array<float, 9>& b) {
    std::array<float, 9> out{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            out[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
        }
    }
    return out;
}

// `own`, which is placed inside `parent`, in the parent's own space.
EmitterPlace inside(const EmitterPlace& parent, const EmitterPlace& own) {
    EmitterPlace out;
    const auto& r = parent.rotation;
    const float x = own.position[0] * parent.scale, y = own.position[1] * parent.scale, z = own.position[2] * parent.scale;
    out.position = {x * r[0] + y * r[1] + z * r[2] + parent.position[0], x * r[3] + y * r[4] + z * r[5] + parent.position[1],
                    x * r[6] + y * r[7] + z * r[8] + parent.position[2]};
    out.rotation = product(r, own.rotation);
    out.scale = parent.scale * own.scale;
    return out;
}

// Whether a decal looks the same all its life, with no random factors and its texture laid once.
bool unchanging(const effects::DecalBlock& d) {
    using Block = effects::DecalBlock;
    const auto constant = [](const effects::Curve& c) {
        return std::all_of(c.values.begin(), c.values.end(), [&](float v) { return std::isfinite(v) && v == c.values.front(); });
    };
    return (d.draw == Block::Draw::Decal || d.draw == Block::Draw::Behind) && (d.flags & ~Block::kStatic) == 0 &&
           d.lifeMode == Block::Life::Loops && !d.texture.empty() && !d.size.values.empty() && constant(d.rotation) && constant(d.size) && constant(d.alpha) &&
           constant(d.aspect) && d.colours.size() <= 1 &&
           std::ranges::all_of(d.colours, [](const auto& c) { return std::isfinite(c[0] + c[1] + c[2]); }) && !(d.alphaVary > 0) && !(d.sizeVary > 0) && !(d.rotationVary > 0);
}

EmitterPlace placeOf(const Component& c) {
    EmitterPlace out;
    out.rotation = c.orientation;
    out.scale = c.scale;
    out.position = c.offset;
    return out;
}

float between(const std::array<float, 2>& range, float share) { return range[0] + (range[1] - range[0]) * share; }

// True when a part may play at this level of detail and in this state.
bool allowed(const Component& c, int detail, std::uint32_t state) {
    return detail >= c.lowestDetail && detail < c.detailEnd && (state & c.stateMask) == c.state;
}

struct LastStage {
    std::shared_ptr<ParticleEmitter> emitter;
    std::shared_ptr<MetaParticleEmitter> meta;

    void add(const EffectPart& part) {
        const std::uint32_t flags = part.component->flags;
        if (part.child) {
            return;
        }
        if (flags & Component::kStage) {
            if (emitter && part.emitter) {
                emitter->setNext(part.emitter);
            } else if (meta && part.meta) {
                meta->setNext(part.meta);
            }
        }
        const bool continues = (flags & Component::kStage) && !(flags & Component::kLastStage);
        emitter = continues ? part.emitter : nullptr;
        meta = continues ? part.meta : nullptr;
    }
};

} // namespace

PlayingEffect::PlayingEffect(EffectPlayer& player, std::string name, const effects::VisualEffect* record, int nesting)
    : player_(&player), name_(std::move(name)), record_(record), nesting_(nesting) {}

PlayingEffect::~PlayingEffect() = default;

void PlayingEffect::start(bool prewarm) {
    if (!record_) {
        return;
    }
    for (EffectPart& part : parts_) {
        part.start(prewarm);
    }
    if (!running_ && switched_ && player_) {
        switchOwnParts(0);
        switched_ = false;
        state_ = -1;
    }
    running_ = true;
    stopping_ = false;
    placedSinceStart_ = false;
}

void PlayingEffect::stop(bool hard) {
    if (!record_) {
        return;
    }
    if (record_->flags & VisualEffect::kHardStop) {
        hard = true;
    }
    for (EffectPart& part : parts_) {
        part.stop(hard);
    }
    if (hard) {
        running_ = false;
        stopping_ = false;
    } else {
        stopping_ = true;
    }
}

void PlayingEffect::placeIn(const EmitterPlace& own, const EmitterPlace& parent) {
    if (!record_ || !player_) {
        return;
    }
    const std::uint32_t flags = record_->flags;
    if ((flags & VisualEffect::kDetach) && placedSinceStart_ && running_) {
        return;
    }
    ownGiven_ = own;
    parentGiven_ = parent;
    own_ = own;
    parent_ = parent;
    if ((flags & VisualEffect::kCameraAttached) && player_->hasCamera_) {
        own_ = player_->cameraPlace();
    }
    if (flags & VisualEffect::kIgnoreScale) {
        own_.scale = 1;
        parent_.scale = 1;
    }
    if (flags & VisualEffect::kIgnoreOrientation) {
        own_.rotation = kNoTurn;
        parent_.rotation = kNoTurn;
    }
    if (sizeByDetail_[0] >= 0) {
        // Grows about its own place.
        const float s = between(sizeByDetail_, player_->detailShare_);
        parent_.scale *= s;
        for (std::size_t i = 0; i < 3; ++i) {
            parent_.position[i] += own_.position[i] - s * own_.position[i];
        }
    }
    if (flags & VisualEffect::kOrientZPole) {
        // Keeps only its turn about the vertical.
        const float a = own_.rotation[0], b = own_.rotation[3];
        const float length = std::sqrt(a * a + b * b);
        own_.rotation = kNoTurn;
        if (length > 0) {
            own_.rotation[0] = own_.rotation[4] = a / length;
            own_.rotation[3] = b / length;
            own_.rotation[1] = -b / length;
        }
    }
    if (flags & VisualEffect::kRigid) {
        parent_ = inside(parent_, own_);
        own_ = EmitterPlace{};
    }
    if ((flags & VisualEffect::kViewRelative) && player_->hasCamera_) {
        // Turns the parent about the point where the effect stands (its own place inside the parent),
        // so turning never moves it. cameraFacing points x at the camera with z up, and viewRelative
        // alone turns about the vertical with the camera.
        const std::array<float, 3> pivot = inside(parent_, own_).position;
        std::array<float, 9> turn = kNoTurn;
        if (flags & VisualEffect::kCameraFacing) {
            std::array<float, 3> n{player_->eye_[0] - pivot[0], player_->eye_[1] - pivot[1], player_->eye_[2] - pivot[2]};
            const float nLength = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (nLength > 0) {
                for (float& v : n) {
                    v /= nLength;
                }
            }
            const auto& up = player_->up_;
            std::array<float, 3> side{up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};
            const float length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
            std::array<float, 3> top{0, 1, 0};
            if (length > 0) {
                for (float& v : side) {
                    v /= length;
                }
                top = {n[1] * side[2] - n[2] * side[1], n[2] * side[0] - n[0] * side[2], n[0] * side[1] - n[1] * side[0]};
            } else {
                side = {1, 0, 0};
            }
            turn = {n[0], side[0], top[0], n[1], side[1], top[1], n[2], side[2], top[2]};
        } else {
            const float angle = std::atan2(player_->forward_[1], player_->forward_[0]);
            turn[0] = turn[4] = std::cos(angle);
            turn[3] = std::sin(angle);
            turn[1] = -turn[3];
        }
        parent_.rotation = product(turn, parent_.rotation);
        const std::array<float, 3> d{parent_.position[0] - pivot[0], parent_.position[1] - pivot[1], parent_.position[2] - pivot[2]};
        for (std::size_t i = 0; i < 3; ++i) {
            parent_.position[i] = pivot[i] + turn[3 * i] * d[0] + turn[3 * i + 1] * d[1] + turn[3 * i + 2] * d[2];
        }
    }
    for (EffectPart& part : parts_) {
        part.setPlace(inside(own_, placeOf(*part.component)), parent_);
    }
    placedSinceStart_ = true;
}

void PlayingEffect::setHidden(bool hidden) {
    hidden_ = hidden;
    for (EffectPart& part : parts_) {
        if (part.child) {
            part.child->setHidden(hidden);
        } else if (part.meta) {
            part.meta->setHidden(hidden);
        } else if (part.sequence) {
            part.sequence->setHidden(hidden);
        }
    }
}

void EffectPart::setPicture(const std::string& name) {
    if (component->flags & Component::kIgnoreParams) {
        return;
    }
    if (child) {
        child->setPicture(name);
    } else if (emitter) {
        emitter->setPicture(name);
    } else if (meta) {
        meta->setPicture(name);
    }
}

void EffectPart::setFirstFrame(int frame) {
    if (component->flags & Component::kIgnoreParams) {
        return;
    }
    if (child) {
        child->setFirstFrame(frame);
    } else if (emitter) {
        emitter->setFirstFrame(frame);
    } else if (meta) {
        meta->setFirstFrame(frame);
    }
}

void EffectPart::setPath(const std::vector<std::array<float, 3>>& points) {
    if (component->flags & Component::kIgnoreParams) {
        return;
    }
    if (child) {
        child->setPath(points);
    } else if (meta) {
        meta->setPath(points);
    }
}

void PlayingEffect::setPicture(const std::string& name) {
    if (!record_ || (record_->flags & VisualEffect::kIgnoreParams)) {
        return;
    }
    picture_ = name;
    for (EffectPart& part : parts_) {
        part.setPicture(name);
    }
}

void PlayingEffect::setFirstFrame(int frame) {
    if (!record_ || (record_->flags & VisualEffect::kIgnoreParams)) {
        return;
    }
    firstFrame_ = frame;
    for (EffectPart& part : parts_) {
        part.setFirstFrame(frame);
    }
}

void PlayingEffect::setPath(std::vector<std::array<float, 3>> points) {
    if (!record_ || (record_->flags & VisualEffect::kIgnoreParams)) {
        return;
    }
    path_ = std::move(points);
    for (EffectPart& part : parts_) {
        part.setPath(path_);
    }
}

void PlayingEffect::setState(int state) {
    if (!record_ || !player_ || state < 0 || (record_->flags & VisualEffect::kIgnoreParams)) {
        return;
    }
    state_ = state;
    switchParts(state);
}

void PlayingEffect::switchParts(int state) {
    for (EffectPart& part : parts_) {
        if (part.child && !(part.component->flags & Component::kIgnoreParams)) {
            part.child->setState(state);
        }
    }
    switchOwnParts(state);
}

void PlayingEffect::switchOwnParts(int state) {
    for (EffectPart& part : parts_) {
        if (!part.child && static_cast<std::size_t>(state) < part.states.size()) {
            player_->switchPart(part, static_cast<std::size_t>(state));
            switched_ = switched_ || state > 0;
        }
    }
}

void PlayingEffect::setMessages(float alpha, const std::array<float, 3>& colour) {
    if (!record_ || (record_->flags & VisualEffect::kIgnoreParams)) {
        return;
    }
    messageAlpha_ = alpha;
    messageColour_ = colour;
    for (EffectPart& part : parts_) {
        if (part.component->flags & Component::kIgnoreParams) {
            continue;
        }
        if (part.child) {
            part.child->setMessages(alpha, colour);
        } else if (part.meta) {
            part.meta->setAlpha(alpha);
        } else if (part.model) {
            part.setModelMessages(alpha, colour);
        } else if (part.decal) {
            part.modelColour = {colour[0], colour[1], colour[2], alpha};
        }
    }
}

void PlayingEffect::update(float seconds) {
    if (record_ && (record_->flags & kFollowsCamera)) {
        placeIn(ownGiven_, parentGiven_);
    }
    for (EffectPart& part : parts_) {
        if (!part.running()) {
            continue;
        }
        const float scaled = seconds * part.component->timeScale;
        if (part.child) {
            part.child->update(scaled);
        } else if (part.emitter) {
            const bool messages = !(part.component->flags & Component::kIgnoreParams);
            player_->updateParticles(part, scaled, messages ? messageAlpha_ : 1, messages ? messageColour_ : std::array<float, 3>{1, 1, 1});
        } else if (part.meta) {
            part.meta->update(scaled, player_->conditions_);
        } else if (part.sequence) {
            part.sequence->update(scaled);
        } else if (part.water) {
            player_->updateSplash(part, scaled);
        } else if (part.sound) {
            part.sound->update(scaled, part.parent.position);
        } else if (part.shake) {
            part.shake->update(scaled);
            if (part.shake->running()) {
                player_->viewShift_ = part.shake->shift();
            }
        } else if (part.camera) {
            part.camera->update(scaled);
        } else if (part.fade) {
            // A fade's own length has the part's time scale in it already.
            part.fadeSeconds += static_cast<double>(seconds);
            part.fading = !part.fade->over(part.fadeSeconds);
            if (part.fading) {
                player_->heldStrength_ = std::max(player_->heldStrength_, part.fade->at(part.fadeSeconds));
            }
        }
    }
}

// True when nothing is left to play. Parts with the ignoreLength keyword don't count, and an effect
// with the noAutoStop keyword goes on until it is told to stop.
bool PlayingEffect::finished() {
    if (!running_ || !record_) {
        return true;
    }
    if (!stopping_ && (record_->flags & VisualEffect::kNoAutoStop)) {
        return false;
    }
    for (const EffectPart& part : parts_) {
        if (!(part.component->flags & Component::kIgnoreLength) && part.running()) {
            return false;
        }
    }
    stop(true);
    return true;
}

void EffectPart::start(bool prewarm) {
    if (emitter) {
        emitter->start(prewarm);
    } else if (meta) {
        meta->start(prewarm);
    } else if (sequence) {
        sequence->start(prewarm);
    } else if (sound) {
        sound->start();
    } else if (shake) {
        shake->start();
    } else if (camera) {
        camera->start();
    } else if (fade) {
        fading = true;
        fadeSeconds = 0;
    } else if (child) {
        child->start(prewarm);
    } else if (model) {
        modelShown = true;
    } else if (decal) {
        decalShown = true;
    } else if (water && !splashing) {
        splashing = true;
        splashClock = 0;
    }
}

void EffectPart::stop(bool hard) {
    if (emitter) {
        emitter->stop(hard);
    } else if (meta) {
        meta->stop(hard);
    } else if (sequence) {
        sequence->stop(hard);
    } else if (sound) {
        sound->stop(hard);
    } else if (shake) {
        shake->stop();
    } else if (camera) {
        camera->stop();
    } else if (fade) {
        fading = false;
    } else if (child) {
        child->stop(hard);
    } else if (model) {
        // Soft or hard, a model goes at once.
        modelShown = false;
    } else if (decal) {
        decalShown = false;
    } else {
        splashing = false;
    }
}

bool EffectPart::running() const {
    if (emitter) {
        return emitter->running();
    }
    if (meta) {
        return meta->running();
    }
    if (sequence) {
        return sequence->running();
    }
    if (sound) {
        return sound->running();
    }
    if (shake) {
        return shake->running();
    }
    if (camera) {
        return camera->running();
    }
    if (fade) {
        return fading;
    }
    if (model) {
        return modelShown;
    }
    if (decal) {
        return decalShown;
    }
    if (water) {
        return splashing;
    }
    return child && child->running();
}

void EffectPart::setPlace(const EmitterPlace& own, const EmitterPlace& parentPlace) {
    if (emitter) {
        emitter->place(own, parentPlace);
        parent = parentPlace;
    } else if (meta) {
        meta->place(own, parentPlace);
    } else if (sequence) {
        sequence->place(own, parentPlace);
    } else if (camera) {
        camera->place(inside(parentPlace, own), parentPlace.rotation);
    } else if (child) {
        child->placeIn(own, parentPlace);
    } else if (model || decal || water || sound) {
        parent = inside(parentPlace, own);
    }
}

void EffectPart::setModelMessages(float messageAlpha, const std::array<float, 3>& colour) {
    modelColour = {model->colour[0] * colour[0], model->colour[1] * colour[1], model->colour[2] * colour[2], model->alpha * messageAlpha};
}

EffectSequence::EffectSequence(const effects::SequenceBlock& block, EffectPlayer& player, std::uint32_t seed, int nesting)
    : block_(block), player_(player), nesting_(nesting), randomState_(seed == 0 ? 1 : seed) {}

float EffectSequence::random(float low, float high) {
    randomState_ ^= randomState_ << 13;
    randomState_ ^= randomState_ >> 17;
    randomState_ ^= randomState_ << 5;
    return low + (high - low) * (static_cast<float>(randomState_ - 1) / 4294967296.0f);
}

void EffectSequence::start(bool prewarm) {
    if (block_.items.empty()) {
        running_ = false;
        return;
    }
    running_ = true;
    if (!prewarm || fresh_) {
        time_ = 0;
        item_ = 0;
        endTime_ = 0;
        untilEffectEnds_ = false;
    }
    fresh_ = false;
}

void EffectSequence::stop(bool hard) {
    if (current_) {
        current_->stop(hard);
        current_.reset();
    }
    if (hard) {
        for (const auto& effect : kept_) {
            if (effect->running()) {
                effect->stop(true);
            }
        }
        kept_.clear();
    }
    running_ = false;
}

void EffectSequence::setHidden(bool hidden) {
    hidden_ = hidden;
    if (current_) {
        current_->setHidden(hidden);
    }
    for (const auto& effect : kept_) {
        effect->setHidden(hidden);
    }
}

void EffectSequence::place(const EmitterPlace& own, const EmitterPlace& parent) {
    own_ = own;
    parent_ = parent;
    if (current_) {
        current_->placeIn(own, parent);
    }
}

// When an item's time is up the next one starts. An item with a negative range lasts until its effect ends.
void EffectSequence::update(float seconds) {
    const auto dropEnded = [this] { std::erase_if(kept_, [](const std::shared_ptr<PlayingEffect>& effect) { return !effect->running(); }); };
    if (!running_) {
        dropEnded();
        return;
    }
    time_ += seconds;
    if (untilEffectEnds_) {
        endTime_ = time_;
        if (current_ && current_->running()) {
            return;
        }
    } else if (time_ < endTime_) {
        return;
    }
    if (endTime_ > 0) {
        ++item_;
        if (item_ >= block_.items.size()) {
            if (!(block_.flags & effects::SequenceBlock::kLoops)) {
                stop((block_.flags & effects::SequenceBlock::kLetFinish) != 0);
                return;
            }
            item_ = 0;
        }
        if (current_ && current_->running()) {
            const bool keepPlaying = (block_.flags & effects::SequenceBlock::kKeepPlaying) != 0;
            if (!keepPlaying) {
                current_->stop(false);
            }
            if (keepPlaying || !(block_.flags & effects::SequenceBlock::kLetFinish)) {
                kept_.push_back(current_);
                dropEnded();
            }
            current_.reset();
        }
    }
    const effects::SequenceBlock::Item& item = block_.items[item_];
    if (item.range[0] < 0) {
        untilEffectEnds_ = true;
    } else {
        untilEffectEnds_ = false;
        endTime_ += random(item.range[0], item.range[1]);
    }
    if (!item.effect.empty()) {
        current_.reset();
        if (player_.knows(item.effect)) {
            current_ = player_.createInside(item.effect, nesting_ + 1);
        }
        if (current_) {
            current_->setHidden(hidden_);
            current_->placeIn(own_, parent_);
            current_->start((block_.flags & effects::SequenceBlock::kStartsPrewarmed) != 0);
        }
    }
}

EffectPlayer::EffectPlayer(const effects::File& file, std::uint32_t seed) : file_(file), randomState_(seed == 0 ? 1 : seed) {}

EffectPlayer::~EffectPlayer() {
    for (const auto& effect : effects_) {
        effect->player_ = nullptr;
    }
}

std::uint32_t EffectPlayer::randomBits() {
    randomState_ ^= randomState_ << 13;
    randomState_ ^= randomState_ >> 17;
    randomState_ ^= randomState_ << 5;
    return randomState_;
}

std::shared_ptr<PlayingEffect> EffectPlayer::make(std::string_view name, int nesting) {
    if (effectCount() >= kMostEffects) {
        diag::warnOnce("effects: reached the most effects that may play at once");
        return nullptr;
    }
    const VisualEffect* record = file_.find(name, level_);
    // The effects that hang on the camera say applyCursor too, which changes nothing about them.
    if (record && (record->flags & kNotPlaced) && !(record->flags & VisualEffect::kCameraAttached)) {
        diag::warnOnce("effects: an effect placed by the cursor plays where it was put (" + std::string(name) + ")");
    }
    std::shared_ptr<PlayingEffect> effect(new PlayingEffect(*this, std::string(name), record, nesting));
    effects_.push_back(effect);
    rebuild(*effect, true, 0);
    return effect;
}

std::shared_ptr<PlayingEffect> EffectPlayer::create(std::string_view name) {
    if (!knows(name)) {
        return nullptr;
    }
    return make(name, 0);
}

std::shared_ptr<PlayingEffect> EffectPlayer::createInside(std::string_view name, int nesting) {
    if (nesting > kMostNesting) {
        diag::warnOnce("effects: effects inside effects go too deep (" + std::string(name) + ")");
        return nullptr;
    }
    return make(name, nesting);
}

void EffectPlayer::setLevel(std::uint16_t level) {
    if (level == level_) {
        return;
    }
    level_ = level;
    levelChanging_ = true;
    rebuildAll();
    levelChanging_ = false;
}

void EffectPlayer::setDetail(float zoom) {
    const float clamped = std::clamp(zoom, 1.0f, 4.9999f);
    if (clamped == zoom_) {
        return;
    }
    detailBefore_ = detail_;
    zoomBefore_ = zoom_;
    zoom_ = clamped;
    detail_ = static_cast<int>(clamped);
    detailShare_ = clamped - static_cast<float>(detail_);
    if (detail_ != detailBefore_) {
        rebuildAll();
    }
}

void EffectPlayer::setCamera(const std::array<float, 3>& eye, const std::array<float, 3>& forward, const std::array<float, 3>& up) {
    hasCamera_ = true;
    eye_ = eye;
    forward_ = forward;
    up_ = up;
    conditions_.hasCamera = true;
    conditions_.cameraRight = {forward[1] * up[2] - forward[2] * up[1], forward[2] * up[0] - forward[0] * up[2], forward[0] * up[1] - forward[1] * up[0]};
    conditions_.cameraUp = up;
}

EmitterPlace EffectPlayer::cameraPlace() const {
    const auto& r = conditions_.cameraRight;
    EmitterPlace out;
    out.rotation = {r[0], forward_[0], up_[0], r[1], forward_[1], up_[1], r[2], forward_[2], up_[2]};
    out.position = eye_;
    return out;
}

void EffectPlayer::rebuildAll() {
    // Rebuilding can make more effects, which join the end of the list.
    for (std::size_t i = 0; i < effects_.size(); ++i) {
        rebuild(*effects_[i], false, 0);
    }
}

// Each part keeps its rate, size and alpha at this level of detail and the next, as shares of the way through
// its range. A part for one level of detail, or two next to each other, has its pairs as they stand.
void EffectPlayer::setPartDetail(EffectPart& part) const {
    const Component& c = *part.component;
    if (c.lowestDetail < c.detailEnd - 1) {
        const float step = 1.0f / static_cast<float>(c.detailEnd - c.lowestDetail);
        const float low = static_cast<float>(detail_ - c.lowestDetail) * step;
        const float high = static_cast<float>(detail_ - c.lowestDetail + 1) * step;
        part.rate = {between(c.rateByDetail, low), between(c.rateByDetail, high)};
        part.size = {between(c.sizeByDetail, low), between(c.sizeByDetail, high)};
        part.alpha = {between(c.alphaByDetail, low), between(c.alphaByDetail, high)};
    } else {
        part.rate = c.rateByDetail;
        part.size = c.sizeByDetail;
        part.alpha = c.alphaByDetail;
    }
    if (part.child) {
        part.child->sizeByDetail_ = part.size;
    } else if (part.meta) {
        part.meta->setDetailScales(part.rate[0], part.size[0]);
    }
}

// Makes one allowed part, placed inside the effect, and starts it if the effect is playing.
void EffectPlayer::makePart(PlayingEffect& effect, const Component& c, bool force, bool prewarm) {
    EffectPart part;
    part.component = &c;
    if (c.type == 0) {
        if (effect.nesting_ >= kMostNesting) {
            diag::warnOnce("effects: effects inside effects go too deep (" + effect.name_ + ")");
            return;
        }
        part.child = make(c.name, effect.nesting_ + 1);
        if (!part.child) {
            return;
        }
        part.child->nested_ = true;
        part.child->setHidden(effect.hidden_);
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Particles)) {
        if (static_cast<std::size_t>(c.index) >= file_.particles.size()) {
            return;
        }
        part.emitter = std::make_shared<ParticleEmitter>(file_.particles[static_cast<std::size_t>(c.index)], randomBits());
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::MetaParticles)) {
        if (static_cast<std::size_t>(c.index) >= file_.metaParticles.size()) {
            return;
        }
        part.meta = std::make_shared<MetaParticleEmitter>(file_.metaParticles[static_cast<std::size_t>(c.index)], *this, randomBits(), effect.nesting_);
        part.meta->setHidden(effect.hidden_);
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Sequence)) {
        if (static_cast<std::size_t>(c.index) >= file_.sequences.size()) {
            return;
        }
        part.sequence = std::make_unique<EffectSequence>(file_.sequences[static_cast<std::size_t>(c.index)], *this, randomBits(), effect.nesting_);
        part.sequence->setHidden(effect.hidden_);
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Model)) {
        if (static_cast<std::size_t>(c.index) >= file_.models.size()) {
            return;
        }
        const effects::ModelBlock& block = file_.models[static_cast<std::size_t>(c.index)];
        if (block.size != 1) {
            diag::warnOnce("effects: a model of another size isn't played yet (" + block.model + ")");
            return;
        }
        part.model = &block;
        if (c.flags & Component::kIgnoreParams) {
            part.setModelMessages(1, {1, 1, 1});
        } else {
            part.setModelMessages(effect.messageAlpha_, effect.messageColour_);
        }
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Sound)) {
        if (static_cast<std::size_t>(c.index) >= file_.sounds.size()) {
            return;
        }
        part.sound = std::make_unique<EffectSound>(file_.sounds[static_cast<std::size_t>(c.index)], soundOutput_);
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Water)) {
        if (static_cast<std::size_t>(c.index) >= file_.waters.size()) {
            return;
        }
        const effects::WaterBlock& block = file_.waters[static_cast<std::size_t>(c.index)];
        if (block.flags & effects::WaterBlock::kOwnSurface) {
            diag::warnOnce("effects: a water surface of an effect's own isn't played yet (" + effect.name_ + ")");
            return;
        }
        part.water = &block;
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Camera) && c.index >= 0 && static_cast<std::size_t>(c.index) < file_.cameras.size() &&
               EffectShake::shakes(file_.cameras[static_cast<std::size_t>(c.index)])) {
        const effects::CameraBlock& block = file_.cameras[static_cast<std::size_t>(c.index)];
        if (block.flags & ~effects::CameraBlock::kNoStop) {
            diag::warnOnce("effects: a camera block only plays its shake (" + effect.name_ + ")");
        }
        part.shake = std::make_unique<EffectShake>(block);
    } else if (movesView_ && c.type == static_cast<std::uint8_t>(effects::BlockType::Camera) && c.index >= 0 &&
               static_cast<std::size_t>(c.index) < file_.cameras.size() && EffectCamera::playable(file_.cameras[static_cast<std::size_t>(c.index)])) {
        part.camera = std::make_unique<EffectCamera>(file_.cameras[static_cast<std::size_t>(c.index)], views_);
    } else if (auto fade = movesView_ ? file_.crossFade(*effect.record_, c) : std::nullopt) {
        part.fade = std::move(fade);
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Decal) && c.index >= 0 && static_cast<std::size_t>(c.index) < file_.decals.size() &&
               unchanging(file_.decals[static_cast<std::size_t>(c.index)])) {
        part.decal = &file_.decals[static_cast<std::size_t>(c.index)];
        if (!(c.flags & Component::kIgnoreParams)) {
            part.modelColour = {effect.messageColour_[0], effect.messageColour_[1], effect.messageColour_[2], effect.messageAlpha_};
        }
    } else if (c.type == static_cast<std::uint8_t>(effects::BlockType::Screen) && c.index >= 0 && static_cast<std::size_t>(c.index) < file_.screens.size() &&
               (file_.screens[static_cast<std::size_t>(c.index)].mode == kSkyboxScreen || (effect.record_->flags & VisualEffect::kCameraAttached))) {
        // The renderer draws the sky box behind the lot and the neighborhood itself. The layers of an effect that
        // hangs on the camera are left to the cutscene that starts it.
        return;
    } else {
        diag::warnOnce("effects: a part of block type " + std::to_string(c.type) + " isn't played yet (" + effect.name_ + ")");
        return;
    }
    if (!effect.picture_.empty()) {
        part.setPicture(effect.picture_);
    }
    if (effect.firstFrame_ >= 0) {
        part.setFirstFrame(effect.firstFrame_);
    }
    if (!effect.path_.empty()) {
        part.setPath(effect.path_);
    }
    setPartDetail(part);
    part.setPlace(inside(effect.own_, placeOf(c)), effect.parent_);
    if (effect.running_ && !effect.stopping_) {
        if (force) {
            part.start(false);
        } else if (levelChanging_) {
            part.start(true);
        } else {
            part.start(prewarm);
        }
    }
    effect.parts_.push_back(std::move(part));
}

// Brings an effect's parts in line with the level of detail and the state. `force` makes the parts of a new
// effect, however the state and level of detail were before.
void EffectPlayer::rebuild(PlayingEffect& effect, bool force, std::uint32_t changedState) {
    if (levelChanging_) {
        for (EffectPart& part : effect.parts_) {
            part.stop(true);
        }
        effect.parts_.clear();
        effect.record_ = file_.find(effect.name_, level_);
    }
    if (!effect.record_) {
        return;
    }
    const bool prewarm = (changedState & kPrewarmedState) != 0;

    // Parts no longer allowed stop. With a prewarm they go at once, otherwise they finish first.
    const std::size_t removed = std::erase_if(effect.parts_, [&](EffectPart& part) {
        if (!allowed(*part.component, detail_, state_)) {
            part.stop(prewarm);
            if (prewarm || !part.running()) {
                return true;
            }
        }
        if (zoom_ != zoomBefore_) {
            setPartDetail(part);
        }
        return false;
    });

    // A group of components plays one of them, by a roll against their running total of weights. After the
    // pick the roll is out of reach. A state list is a run of components that one part can switch between:
    // only its first is made.
    std::uint16_t group = 0;
    std::uint32_t roll = 0, total = 0;
    bool inStateList = false;
    std::size_t made = 0;
    bool lastMade = false;
    LastStage lastStage;
    const auto& components = effect.record_->components;
    for (std::size_t i = 0; i < components.size(); ++i) {
        const Component& c = components[i];
        const bool now = allowed(c, detail_, state_);
        const bool before = allowed(c, detailBefore_, stateBefore_);
        if (c.index < 0 || !((!before && now) || force || levelChanging_)) {
            continue;
        }
        if (c.group == 0) {
            group = 0;
        } else {
            if (c.group != group) {
                roll = randomBits() & 0xFFFF;
                total = 0;
            }
            group = c.group;
            total += c.weight;
            if (total < roll) {
                continue;
            }
            roll = 0x10000;
        }
        if (!now) {
            continue;
        }
        if (!inStateList) {
            const std::size_t count = effect.parts_.size();
            makePart(effect, c, force, prewarm);
            lastMade = effect.parts_.size() > count;
            if (lastMade) {
                ++made;
                lastStage.add(effect.parts_.back());
            } else if (c.type != 0) {
                lastStage = {};
            }
        }
        if ((c.flags & Component::kStateList) && !effect.parts_.empty()) {
            if (lastMade) {
                effect.parts_.back().states.push_back(&c);
            }
            inStateList = !(c.flags & Component::kEndsStateList);
        }
    }
    if (effect.state_ >= 0 && (removed > 0 || made > 0)) {
        effect.switchParts(effect.state_);
    }
}

void EffectPlayer::switchPart(EffectPart& part, std::size_t state) const {
    const Component& c = *part.states[state];
    if (c.type != part.component->type || c.index < 0) {
        return;
    }
    const auto index = static_cast<std::size_t>(c.index);
    if (part.emitter && index < file_.particles.size()) {
        part.emitter->setBlock(file_.particles[index]);
    } else if (part.meta && index < file_.metaParticles.size()) {
        part.meta->setBlock(file_.metaParticles[index]);
    }
}

// A block with no interval splashes once and is done.
void EffectPlayer::updateSplash(EffectPart& part, float seconds) {
    const effects::WaterBlock& block = *part.water;
    const auto splash = [&] { splashes_.push_back({part.parent.position[0], part.parent.position[1], block.strength, block.size}); };
    if (!(block.interval > 0)) {
        splash();
        part.splashing = false;
        return;
    }
    // No effect of the game splashes more than once an update. The limit guards against tiny intervals.
    constexpr int kMostSplashes = 16;
    part.splashClock += seconds;
    for (int n = 0; n < kMostSplashes && part.splashClock >= block.interval; ++n) {
        splash();
        part.splashClock -= block.interval;
    }
}

// Moves one part's particles on, and plays its death effect where any of them died and its colliders' effects where they hit.
void EffectPlayer::updateParticles(EffectPart& part, float seconds, float alpha, const std::array<float, 3>& colour) {
    ParticleEmitter& emitter = *part.emitter;
    EmitterScales scales;
    scales.rate = between(part.rate, detailShare_);
    scales.size = between(part.size, detailShare_);
    scales.alpha = between(part.alpha, detailShare_) * alpha;
    scales.colour = colour;
    emitter.setScales(scales);
    emitter.update(seconds, conditions_);
    const std::string& deathEffect = emitter.block().deathEffect;
    const EmitterPlace parent = part.parent;
    const auto play = [&](const std::string& name, const std::array<float, 3>& where) {
        if (const auto effect = file_.knows(name) ? make(name, 0) : nullptr) {
            effect->placeIn(EmitterPlace::at(where), parent);
            effect->start(false);
        }
    };
    const auto deaths = emitter.takeDeaths();
    for (const EffectHit& hit : emitter.takeHits()) {
        play(*hit.effect, hit.position);
    }
    for (const auto& where : deaths) {
        play(deathEffect, where);
    }
}

void EffectPlayer::update(float gameSeconds, float realSeconds) {
    splashes_.clear();
    // BUGFIX: the original leaves the picture where the last move put it when a shake ends.
    viewShift_ = {};
    heldStrength_ = 0;
    if (const std::uint32_t changed = state_ ^ nextState_) {
        stateBefore_ = state_;
        state_ = nextState_;
        for (std::size_t i = 0; i < effects_.size(); ++i) {
            if (effects_[i]->record_ && (effects_[i]->record_->stateBits & changed)) {
                rebuild(*effects_[i], false, changed);
            }
        }
        stateBefore_ = state_;
    }
    for (std::size_t i = 0; i < effects_.size(); ++i) {
        PlayingEffect& effect = *effects_[i];
        if (effect.nested_ || !effect.running_ || !effect.record_) {
            continue;
        }
        effect.update((effect.record_->flags & VisualEffect::kRealTime) ? realSeconds : gameSeconds);
    }
    const auto count = static_cast<float>(particleCount());
    const auto target = static_cast<float>(particleTarget_);
    if (count > target) {
        conditions_.density *= target / count;
    } else if (conditions_.density < 1) {
        const float grown = target * conditions_.density;
        conditions_.density = grown < count ? grown / count : 1;
    }
    std::erase_if(effects_, [](const std::shared_ptr<PlayingEffect>& effect) { return effect->finished() && effect.use_count() == 1; });
}

std::size_t EffectPlayer::particleCount() const {
    std::size_t count = 0;
    for (const auto& effect : effects_) {
        for (const EffectPart& part : effect->parts_) {
            count += part.emitter ? part.emitter->particles().size() : 0;
        }
    }
    return count;
}

void EffectPlayer::suspendSounds() {
    for (const auto& effect : effects_) {
        for (EffectPart& part : effect->parts_) {
            if (part.sound) {
                part.sound->suspend();
            }
        }
    }
}

void EffectPlayer::forEachParticleSystem(const ParticleVisitor& visit) const {
    for (const auto& effect : effects_) {
        if (effect->hidden_) {
            continue;
        }
        for (const EffectPart& part : effect->parts_) {
            if (part.emitter) {
                visit(part.emitter->block(), *part.emitter, part.parent);
            }
        }
    }
}

void EffectPlayer::forEachModel(const ModelVisitor& visit) const {
    for (const auto& effect : effects_) {
        if (effect->hidden_) {
            continue;
        }
        for (const EffectPart& part : effect->parts_) {
            if (part.model && part.modelShown) {
                visit(*part.model, part.parent, part.modelColour);
            }
        }
    }
}

void EffectPlayer::forEachDecal(const DecalVisitor& visit) const {
    for (const auto& effect : effects_) {
        if (effect->hidden_) {
            continue;
        }
        for (const EffectPart& part : effect->parts_) {
            if (!part.decal || !part.decalShown) {
                continue;
            }
            const effects::DecalBlock& block = *part.decal;
            std::array<float, 4> colour = part.modelColour;
            for (std::size_t k = 0; k < 3 && !block.colours.empty(); ++k) {
                colour[k] *= block.colours.front()[k];
            }
            colour[3] *= block.alpha.values.empty() ? 1.0f : block.alpha.at(0);
            const float detail = part.size[0] + (part.size[1] - part.size[0]) * detailShare_;
            visit(block, part.parent, block.size.at(0) * part.parent.scale * detail, colour);
        }
    }
}

} // namespace ts2::scene
