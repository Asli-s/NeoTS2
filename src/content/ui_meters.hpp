#pragma once

#include "formats/tga.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>

namespace ts2::content {

// How the game's live panels colour their meters from gradient pictures.

// The row of a gradient picture `rows` tall that a meter shows for `value` within [min, max]
// (the needs bars run -100..100 down a picture whose rows are whole bars).
int meterRow(int value, int min, int max, int rows);

// The row of the mood gradient (`rows` tall, best mood at the top) for a mood of -100..100.
int moodRow(int mood, int rows);

// A colour of a picture (RGB), black outside it.
std::array<std::uint8_t, 3> pixel(const tga::Pixels& picture, std::uint32_t x, std::uint32_t y);

// A needs bar's fill picture painted with one row of the bar gradient: every row takes that row's
// colours, see-through where the gradient is, and the fill's alpha (the bar's rounded shape) then
// scales all four channels.
tga::Pixels paintBar(const tga::Pixels& fill, const tga::Pixels& gradient, int row);

// The same for a meter that picks a column (the mood meter, the aspiration bars): every column
// takes the gradient column, and rows below the gradient keep the fill's pixels.
tga::Pixels paintColumns(const tga::Pixels& fill, const tga::Pixels& gradient, int column);

// The gradient row of a meter on its way between two values, `t` from 0 to 1.
int meterRowBetween(int from, int to, float t, int min, int max, int rows);

// A meter that moves to a new value: the bar goes there evenly over 1.5 seconds (or `durationMs`)
// with a stripe pattern running over it. A new value in the middle of a move starts from where the
// bar is, for the whole time again.
class MeterMove {
public:
    explicit MeterMove(std::uint64_t durationMs = 1500) : durationMs_(durationMs) {}
    // Sets the value, at once or moving there. The first value is always set at once.
    void set(int value, bool animate, std::uint64_t nowMs);

