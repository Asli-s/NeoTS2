#pragma once

// The sounds of a place itself: birds in the trees, frogs at a pond, rain, wind and surf. The game's data
// lists layers, each with the time, season and weather it plays in, the things it needs nearby, and what
// its volume follows. No audio device in here: the caller starts the sounds the player asks for.

#include "audio/ambient_score.hpp"
#include "audio/mix.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::audio {

// Straight lines between points, flat before the first and after the last.
struct AmbienceCurve {
    std::vector<std::pair<float, float>> points;
    [[nodiscard]] float at(float x) const;
};
// "x,y,x,y...". Empty when it is not pairs of numbers.
AmbienceCurve readAmbienceCurve(std::string_view text);

// What a layer's words are about, now.
struct AmbienceConditions {
    enum class View { Lot, Neighborhood, CreateSim };
    View view = View::Lot;
    bool day = false;
    std::optional<int> season;  // 0 spring, 1 summer, 2 fall, 3 winter, none without Seasons
    enum class Falling { Nothing, Snow, Rain, Hail };
    Falling falling = Falling::Nothing;
    int strength = 0;  // 1 light, 2 heavy, 3 torrential
    bool pondFrozen = false;
    bool tropical = false;
    float zoom = 0;  // 0 at the farthest zoom level to 1 at the nearest
};

// Words multiplied together, each through its curve when it has one.
struct AmbienceFactor {
    std::string word;
    AmbienceCurve curve;
};
using AmbienceFactors = std::vector<AmbienceFactor>;
// A word's value: 1 or 0 for the ones that ask something. `outsideness` is how much of the listener's
// surroundings is outdoors. None for a word that is not known.
std::optional<float> ambienceWord(std::string_view word, const AmbienceConditions& now, float outsideness);
// The words' product, `none` when there is no word to ask. Unknown words are skipped.
float ambienceProduct(const AmbienceFactors& factors, const AmbienceConditions& now, float outsideness, float none);

// What can lie in a square of the lot or the neighborhood. An empty one has none of the others.
enum AmbienceMark : std::uint32_t { kFloraMark = 1, kWaterMark = 2, kBeachMark = 4, kInsideMark = 8, kGroundMark = 16, kEmptyMark = 32 };

struct AmbienceLayer {
    std::string name;
    AmbienceFactors enabled;
    // The marks a square needs, and those it may not have.
    std::uint32_t needs = 0;
    std::uint32_t without = 0;

    // A score and a loop, either may be missing. A placed one plays from the squares found.
    struct Part {
        std::string sound;  // the score's or the track's name
        AmbienceFactors volume;
        AmbienceFactors lowpass;  // in Hz
        float minDistance = 2;
        bool placed = true;
        float easeSteps = 10;
        float easeLeast = 0;
        // For a placed loop: how far it may trail behind its place, and how much the places in view
        // pull it, the more the closer this is to 1.
        float maxLag = 0;
        float viewPull = 1.000001f;
        [[nodiscard]] float maxDistance() const { return minDistance * 32; }
    };
    Part score;
    std::uint32_t scoreGroup = 0;
    Part loop;
};
AmbienceLayer readAmbienceLayer(const std::map<std::string, std::string>& properties);

struct AmbienceRules {
    // The radius squares are searched in, on a lot and in the neighborhood, and the one outdoors is
    // measured in, by zoom.
    AmbienceCurve searchRadius;
    AmbienceCurve neighborhoodRadius;
    AmbienceCurve insideRadius;
    std::vector<AmbienceLayer> layers;
};

// The lot or the neighborhood cut into cubes, each with what lies in it.
class AmbienceSquares {
public:
    struct Marked {
        AmbienceMark mark{};
        Vec3 at{};
    };
    using Place = std::function<Vec3(const Vec3&)>;
    static constexpr float kLotSize = 3, kNeighborhoodSize = 64;
    // `low` and `high` are the corners of what is cut, into cubes `size` wide. `place` turns its
    // coordinates into those of the listener.
    AmbienceSquares(const Vec3& low, const Vec3& high, float size, const std::vector<Marked>& marks, const Place& place);

