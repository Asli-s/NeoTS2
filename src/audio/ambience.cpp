#include "audio/ambience.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>

namespace ts2::audio {

namespace {

// More squares than this and there are none, as in the original.
constexpr std::size_t kMaxSquares = 4000;
// A broken file can't make endless lists.
constexpr std::size_t kMaxWords = 256;
constexpr std::size_t kMaxScorePlaces = 9;
constexpr double kEaseEveryMs = 50;
constexpr double kLoopRetryMs = 1000;

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty() && out.size() < kMaxWords) {
        const auto comma = text.find(',');
        if (const auto word = trim(text.substr(0, comma)); !word.empty()) {
            out.push_back(lower(word));
        }
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
    }
    return out;
}

std::optional<float> number(std::string_view text) {
    text = trim(text);
    float value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

using Properties = std::map<std::string, std::string>;

// A layer's values by name, whatever the case.
class Values {
public:
    explicit Values(const Properties& properties) {
        for (const auto& [key, value] : properties) {
            values_.try_emplace(lower(key), value);
        }
    }
    [[nodiscard]] std::string text(const std::string& key) const {
        const auto it = values_.find(key);
        return it != values_.end() ? std::string(trim(it->second)) : std::string();
    }
    [[nodiscard]] float number(const std::string& key, float otherwise) const { return audio::number(text(key)).value_or(otherwise); }
    // A word that names one of the layer's own values is the curve of the word before it.
    [[nodiscard]] AmbienceFactors factors(const std::string& key) const {
        AmbienceFactors out;
        for (std::string& word : words(text(key))) {
            const auto curve = values_.find(word);
            if (curve == values_.end()) {
                out.push_back({std::move(word), {}});
            } else if (!out.empty()) {
                out.back().curve = readAmbienceCurve(curve->second);
            }
        }
        return out;
    }

private:
    Properties values_;
};

std::uint32_t marks(const std::string& list) {
    std::uint32_t out = 0;
    for (const std::string& word : words(list)) {
        out |= word == "isflora"    ? kFloraMark
               : word == "iswater"  ? kWaterMark
               : word == "isbeach"  ? kBeachMark
               : word == "isinside" ? kInsideMark
               : word == "isempty"  ? kEmptyMark
                                    : 0u;
    }
    return out;
}

AmbienceLayer::Part readPart(const Values& values, const std::string& prefix, const std::string& soundKey) {
    AmbienceLayer::Part part;
    part.sound = values.text(soundKey);
    part.volume = values.factors(prefix + "volumeprimitives");
    part.lowpass = values.factors(prefix + "lowpassfilter");
    part.minDistance = std::max(values.number(prefix + "mindistance", part.minDistance), 0.0f);
    part.placed = lower(values.text(prefix + "spatialmode")) != "2d";
    part.easeSteps = std::max(values.number(prefix + "volumelerpsteps", part.easeSteps), 1.0f);
    part.easeLeast = std::max(values.number(prefix + "volumelerpminchange", part.easeLeast), 0.0f);
    part.maxLag = std::max(values.number(prefix + "maxlagdistance", part.maxLag), 0.0f);
    part.viewPull = std::max(values.number("averageweightinfluence", part.viewPull), part.viewPull);
    return part;
}

float distance(const Vec3& a, const Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// Everything when there are few, else that many spread evenly over the list.
std::vector<Vec3> spreadPlaces(const std::vector<Vec3>& places) {
    if (places.size() <= kMaxScorePlaces) {
        return places;
    }
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < kMaxScorePlaces; ++i) {
        out.push_back(places[i * places.size() / kMaxScorePlaces]);
    }
    return out;
}

// One place for a loop heard from many: far ones and those in view pull the most.
Vec3 middleOf(const std::vector<Vec3>& places, const AmbienceScene& scene, float viewPull) {
    Vec3 sum{};
    float total = 0;
    for (const Vec3& at : places) {
        const float away = distance(scene.eye, at);
        float ahead = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            ahead += away > 0 ? (at[i] - scene.eye[i]) / away * scene.forward[i] : 0;
        }
        const float weight = distance(scene.listener, at) / std::max(viewPull - ahead, 0.000001f);
        for (std::size_t i = 0; i < 3; ++i) {
            sum[i] += at[i] * weight;
        }
        total += weight;
    }
    if (total <= 0) {
        return places.front();
    }
    return {sum[0] / total, sum[1] / total, sum[2] / total};
}

} // namespace