    struct Frame {
        int from = 0, to = 0;
        float t = 1.0f;
        std::optional<int> stripe;  // the pattern's column while it moves
        bool operator==(const Frame&) const = default;
    };
    // The pattern is `stripes` columns wide and runs the other way for a falling value.
    [[nodiscard]] Frame at(std::uint64_t nowMs, int stripes) const;

private:
    std::uint64_t durationMs_;
    std::optional<int> value_;
    int from_ = 0;
    std::optional<std::uint64_t> since_;
};

// How fast a need is moving, as the needs bars' arrows show it. The panel adds the need's value
// every half second. The trend keeps the last 10 values and, for each, their average (rounded
// half away from zero). The arrows are the newest average minus the oldest: none for 0, one for
// up to 2, two for up to 4, three beyond. They are negative for a falling need.
class NeedTrend {
public:
    void add(int value);
    int arrows() const;
    void clear();

private:
    static constexpr std::size_t kKept = 10;
    std::deque<int> values_, averages_;
    int sum_ = 0;
};

// What the mood meter shows: the mood, or full while the aspiration score is platinum (75 and up).
int moodMeterValue(int mood, int aspirationScore);
bool isPlatinum(int aspirationScore);

// How far a Sim is through its life stage, as the age bar counts it: the stage lasts its Age
// Duration (person data 0x9C) plus one day, and the days left (0x5B) plus one are at most that.
struct AgeProgress {
    int lived = 0;
    int length = 1;
};
AgeProgress ageProgress(std::int16_t ageDuration, std::int16_t ageDaysLeft);

// Which of the live panel's age pictures a life stage (person data 0x3A) shows: 0 toddler,
// 1 child, 2 teen, 3 adult, 4 elder, or -1 for babies, who have none.
int ageStage(std::int16_t lifeStage);

// The age display's tooltip: an entry (counted from 1) of Live text table 0x83 and the number put
// in its "%d". Entry 0 is for none (babies). Elders show their age in days: person data 0x5C
// (`daysBefore`) plus the days lived as an elder. Others show the days left of their stage, with
// its own text for the last day. PlantSim toddlers (person data 0x54 bit 0x100) become adults.
struct AgeTip {
    std::uint16_t entry = 0;
    int days = 0;
    std::uint16_t table = 0x83;
    bool operator==(const AgeTip&) const = default;
};
// Servos and spectral cats never age, and their tooltips say so.
inline constexpr AgeTip kServoAgeTip{3, 0, 0xDA}, kSpectralCatAgeTip{2, 0, 0x335};
AgeTip ageTip(std::int16_t lifeStage, bool plantSim, std::int16_t ageDuration, std::int16_t ageDaysLeft, std::int16_t daysBefore);

// A pet's age group by its life stage (person data 0x3A): 0 puppy or kitten (up to 18), 1 adult
// (up to 50) and 2 elder.
int petAgeGroup(std::int16_t lifeStage);

// The pet live panel's age picture: its window id by species (person data 0xBA, 1 and 2 dogs, 3
// cats) and age group, 0 for other species.
std::uint32_t petAgeWindow(std::int16_t species, std::int16_t lifeStage);

// The pet live panel's age tooltip, as ageTip: elders show their age in days, others the days left
// of their stage with their own text for the last day. Other species than dogs and cats have none.
AgeTip petAgeTip(std::int16_t species, std::int16_t lifeStage, std::int16_t ageDuration, std::int16_t ageDaysLeft, std::int16_t daysBefore);

enum class NeedsLayout { Toddler, Child, Grown, Servo, PlantSim, YoungPet, GrownPet, SpectralCat };
enum class NeedsKind { Usual, Servo, PlantSim, SpectralCat };
// The layout for a Sim's life stage (person data 0x3A), species (0xBA) and kind. Babies get the
// grown one.
NeedsLayout needsLayout(std::int16_t lifeStage, std::int16_t species, NeedsKind kind);

// 0 for none, as for PlantSims before adulthood. `collegeFlags` is person data 0xAD.
std::uint32_t ageWindow(std::int16_t lifeStage, NeedsKind kind, std::int16_t collegeFlags);
bool isCollegeAgeWindow(std::uint32_t window);

// How many of a bar's `width` columns are filled for `lived` of `length`.
std::uint32_t barFill(int lived, int length, std::uint32_t width);

// The game's stepped bars (personality, fitness): the value is kept within [min, max] and cut down
// to a whole step (max / steps). The bar then fills floor(size / (max - min) x (value - min)) of
// its `size` pixels, at most size - 1.
int barPixels(int value, int min, int max, int steps, int size);

// The zodiac sign (1..12, Aries first) a personality points to, as the game works it out when a
// Sim's saved sign (person data 0x46) is not 1..12: the sign whose traits are nearest to outgoing,
// nice, playful, neat and active (person data 6, 2, 5, 7, 3, in hundredths). Of equals, the first.
int nearestZodiacSign(int outgoing, int nice, int playful, int neat, int active);
// None when it already has one.
std::optional<std::int16_t> missingZodiacSign(std::span<const std::int16_t> personData);

// 1 (unhappiest) to 11 for a satisfaction of -100 to 100, 0 for none.
int satisfactionNeedle(int satisfaction);

// A picture placed at (x, y) on a transparent one of `width` x `height` (the parts outside are cut).
tga::Pixels placed(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height, int x, int y);

// A score balloon's picture from its text drawn in a line `lineHeight` pixels high: the text on a clear white square
// of 256 pixels, at its left and centred in height, shrunk when it doesn't fit.
tga::Pixels headlineTextPicture(const tga::Pixels& text, int lineHeight);

// A want balloon's picture: the want's picture, already at `side` pixels (empty for none), with its badge at 61% of
// that in the bottom right corner, its own alpha showing what is under it.
tga::Pixels wantBalloonPicture(const tga::Pixels& picture, const tga::Pixels& badge, std::uint32_t side);

// The largest portrait the functions below work on (the game's are 256). Larger ones are refused.
constexpr std::uint32_t kMaxPortraitSide = 1024;

// The part of a Sim's portrait the game shows in thumbnails: the face and shoulders.
tga::Pixels portraitCrop(const tga::Pixels& portrait);

// A portrait with premultiplied colour (as drawn over a transparent background) made straight.
tga::Pixels unpremultiplied(tga::Pixels picture);

// A picture turned over left to right.
tga::Pixels mirrored(tga::Pixels picture);

// A portrait's soft shadow, drawn under it in thumbnails: black, its outline blurred (three box
// blurs 19 pixels wide on a 256-pixel portrait), at most 210 of 255 opaque. Empty for a broken or
// too large portrait.
tga::Pixels portraitSilhouette(const tga::Pixels& portrait);

// A picture scaled to `width` x `height`, each new pixel the average of the area it covers (its
// colour weighted by alpha, so transparent pixels add none). Pictures here have straight alpha.
tga::Pixels scaled(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height);

// A picture scaled to `width` x `height` as the game scales a Sim's thumbnail: a Catmull-Rom cubic
// across, then down, widened by the shrink factor, with offsets in sixteenths and 14-bit weights.
// All four channels are filtered alike and pixels past an edge repeat it. Empty for an empty
// picture or size, or one over kMaxPortraitSide.
tga::Pixels cubicScaled(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height);

// At its own size in the middle when it fits, else scaled to the window, as the game's thumbnails are.
tga::Pixels thumbnailFit(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height);

// A picture cut to a shape of its size: its alpha times the shape's (the picture as it is when the
// sizes differ).
tga::Pixels masked(const tga::Pixels& picture, const tga::Pixels& shape);

// A picture cut to a shape of its size as a balloon's portrait is: its colour and alpha both times the shape's
// alpha, rounded down (the picture as it is when the sizes differ).
tga::Pixels fadedToShape(const tga::Pixels& picture, const tga::Pixels& shape);

// A picture in grey, as the game shows what can't be had: each pixel's grey is 0.3 of its red,
// 0.6 of its green and 0.1 of its blue (alpha kept).
tga::Pixels greyed(tga::Pixels picture);

// A picture's shape (its alpha) filled with one colour.
tga::Pixels fillShape(const tga::Pixels& shape, std::array<std::uint8_t, 3> colour);

} // namespace ts2::content
