#include "formats/texture_float.hpp"

#include <algorithm>
#include <bit>
#include <cfenv>
#include <cstddef>
#include <limits>
#include <utility>

#if defined(_MSC_VER) && !defined(__clang__)
#pragma fenv_access(on)
#elif defined(__clang__)
#pragma STDC FENV_ACCESS ON
#endif

// The game runs this code with the processor in double precision: values it keeps between steps
// are doubles, and values it stores are rounded to floats. Both are kept here as it does them.

namespace ts2::texfloat {

namespace {

// The game's constants, kept to the bit.
constexpr float bits(std::uint32_t b) {
    return std::bit_cast<float>(b);
}
constexpr float kOver31 = bits(0x3D042108), kOver63 = bits(0x3C820821), kOver255 = bits(0x3B808081),
                kOver15 = bits(0x3D888889), kThird = bits(0x3EAAAAAB), kTwoThirds = bits(0x3F2AAAAB),
                kSeventh = bits(0x3E124925), kFifth = bits(0x3E4CCCCD);
// Colours are fitted in a space that weighs red and blue less than green.
constexpr std::array<float, 3> kWeight{bits(0x3E981530), 1.0f, bits(0x3DCE6734)};
constexpr std::array<float, 3> kUnweight{bits(0x4057762E), 1.0f, bits(0x411EC1DD)};

using Rgb = std::array<float, 3>;

float stored(double v) {
    return static_cast<float>(v);
}

// While one lives, arithmetic rounds toward zero. The game switches the processor to this around
// its loops, which changes every sum and product in them, not only the final rounding.
class TowardZero {
public:
    TowardZero() : old_(std::fegetround()) { std::fesetround(FE_TOWARDZERO); }
    ~TowardZero() { std::fesetround(old_); }
    TowardZero(const TowardZero&) = delete;
    TowardZero& operator=(const TowardZero&) = delete;

private:
    int old_;
};

// A scaled value rounded half up, as the game rounds when it compresses (always under TowardZero).
int rounded(double scaled) {
    return static_cast<int>(stored(scaled + 0.5));
}

std::array<float, 4> color565(std::uint16_t c) {
    return {static_cast<float>(c >> 11) * kOver31, static_cast<float>((c >> 5) & 0x3F) * kOver63,
            static_cast<float>(c & 0x1F) * kOver31, 1.0f};
}

std::uint16_t pack565(const Rgb& c) {
    const auto unit = [](float v) { return v <= 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; };
    const Rgb u{unit(c[0]), unit(c[1]), unit(c[2])};
    const TowardZero chop;
    const int r = rounded(double{u[0]} * 31), g = rounded(double{u[1]} * 63), b = rounded(double{u[2]} * 31);
    return static_cast<std::uint16_t>((r << 11) | (g << 5) | b);
}

std::uint16_t word(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8));
}

// The colour half of a block (8 bytes). Two colours of 5:6:5 bits and two between them, or, when
// the first isn't the larger, one halfway and transparent black, in every format.
void readColors(std::span<const std::uint8_t> b, FloatBlock& out) {
    const std::uint16_t first = word(b, 0), second = word(b, 2);
    std::array<std::array<float, 4>, 4> colors{color565(first), color565(second)};
    for (int c = 0; c < 4; ++c) {
        const double d = double{colors[1][c]} - colors[0][c];
        if (second < first) {
            colors[2][c] = stored(d * kThird + colors[0][c]);
            // The game keeps red's difference for the last colour and stores the others first.
            const double kept = c == 0 ? d : double{stored(d)};
            colors[3][c] = stored(kept * kTwoThirds + colors[0][c]);
        } else {
            colors[2][c] = stored(d * 0.5 + colors[0][c]);
            colors[3][c] = 0.0f;
        }
    }
    std::uint32_t indices = static_cast<std::uint32_t>(b[4] | (b[5] << 8) | (b[6] << 16)) | (std::uint32_t{b[7]} << 24);
    for (auto& pixel : out) {
        pixel = colors[indices & 3];
        indices >>= 2;
    }
}