float AmbienceCurve::at(float x) const {
    if (points.empty()) {
        return x;
    }
    if (x < points.front().first) {
        return points.front().second;
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto& [x0, y0] = points[i - 1];
        const auto& [x1, y1] = points[i];
        if (x < x1) {
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0);
        }
    }
    return points.back().second;
}

AmbienceCurve readAmbienceCurve(std::string_view text) {
    AmbienceCurve curve;
    const auto parts = words(text);
    for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
        const auto x = number(parts[i]), y = number(parts[i + 1]);
        if (!x || !y) {
            return {};
        }
        curve.points.emplace_back(*x, *y);
    }
    return curve;
}

std::optional<float> ambienceWord(std::string_view word, const AmbienceConditions& now, float outsideness) {
    using Falling = AmbienceConditions::Falling;
    using View = AmbienceConditions::View;
    const auto falls = [&](Falling kind, int strength) { return now.falling == kind && now.strength == strength; };
    const auto season = [&](int number) { return now.season && *now.season == number; };
    const std::pair<std::string_view, bool> kAsked[] = {
        {"islot", now.view == View::Lot},
        {"iscas", now.view == View::CreateSim},
        {"isneighborhood", now.view == View::Neighborhood},
        {"isspring", season(0)},
        {"issummer", season(1)},
        {"isfall", season(2)},
        {"iswinter", season(3)},
        {"isnotspring", now.season && !season(0)},
        {"isnotsummer", now.season && !season(1)},
        {"isnotfall", now.season && !season(2)},
        {"isnotwinter", now.season && !season(3)},
        {"issnowinglight", falls(Falling::Snow, 1)},
        {"issnowingheavy", falls(Falling::Snow, 2)},
        {"israininglight", falls(Falling::Rain, 1)},
        {"israiningheavy", falls(Falling::Rain, 2)},
        {"israiningtorrential", falls(Falling::Rain, 3)},
        {"ishailinglight", falls(Falling::Hail, 1)},
        {"ishailingheavy", falls(Falling::Hail, 2)},
        {"noprecipitation", now.falling == Falling::Nothing || now.strength == 0},
        {"pondfrozen", now.season && now.pondFrozen},
        {"pondnotfrozen", now.season && !now.pondFrozen},
        {"istropicalnhd", now.tropical},
        {"isnottropicalnhd", !now.tropical},
    };
    if (word == "outsideness") {
        return outsideness;
    }
    if (word == "zoom") {
        return now.zoom;
    }
    // The time of day by its light. The morning (0.25) and the evening (0.75) would need light of their
    // own, which the game's light files turn off, so the layers for them never play.
    if (word == "lightofday") {
        return now.day ? 0.5f : 0.0f;
    }
    const auto found = std::ranges::find(kAsked, word, &std::pair<std::string_view, bool>::first);
    if (found == std::end(kAsked)) {
        return std::nullopt;
    }
    return found->second ? 1.0f : 0.0f;
}

float ambienceProduct(const AmbienceFactors& factors, const AmbienceConditions& now, float outsideness, float none) {
    std::optional<float> product;
    for (const AmbienceFactor& factor : factors) {
        if (const auto value = ambienceWord(factor.word, now, outsideness)) {
            product = product.value_or(1.0f) * factor.curve.at(*value);
        }
    }
    return product.value_or(none);
}

namespace {

// BUGFIX: the neighborhood's birds ask for spring, summer and fall all at once, which no day is, so
// the original never plays them once Seasons is in. They sing in every season but winter.
void fixSeasons(AmbienceFactors& enabled) {
    const auto isSeason = [](const AmbienceFactor& factor) { return factor.word == "isspring" || factor.word == "issummer" || factor.word == "isfall"; };
    if (std::ranges::count_if(enabled, isSeason) == 3) {
        std::erase_if(enabled, isSeason);
        enabled.push_back({"isnotwinter", {}});
    }
}

} // namespace