    // The share of the squares around `at` that is not in a room, 1 where there are no squares.
    [[nodiscard]] float outsideness(const Vec3& at, float radius) const;

    // Where each kind of thing is in the squares around `at`, but for squares wholly below it.
    struct Found {
        std::uint32_t marks = 0;
        std::vector<std::pair<AmbienceMark, Vec3>> places;  // the middle of each kind
    };
    [[nodiscard]] std::vector<Found> around(const Vec3& at, float radius) const;

private:
    struct Square {
        Vec3 centre{};
        Found found;
    };
    float size_ = kLotSize;
    std::vector<Square> squares_;
};

// A value that follows its target a little at a time. The first target is taken at once.
class AmbienceEase {
public:
    void aim(float target);
    void step(double elapsedMs, float steps, float least);
    void put(float value) { value_ = value; }
    [[nodiscard]] float value() const { return value_; }

private:
    float value_ = 0;
    float target_ = 0;
    bool aimed_ = false;
};

// How a layer's sound plays. No place means everywhere.
struct AmbientSound {
    std::optional<Vec3> at;
    float minDistance = 2;
    float maxDistance = 64;
    float volume = 1;
    float pitch = 1;
    float lowpass = 0;  // Hz, 0 for none
};

class AmbienceVoices {
public:
    virtual ~AmbienceVoices() = default;
    [[nodiscard]] virtual std::optional<AmbientScore> score(std::uint32_t group, const std::string& name) = 0;
    // Both give 0 when it can't play.
    virtual std::uint32_t playSample(std::uint32_t group, const std::string& file, const AmbientSound& sound) = 0;
    virtual std::uint32_t playLoop(const std::string& track, const AmbientSound& sound) = 0;
    virtual void change(std::uint32_t id, const AmbientSound& sound) = 0;
    [[nodiscard]] virtual bool playing(std::uint32_t id) const = 0;
    virtual void stop(std::uint32_t id) = 0;
};

// Where the player listens and what is around.
struct AmbienceScene {
    AmbienceConditions now;
    std::shared_ptr<const AmbienceSquares> squares;
    Vec3 target{};     // what the camera looks at
    Vec3 listener{};   // where distances are heard from
    Vec3 eye{};
    Vec3 forward{};    // one unit long
};

class AmbiencePlayer {
public:
    explicit AmbiencePlayer(AmbienceRules rules = {}, std::uint32_t seed = 1);
    void update(double elapsedMs, const AmbienceScene& scene, AmbienceVoices& voices);
    // Stops everything it plays.
    void clear(AmbienceVoices& voices);

private:
    struct ScoreSound {
        std::uint32_t id = 0;
        AmbientSound sound;
        float ownVolume = 1;
    };
    struct State {
        std::optional<ScorePlayer> score;
        bool scoreMissing = false;
        std::vector<ScoreSound> sounds;
        std::vector<Vec3> places;  // where the score's next sounds may be
        std::size_t lastPlace = 0;
        std::uint32_t loop = 0;
        double loopRetryMs = 0;
        AmbienceEase scoreVolume, scoreLowpass, loopVolume, loopLowpass;
        std::array<AmbienceEase, 3> loopAt;
    };
    class ScoreOutput;

    void updateScore(const AmbienceLayer& layer, State& state, bool on, double elapsedMs, AmbienceVoices& voices);
    void updateLoop(const AmbienceLayer& layer, State& state, bool on, double elapsedMs, AmbienceVoices& voices);
    static void stopScore(State& state, AmbienceVoices& voices);
    static void stopLoop(State& state, AmbienceVoices& voices);

    AmbienceRules rules_;
    std::vector<State> states_;
    std::mt19937 random_;
    double sinceEaseMs_ = 0;
};

} // namespace ts2::audio