// The two colours the game's least-squares fit settles on for `points` (already weighed), spread
// over `count` steps (3 or 4): the box corners along the best diagonal, moved by up to 8 rounds.
std::pair<Rgb, Rgb> fitColors(const std::array<Rgb, 16>& points, int count) {
    static constexpr std::array<float, 4> kFromLow4{1.0f, kTwoThirds, kThird, 0.0f}, kFromHigh4{0.0f, kThird, kTwoThirds, 1.0f};
    static constexpr std::array<float, 4> kFromLow3{1.0f, 0.5f, 0.0f, 0.0f}, kFromHigh3{0.0f, 0.5f, 1.0f, 0.0f};
    const auto& fromLow = count == 3 ? kFromLow3 : kFromLow4;
    const auto& fromHigh = count == 3 ? kFromHigh3 : kFromHigh4;
    Rgb low = kWeight, high{0.0f, 0.0f, 0.0f};
    for (const Rgb& p : points) {
        for (int c = 0; c < 3; ++c) {
            low[c] = std::min(low[c], p[c]);
            high[c] = std::max(high[c], p[c]);
        }
    }
    const float spanR = stored(double{high[0]} - low[0]), spanG = stored(double{high[1]} - low[1]);
    const double spanB = double{high[2]} - low[2];
    const double length = (spanB * spanB + double{spanG} * spanG) + double{spanR} * spanR;
    if (length < std::numeric_limits<float>::min()) {
        return {low, high};
    }
    // Of the box's four diagonals, the one the points spread along most.
    const double inverse = 1.0 / length;
    const Rgb direction{stored(spanR * inverse), stored(spanG * inverse), stored(inverse * spanB)};
    Rgb middle{};
    for (int c = 0; c < 3; ++c) {
        middle[c] = stored((double{high[c]} + low[c]) * 0.5);
    }
    double first = 0.0;
    std::array<float, 3> spread{};
    for (const Rgb& p : points) {
        const float x = stored((double{p[0]} - middle[0]) * direction[0]);
        const float y = stored((double{p[1]} - middle[1]) * direction[1]);
        const double z = (double{p[2]} - middle[2]) * direction[2];
        double f = (double{y} + z) + x;
        first = first + f * f;
        f = (double{y} + x) - z;
        spread[0] = stored(f * f + spread[0]);
        const double xy = double{x} - y;
        f = xy + z;
        spread[1] = stored(f * f + spread[1]);
        f = xy - z;
        spread[2] = stored(f * f + spread[2]);
    }
    int best = 0;
    double most = first;
    for (int k = 1; k < 4; ++k) {
        if (most < spread[k - 1]) {
            best = k;
            most = spread[k - 1];
        }
    }
    if (best & 2) {
        std::swap(low[1], high[1]);
    }
    if (best & 1) {
        std::swap(low[2], high[2]);
    }
    constexpr float kTooClose = bits(0x39800000);  // 1/4096
    if (stored(length) < kTooClose) {
        return {low, high};
    }
    const float last = static_cast<float>(count - 1);
    const TowardZero chop;
    for (int round = 0; round < 8; ++round) {
        std::array<Rgb, 4> steps{};
        for (int i = 0; i < count; ++i) {
            for (int c = 0; c < 3; ++c) {
                steps[i][c] = stored(double{low[c]} * fromLow[i] + double{high[c]} * fromHigh[i]);
            }
        }
        const double dr = double{high[0]} - low[0], db = double{high[2]} - low[2];
        const float dg = stored(double{high[1]} - low[1]);
        const double dd = (db * db + double{dg} * dg) + dr * dr;
        if (dd < kTooClose) {
            break;
        }
        const double scale = last / dd;
        const Rgb along{stored(scale * dr), stored(dg * scale), stored(scale * db)};
        Rgb lowMove{}, highMove{};
        float lowWeight = 0.0f, highWeight = 0.0f;
        for (const Rgb& p : points) {
            const double dot = ((double{p[1]} - low[1]) * along[1] + (double{p[0]} - low[0]) * along[0]) +
                               (double{p[2]} - low[2]) * along[2];
            // The game has no lower bound here. A point far behind the low end would index before the
            // table, so it is kept at the first step.
            const int step = dot < last ? std::max(rounded(dot), 0) : count - 1;
            const double diffR = double{steps[step][0]} - p[0], diffB = double{steps[step][2]} - p[2];
            const float diffG = stored(double{steps[step][1]} - p[1]);
            const double wl = double{fromLow[step]} * 0.125, wh = double{fromHigh[step]} * 0.125;
            lowWeight = stored(wl * fromLow[step] + lowWeight);
            lowMove[0] = stored(wl * diffR + lowMove[0]);
            lowMove[1] = stored(wl * diffG + lowMove[1]);
            lowMove[2] = stored(wl * diffB + lowMove[2]);
            highWeight = stored(wh * fromHigh[step] + highWeight);
            highMove[0] = stored(wh * diffR + highMove[0]);
            highMove[1] = stored(diffG * wh + highMove[1]);
            highMove[2] = stored(wh * diffB + highMove[2]);
        }
        if (lowWeight > 0.0f) {
            const double f = -1.0 / lowWeight;
            for (int c = 0; c < 3; ++c) {
                low[c] = stored(lowMove[c] * f + low[c]);
            }
        }
        if (highWeight > 0.0f) {
            const double f = -1.0 / highWeight;
            for (int c = 0; c < 3; ++c) {
                high[c] = stored(highMove[c] * f + high[c]);
            }
        }
        constexpr double kSettled = bits(0x37800000);  // 1/65536
        bool settled = true;
        for (int c = 0; c < 3; ++c) {
            settled = settled && double{lowMove[c]} * lowMove[c] < kSettled && double{highMove[c]} * highMove[c] < kSettled;
        }
        if (settled) {
            break;
        }
    }
    return {low, high};
}