AmbienceLayer readAmbienceLayer(const Properties& properties) {
    const Values values(properties);
    AmbienceLayer layer;
    layer.name = values.text("name");
    layer.enabled = values.factors("enabledprimitiveids");
    fixSeasons(layer.enabled);
    layer.needs = marks(values.text("andpartitionprimitiveids"));
    layer.without = marks(values.text("notpartitionprimitiveids"));
    layer.score = readPart(values, "freshness", "freshnessscorename");
    layer.loop = readPart(values, "loop", "ambientloopname");
    std::string group = values.text("freshnessgroupid");
    if (group.starts_with("0x")) {
        group.erase(0, 2);
        (void)std::from_chars(group.data(), group.data() + group.size(), layer.scoreGroup, 16);
    }
    return layer;
}

AmbienceSquares::AmbienceSquares(const Vec3& low, const Vec3& high, float size, const std::vector<Marked>& marks, const Place& place) : size_(size) {
    std::array<std::size_t, 3> count{};
    std::size_t total = 1;
    for (std::size_t i = 0; i < 3; ++i) {
        const float cubes = std::ceil((high[i] - low[i]) / size_);
        if (!(cubes >= 1) || cubes > static_cast<float>(kMaxSquares)) {
            return;
        }
        count[i] = static_cast<std::size_t>(cubes);
        total *= count[i];
        if (total > kMaxSquares) {
            return;
        }
    }
    squares_.resize(total);
    const auto index = [&](const std::array<std::size_t, 3>& at) { return (at[2] * count[1] + at[1]) * count[0] + at[0]; };
    for (std::size_t z = 0; z < count[2]; ++z) {
        for (std::size_t y = 0; y < count[1]; ++y) {
            for (std::size_t x = 0; x < count[0]; ++x) {
                const auto middle = [&](std::size_t axis, std::size_t n) { return low[axis] + (static_cast<float>(n) + 0.5f) * size_; };
                squares_[index({x, y, z})].centre = place({middle(0, x), middle(1, y), middle(2, z)});
            }
        }
    }
    struct Sum {
        Vec3 at{};
        float count = 0;
    };
    std::map<std::pair<std::size_t, AmbienceMark>, Sum> sums;
    for (const Marked& marked : marks) {
        std::array<std::size_t, 3> at{};
        bool in = true;
        for (std::size_t i = 0; i < 3; ++i) {
            const float cube = (marked.at[i] - low[i]) / size_;
            in = in && cube >= 0 && cube < static_cast<float>(count[i]);
            at[i] = in ? static_cast<std::size_t>(cube) : 0;
        }
        if (!in) {
            continue;
        }
        squares_[index(at)].found.marks |= marked.mark;
        Sum& sum = sums[{index(at), marked.mark}];
        for (std::size_t i = 0; i < 3; ++i) {
            sum.at[i] += marked.at[i];
        }
        sum.count += 1;
    }
    for (const auto& [key, sum] : sums) {
        squares_[key.first].found.places.emplace_back(key.second, place({sum.at[0] / sum.count, sum.at[1] / sum.count, sum.at[2] / sum.count}));
    }
    for (Square& square : squares_) {
        if (square.found.marks == 0) {
            square.found = {kEmptyMark, {{kEmptyMark, square.centre}}};
        }
    }
}

float AmbienceSquares::outsideness(const Vec3& at, float radius) const {
    int all = 0, inside = 0;
    for (const Square& square : squares_) {
        if (distance(square.centre, at) <= radius) {
            ++all;
            inside += (square.found.marks & kInsideMark) != 0 ? 1 : 0;
        }
    }
    return all > 0 ? 1 - static_cast<float>(inside) / static_cast<float>(all) : 1.0f;
}

std::vector<AmbienceSquares::Found> AmbienceSquares::around(const Vec3& at, float radius) const {
    std::vector<Found> out;
    for (const Square& square : squares_) {
        if (square.centre[2] + size_ / 2 >= at[2] && distance(square.centre, at) <= radius) {
            out.push_back(square.found);
        }
    }
    return out;
}

void AmbienceEase::aim(float target) {
    target_ = target;
    if (!aimed_) {
        value_ = target;
        aimed_ = true;
    }
}

void AmbienceEase::step(double elapsedMs, float steps, float least) {
    const float left = target_ - value_;
    const float step = left * static_cast<float>(elapsedMs) * 0.02f / steps;
    if (std::abs(step) < least) {
        value_ = std::abs(left) <= least ? target_ : value_ + std::copysign(least, left);
    } else {
        value_ = std::abs(step) > std::abs(left) ? target_ : value_ + step;
    }
}

// Starts a score's sounds, each at one of the places its layer found.
class AmbiencePlayer::ScoreOutput : public ScoreVoices {
public:
    ScoreOutput(const AmbienceLayer& layer, State& state, AmbienceVoices& voices, std::mt19937& random)
        : layer_(layer), state_(state), voices_(voices), random_(random) {}

    std::uint32_t play(const ScoreCell& cell, float volume, float pitch) override {
        AmbientSound sound;
        sound.minDistance = layer_.score.minDistance;
        sound.maxDistance = layer_.score.maxDistance();
        sound.volume = volume * state_.scoreVolume.value();
        sound.pitch = pitch;
        sound.lowpass = layer_.score.lowpass.empty() ? 0 : state_.scoreLowpass.value();
        if (layer_.score.placed) {
            if (state_.places.empty()) {
                return 0;
            }
            sound.at = state_.places[pickPlace()];
        }
        const std::uint32_t id = voices_.playSample(layer_.scoreGroup, cell.sound, sound);
        if (id != 0) {
            state_.sounds.push_back({id, sound, volume});
        }
        return id;
    }
    [[nodiscard]] bool playing(std::uint32_t id) const override { return voices_.playing(id); }

private:
    // Any but the last one used, when there is a choice.
    std::size_t pickPlace() {
        const std::size_t count = state_.places.size();
        const bool skipLast = count > 1 && state_.lastPlace < count;
        std::size_t place = std::uniform_int_distribution<std::size_t>(0, count - (skipLast ? 2 : 1))(random_);
        if (skipLast && place >= state_.lastPlace) {
            ++place;
        }
        state_.lastPlace = place;
        return place;
    }

    const AmbienceLayer& layer_;
    State& state_;
    AmbienceVoices& voices_;
    std::mt19937& random_;
};

AmbiencePlayer::AmbiencePlayer(AmbienceRules rules, std::uint32_t seed) : rules_(std::move(rules)), states_(rules_.layers.size()), random_(seed) {}

void AmbiencePlayer::stopScore(State& state, AmbienceVoices& voices) {
    for (const ScoreSound& sound : state.sounds) {
        voices.stop(sound.id);
    }
    state.sounds.clear();
    state.score.reset();
}

void AmbiencePlayer::stopLoop(State& state, AmbienceVoices& voices) {
    if (state.loop != 0) {
        voices.stop(state.loop);
    }
    state.loop = 0;
    state.loopRetryMs = 0;
}

void AmbiencePlayer::clear(AmbienceVoices& voices) {
    for (State& state : states_) {
        stopScore(state, voices);
        stopLoop(state, voices);
        state = State{};
    }
    sinceEaseMs_ = 0;
}

void AmbiencePlayer::updateScore(const AmbienceLayer& layer, State& state, bool on, double elapsedMs, AmbienceVoices& voices) {
    if (!on || layer.score.sound.empty() || state.scoreMissing) {
        stopScore(state, voices);
        return;
    }
    if (!state.score) {
        auto score = voices.score(layer.scoreGroup, layer.score.sound);
        if (!score) {
            state.scoreMissing = true;
            return;
        }
        state.score.emplace(std::move(*score), static_cast<std::uint32_t>(random_()));
    }
    std::erase_if(state.sounds, [&](const ScoreSound& sound) { return !voices.playing(sound.id); });
    for (ScoreSound& sound : state.sounds) {
        sound.sound.volume = sound.ownVolume * state.scoreVolume.value();
        sound.sound.lowpass = layer.score.lowpass.empty() ? 0 : state.scoreLowpass.value();
        voices.change(sound.id, sound.sound);
    }
    ScoreOutput output(layer, state, voices, random_);
    state.score->update(elapsedMs, output);
}