// The colour half of a block. `transparent` (DXT1) lets pixels under half alpha take the
// transparent black step.
std::array<std::uint8_t, 8> writeColors(const FloatBlock& pixels, bool transparent) {
    std::array<std::uint8_t, 8> out{};
    int count = 4;
    if (transparent) {
        int clear = 0;
        for (const auto& p : pixels) {
            clear += p[3] < 0.5f ? 1 : 0;
        }
        if (clear == 16) {
            out = {0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
            return out;
        }
        count = clear != 0 ? 3 : 4;
    }
    // The fit runs on the colours as 5:6:5 would store them.
    std::array<Rgb, 16> points{};
    {
        const TowardZero chop;
        for (std::size_t i = 0; i < 16; ++i) {
            const auto& p = pixels[i];
            const float r = stored(rounded(double{p[0]} * 31) * double{kOver31});
            const float g = stored(rounded(double{p[1]} * 63) * double{kOver63});
            points[i] = {stored(double{r} * kWeight[0]), stored(double{g} * kWeight[1]),
                         stored(rounded(double{p[2]} * 31) * double{kOver31} * kWeight[2])};
        }
    }
    const auto [low, high] = fitColors(points, count);
    const std::uint16_t a = pack565({low[0] * kUnweight[0], low[1] * kUnweight[1], low[2] * kUnweight[2]});
    const std::uint16_t b = pack565({high[0] * kUnweight[0], high[1] * kUnweight[1], high[2] * kUnweight[2]});
    const auto put = [&](std::size_t at, std::uint16_t v) {
        out[at] = static_cast<std::uint8_t>(v);
        out[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    if (count == 4 && a == b) {
        put(0, a);
        put(2, b);
        return out;
    }
    const auto weighed = [](std::uint16_t c) {
        const auto f = color565(c);
        return Rgb{f[0] * kWeight[0], f[1] * kWeight[1], f[2] * kWeight[2]};
    };
    // Four colours need the larger 5:6:5 value first, three colours the smaller.
    const bool keep = (count == 3) == (a <= b);
    const std::uint16_t first = keep ? a : b, second = keep ? b : a;
    put(0, first);
    put(2, second);
    const Rgb start = weighed(first), end = weighed(second);
    const float dr = stored(double{end[0]} - start[0]), db = stored(double{end[2]} - start[2]);
    const double dg = double{end[1]} - start[1];
    const float last = static_cast<float>(count - 1);
    const double scale = a == b ? 0.0 : last / ((double{db} * db + dg * dg) + double{dr} * dr);
    const Rgb along{stored(dr * scale), stored(scale * dg), stored(scale * db)};
    // Steps from the first colour to the second, as the block's index numbers.
    static constexpr std::array<std::uint32_t, 4> kCode4{0, 2, 3, 1}, kCode3{0, 2, 1, 0};
    const auto& code = count == 3 ? kCode3 : kCode4;
    std::uint32_t indices = 0;
    const TowardZero chop;
    for (const auto& p : pixels) {
        std::uint32_t index = 3;
        if (count != 3 || p[3] >= 0.5f) {
            const Rgb w{kWeight[0] * p[0], kWeight[1] * p[1], kWeight[2] * p[2]};
            const double dot = ((double{w[2]} - start[2]) * along[2] + (double{w[1]} - start[1]) * along[1]) +
                               (double{w[0]} - start[0]) * along[0];
            index = !(dot > 0.0) ? 0 : !(dot < last) ? 1 : code[static_cast<std::size_t>(rounded(dot))];
        }
        indices = (index << 30) | (indices >> 2);
    }
    for (int k = 0; k < 4; ++k) {
        out[4 + k] = static_cast<std::uint8_t>(indices >> (8 * k));
    }
    return out;
}

// The two alpha values the game's fit settles on for `points`, over 8 steps, or 6 steps plus fully
// clear and fully solid ones (which the fit leaves out).
std::pair<float, float> fitAlpha(const std::array<float, 16>& points, int count) {
    // The game's tables, with its last 8-step weight of 8/7.
    static constexpr std::array<float, 8> kFromLow8{1.0f, bits(0x3F5B6DB7), bits(0x3F36DB6E), bits(0x3F124925),
                                                    bits(0x3EDB6DB7), bits(0x3E924925), kSeventh, 0.0f};
    static constexpr std::array<float, 8> kFromHigh8{0.0f, kSeventh, bits(0x3E924925), bits(0x3EDB6DB7),
                                                     bits(0x3F124925), bits(0x3F36DB6E), bits(0x3F5B6DB7), bits(0x3F924925)};
    static constexpr std::array<float, 8> kFromLow6{1.0f, bits(0x3F4CCCCD), bits(0x3F19999A), bits(0x3ECCCCCD), kFifth, 0.0f};
    static constexpr std::array<float, 8> kFromHigh6{0.0f, kFifth, bits(0x3ECCCCCD), bits(0x3F19999A), bits(0x3F4CCCCD), 1.0f};
    const auto& fromLow = count == 6 ? kFromLow6 : kFromLow8;
    const auto& fromHigh = count == 6 ? kFromHigh6 : kFromHigh8;
    float low = 1.0f, high = 0.0f;
    for (const float p : points) {
        if (count == 8) {
            low = std::min(low, p);
            high = std::max(high, p);
        } else {
            if (p < low && p > 0.0f) {
                low = p;
            }
            if (p > high && p < 1.0f) {
                high = p;
            }
        }
    }
    if (count == 6 && low == high) {
        high = 1.0f;
    }
    const float last = static_cast<float>(count - 1);
    {
        const TowardZero chop;
        for (int round = 0; double{high} - low >= bits(0x3B800000); ++round) {  // 1/256
            const float scale = stored(last / (double{high} - low));
            std::array<float, 8> steps{};
            for (int i = 0; i < count; ++i) {
                steps[i] = stored(double{high} * fromHigh[i] + double{low} * fromLow[i]);
            }
            if (count == 6) {
                steps[6] = 0.0f;
                steps[7] = 1.0f;
            }
            float lowMove = 0.0f, highMove = 0.0f, lowWeight = 0.0f, highWeight = 0.0f;
            for (const float p : points) {
                const double dot = (double{p} - low) * scale;
                int step = 0;
                if (dot > 0.0) {
                    if (dot < last) {
                        step = rounded(dot);
                    } else {
                        step = count - 1;
                        if (count == 6 && (double{high} + 1.0) * 0.5 <= p) {
                            continue;  // nearer fully solid
                        }
                    }
                } else if (count == 6 && !(double{low} * 0.5 < p)) {
                    continue;  // nearer fully clear
                }
                const double diff = double{p} - steps[step];
                lowMove = stored(diff * fromLow[step] + lowMove);
                lowWeight = stored(double{fromLow[step]} * fromLow[step] + lowWeight);
                highMove = stored(diff * fromHigh[step] + highMove);
                highWeight = stored(double{fromHigh[step]} * fromHigh[step] + highWeight);
            }
            if (lowWeight > 0.0f) {
                low = stored(low - double{lowMove} / lowWeight);
            }
            if (highWeight > 0.0f) {
                high = stored(high - double{highMove} / highWeight);
            }
            if (high < low) {
                std::swap(low, high);
            }
            constexpr double kSettled = bits(0x3C800000);  // 1/64
            if ((double{lowMove} * lowMove < kSettled && double{highMove} * highMove < kSettled) || round + 1 > 7) {
                break;
            }
        }
    }
    const auto unit = [](float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; };
    return {unit(low), unit(high)};
}

// The DXT5 alpha half of a block (8 bytes).
std::array<std::uint8_t, 8> writeAlpha(const FloatBlock& pixels) {
    std::array<float, 16> points{};
    float low = pixels[0][3], high = pixels[0][3];
    {
        const TowardZero chop;
        for (std::size_t i = 0; i < 16; ++i) {
            points[i] = stored(rounded(double{pixels[i][3]} * 255) * double{kOver255});
            if (points[i] < low) {
                low = points[i];
            } else if (high < points[i]) {
                high = points[i];
            }
        }
    }
    std::array<std::uint8_t, 8> out{};
    if (low == 1.0f) {
        out[0] = out[1] = 0xFF;
        return out;
    }
    const int count = low == 0.0f || high == 1.0f ? 6 : 8;
    const auto [fitLow, fitHigh] = fitAlpha(points, count);
    std::uint8_t lowByte = 0, highByte = 0;
    {
        const TowardZero chop;
        lowByte = static_cast<std::uint8_t>(rounded(double{fitLow} * 255));
        highByte = static_cast<std::uint8_t>(rounded(double{fitHigh} * 255));
    }
    const float lowValue = static_cast<float>(lowByte) * kOver255, highValue = static_cast<float>(highByte) * kOver255;
    std::array<float, 8> steps{};
    // The block's index numbers for the steps from the first value to the second.
    static constexpr std::array<std::uint32_t, 8> kCode8{0, 2, 3, 4, 5, 6, 7, 1}, kCode6{0, 2, 3, 4, 5, 1, 0, 0};
    if (count == 8) {
        if (lowByte == highByte) {
            out[0] = lowByte;
            out[1] = highByte;
            return out;
        }
        out[0] = highByte;
        out[1] = lowByte;
        steps[0] = highValue;
        steps[1] = lowValue;
        for (int i = 1; i < 7; ++i) {
            steps[i + 1] = stored((double(7 - i) * highValue + double(i) * lowValue) * kSeventh);
        }
    } else {
        out[0] = lowByte;
        out[1] = highByte;
        steps[0] = lowValue;
        steps[1] = highValue;
        for (int i = 1; i < 5; ++i) {
            steps[i + 1] = stored((double(5 - i) * lowValue + double(i) * highValue) * kFifth);
        }
        steps[6] = 0.0f;
        steps[7] = 1.0f;
    }
    const auto& code = count == 8 ? kCode8 : kCode6;
    const float last = static_cast<float>(count - 1);
    const float scale = steps[0] == steps[1] ? 0.0f : stored(last / (double{steps[1]} - steps[0]));
    const TowardZero chop;
    for (std::size_t half = 0; half < 2; ++half) {
        std::uint32_t indices = 0;
        for (std::size_t i = half * 8; i < half * 8 + 8; ++i) {
            const float a = pixels[i][3];
            const double dot = (double{a} - steps[0]) * scale;
            std::uint32_t index = 0;
            if (dot > 0.0) {
                index = dot < last ? code[static_cast<std::size_t>(rounded(dot))]
                        : count == 6 && (double{steps[1]} + 1.0) * 0.5 <= a ? 7 : 1;
            } else if (count == 6 && !(double{steps[0]} * 0.5 < a)) {
                index = 6;
            }
            indices = (indices >> 3) | (index << 21);
        }
        for (int k = 0; k < 3; ++k) {
            out[2 + half * 3 + k] = static_cast<std::uint8_t>(indices >> (8 * k));
        }
    }
    return out;
}

std::size_t blockBytes(std::uint32_t format) {
    return format == kDxt1 ? 8 : 16;
}

bool isDxt(std::uint32_t format) {
    return format == kDxt1 || format == kDxt3 || format == kDxt5;
}

// Bytes per pixel of a raw format, 0 for others.
std::size_t rawBytes(std::uint32_t format) {
    switch (format) {
    case kRaw32: return 4;
    case kRaw24:
    case kRaw24Too: return 3;
    case kAlpha8: return 1;
    default: return 0;
    }
}

std::vector<float> readRaw(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height, std::size_t bytes) {
    const std::size_t pixels = std::size_t{width} * height;
    if (data.size() / bytes < pixels) {
        return {};
    }
    std::vector<float> out(pixels * 4);
    for (std::size_t i = 0; i < pixels; ++i) {
        const std::uint8_t* s = &data[i * bytes];
        float* p = &out[i * 4];
        if (bytes == 1) {
            p[0] = p[1] = p[2] = 0.0f;
            p[3] = static_cast<float>(s[0]) * kOver255;
            continue;
        }
        p[0] = static_cast<float>(s[2]) * kOver255;
        p[1] = static_cast<float>(s[1]) * kOver255;
        p[2] = static_cast<float>(s[0]) * kOver255;
        p[3] = bytes == 4 ? static_cast<float>(s[3]) * kOver255 : 1.0f;
    }
    return out;
}

std::vector<std::uint8_t> writeRaw(std::span<const float> rgba, std::uint32_t width, std::uint32_t height, std::size_t bytes) {
    const std::size_t pixels = std::size_t{width} * height;
    std::vector<std::uint8_t> out(pixels * bytes);
    const TowardZero chop;
    const auto byte = [](float v) {
        const float scaled = stored(double{v} * 255);
        return static_cast<std::uint8_t>(std::clamp(rounded(scaled), 0, 255));
    };
    for (std::size_t i = 0; i < pixels; ++i) {
        const float* p = &rgba[i * 4];
        std::uint8_t* d = &out[i * bytes];
        if (bytes == 1) {
            d[0] = byte(p[3]);
            continue;
        }
        d[0] = byte(p[2]);
        d[1] = byte(p[1]);
        d[2] = byte(p[0]);
        if (bytes == 4) {
            d[3] = byte(p[3]);
        }
    }
    return out;
}

} // namespace

FloatBlock readBlock(std::uint32_t format, std::span<const std::uint8_t> block) {
    FloatBlock out{};
    if (!isDxt(format) || block.size() < blockBytes(format)) {
        return out;
    }
    if (format == kDxt1) {
        readColors(block, out);
        return out;
    }
    readColors(block.subspan(8), out);
    if (format == kDxt3) {
        for (std::size_t i = 0; i < 16; ++i) {
            const std::uint8_t nibble = (block[i / 2] >> (4 * (i % 2))) & 0xF;
            out[i][3] = static_cast<float>(nibble) * kOver15;
        }
        return out;
    }
    std::array<float, 8> alpha{static_cast<float>(block[0]) * kOver255, static_cast<float>(block[1]) * kOver255};
    if (block[1] < block[0]) {
        for (int i = 1; i < 7; ++i) {
            alpha[i + 1] = stored((double(7 - i) * alpha[0] + double(i) * alpha[1]) * kSeventh);
        }
    } else {
        for (int i = 1; i < 5; ++i) {
            alpha[i + 1] = stored((double(5 - i) * alpha[0] + double(i) * alpha[1]) * kFifth);
        }
        alpha[6] = 0.0f;
        alpha[7] = 1.0f;
    }
    for (std::size_t half = 0; half < 2; ++half) {
        std::uint32_t indices = block[2 + half * 3] | (block[3 + half * 3] << 8) | (block[4 + half * 3] << 16);
        for (std::size_t i = half * 8; i < half * 8 + 8; ++i) {
            out[i][3] = alpha[indices & 7];
            indices >>= 3;
        }
    }
    return out;
}

std::vector<std::uint8_t> writeBlock(std::uint32_t format, const FloatBlock& pixels) {
    if (!isDxt(format)) {
        return {};
    }
    std::vector<std::uint8_t> out;
    if (format == kDxt1) {
        const auto colors = writeColors(pixels, true);
        return {colors.begin(), colors.end()};
    }
    if (format == kDxt3) {
        out.assign(8, 0);
        const TowardZero chop;
        for (std::size_t i = 0; i < 16; ++i) {
            const auto nibble = static_cast<std::uint8_t>(rounded(double{pixels[i][3]} * 15) & 0xF);
            out[i / 2] = static_cast<std::uint8_t>(out[i / 2] | (nibble << (4 * (i % 2))));
        }
    } else {
        const auto alpha = writeAlpha(pixels);
        out.assign(alpha.begin(), alpha.end());
    }
    const auto colors = writeColors(pixels, false);
    out.insert(out.end(), colors.begin(), colors.end());
    return out;
}

bool readsFormat(std::uint32_t format) {
    return isDxt(format) || rawBytes(format) != 0;
}

std::vector<float> readImage(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
                             std::uint32_t format) {
    if (!readsFormat(format) || width == 0 || height == 0) {
        return {};
    }
    if (const std::size_t bytes = rawBytes(format); bytes != 0) {
        return readRaw(data, width, height, bytes);
    }
    const std::size_t blocksX = (width + 3) / 4, blocksY = (height + 3) / 4, size = blockBytes(format);
    if (data.size() / size < blocksX * blocksY) {
        return {};
    }
    std::vector<float> out(std::size_t{width} * height * 4);
    for (std::size_t by = 0; by < blocksY; ++by) {
        for (std::size_t bx = 0; bx < blocksX; ++bx) {
            const auto block = readBlock(format, data.subspan((by * blocksX + bx) * size, size));
            for (std::size_t i = 0; i < 16; ++i) {
                const std::size_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                if (x < width && y < height) {
                    std::copy(block[i].begin(), block[i].end(), out.begin() + static_cast<std::ptrdiff_t>((y * width + x) * 4));
                }
            }
        }
    }
    return out;
}

std::vector<std::uint8_t> writeImage(std::span<const float> rgba, std::uint32_t width, std::uint32_t height,
                                     std::uint32_t format) {
    if (!readsFormat(format) || width == 0 || height == 0 || rgba.size() < std::size_t{width} * height * 4) {
        return {};
    }
    if (const std::size_t bytes = rawBytes(format); bytes != 0) {
        return writeRaw(rgba, width, height, bytes);
    }
    // Which of a block's first pixels fills each place past a short side.
    static constexpr std::array<std::size_t, 4> kFill{0, 0, 0, 1};
    const auto inside = [](std::size_t at, std::size_t count) {
        while (at >= count) {
            at = kFill[at];
        }
        return at;
    };
    const std::size_t blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
    std::vector<std::uint8_t> out;
    out.reserve(blocksX * blocksY * blockBytes(format));
    for (std::size_t by = 0; by < blocksY; ++by) {
        for (std::size_t bx = 0; bx < blocksX; ++bx) {
            const std::size_t across = std::min<std::size_t>(4, width - bx * 4), down = std::min<std::size_t>(4, height - by * 4);
            FloatBlock block{};
            for (std::size_t y = 0; y < 4; ++y) {
                for (std::size_t x = 0; x < 4; ++x) {
                    const std::size_t at = ((by * 4 + inside(y, down)) * width + bx * 4 + inside(x, across)) * 4;
                    block[y * 4 + x] = {rgba[at], rgba[at + 1], rgba[at + 2], rgba[at + 3]};
                }
            }
            const auto bytes = writeBlock(format, block);
            out.insert(out.end(), bytes.begin(), bytes.end());
        }
    }
    return out;
}

} // namespace ts2::texfloat