void AmbiencePlayer::updateLoop(const AmbienceLayer& layer, State& state, bool on, double elapsedMs, AmbienceVoices& voices) {
    if (!on || layer.loop.sound.empty()) {
        stopLoop(state, voices);
        return;
    }
    AmbientSound sound;
    sound.minDistance = layer.loop.minDistance;
    sound.maxDistance = layer.loop.maxDistance();
    sound.volume = state.loopVolume.value();
    sound.lowpass = layer.loop.lowpass.empty() ? 0 : state.loopLowpass.value();
    if (layer.loop.placed) {
        sound.at = Vec3{state.loopAt[0].value(), state.loopAt[1].value(), state.loopAt[2].value()};
    }
    if (state.loop != 0 && voices.playing(state.loop)) {
        voices.change(state.loop, sound);
        return;
    }
    // Refused, for want of a free voice say, it is asked for again a little later.
    state.loop = 0;
    state.loopRetryMs -= elapsedMs;
    if (state.loopRetryMs <= 0) {
        state.loop = voices.playLoop(layer.loop.sound, sound);
        state.loopRetryMs = kLoopRetryMs;
    }
}

void AmbiencePlayer::update(double elapsedMs, const AmbienceScene& scene, AmbienceVoices& voices) {
    const AmbienceConditions& now = scene.now;
    float outsideness = 1;
    std::vector<AmbienceSquares::Found> around;
    if (scene.squares) {
        outsideness = scene.squares->outsideness(scene.target, rules_.insideRadius.at(now.zoom));
        const bool neighborhood = now.view == AmbienceConditions::View::Neighborhood;
        around = scene.squares->around(scene.target, (neighborhood ? rules_.neighborhoodRadius : rules_.searchRadius).at(now.zoom));
    }
    // Every 50 ms or so, but by the last frame's time alone, as the original eases.
    sinceEaseMs_ += elapsedMs;
    const bool ease = sinceEaseMs_ > kEaseEveryMs;
    if (ease) {
        sinceEaseMs_ = 0;
    }
    for (std::size_t i = 0; i < rules_.layers.size(); ++i) {
        const AmbienceLayer& layer = rules_.layers[i];
        State& state = states_[i];
        const bool enabled = ambienceProduct(layer.enabled, now, outsideness, 0) != 0;
        std::vector<Vec3> places;
        if (enabled && layer.needs != 0) {
            for (const auto& found : around) {
                if ((found.marks & layer.needs) != layer.needs || (found.marks & layer.without) != 0) {
                    continue;
                }
                for (const auto& [mark, at] : found.places) {
                    if ((mark & layer.needs) != 0) {
                        places.push_back(at);
                    }
                }
            }
        }
        const bool scoreOn = enabled && (!layer.score.placed || !places.empty());
        const bool loopOn = enabled && (!layer.loop.placed || !places.empty());
        if (scoreOn) {
            state.scoreVolume.aim(ambienceProduct(layer.score.volume, now, outsideness, 1));
            state.scoreLowpass.aim(ambienceProduct(layer.score.lowpass, now, outsideness, 0));
            state.places = spreadPlaces(places);
        }
        if (loopOn) {
            state.loopVolume.aim(ambienceProduct(layer.loop.volume, now, outsideness, 1));
            state.loopLowpass.aim(ambienceProduct(layer.loop.lowpass, now, outsideness, 0));
            if (layer.loop.placed) {
                const Vec3 at = middleOf(places, scene, layer.loop.viewPull);
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    state.loopAt[axis].aim(at[axis]);
                }
                const Vec3 heard{state.loopAt[0].value(), state.loopAt[1].value(), state.loopAt[2].value()};
                if (const float behind = distance(heard, at); behind > layer.loop.maxLag) {
                    for (std::size_t axis = 0; axis < 3; ++axis) {
                        state.loopAt[axis].put(at[axis] + (heard[axis] - at[axis]) * layer.loop.maxLag / behind);
                    }
                }
            }
        }
        if (ease) {
            constexpr float kSteps = 10;
            state.scoreVolume.step(elapsedMs, layer.score.easeSteps, layer.score.easeLeast);
            state.loopVolume.step(elapsedMs, layer.loop.easeSteps, layer.loop.easeLeast);
            state.scoreLowpass.step(elapsedMs, kSteps, 0);
            state.loopLowpass.step(elapsedMs, kSteps, 0);
            for (AmbienceEase& axis : state.loopAt) {
                axis.step(elapsedMs, kSteps, 0);
            }
        }
        updateScore(layer, state, scoreOn, elapsedMs, voices);
        updateLoop(layer, state, loopOn, elapsedMs, voices);
    }
}

} // namespace ts2::audio
