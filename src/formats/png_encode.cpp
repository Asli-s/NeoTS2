#include "formats/png_encode.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>

namespace ts2::image {

namespace {

constexpr std::size_t kPixel = 4;  // bytes

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>(v >> shift));
    }
}

std::uint32_t crcOf(std::span<const std::uint8_t> data) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < t.size(); ++n) {
            std::uint32_t c = n;
            for (int bit = 0; bit < 8; ++bit) {
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            t[n] = c;
        }
        return t;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : data) {
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

void chunk(std::vector<std::uint8_t>& out, std::string_view name, std::span<const std::uint8_t> data) {
    if (data.size() > std::numeric_limits<std::int32_t>::max()) {
        throw std::invalid_argument("png: the picture is too large");
    }
    put32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t from = out.size();
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crcOf(std::span(out).subspan(from)));
}

int paeth(int left, int up, int corner) {
    const int guess = left + up - corner;
    const int byLeft = std::abs(guess - left), byUp = std::abs(guess - up), byCorner = std::abs(guess - corner);
    return byLeft <= byUp && byLeft <= byCorner ? left : byUp <= byCorner ? up : corner;
}

// Each row after its filter number, the filter that leaves the smallest differences.
std::vector<std::uint8_t> filteredRows(const tga::Pixels& image) {
    constexpr int kFilters = 5;
    const std::size_t stride = std::size_t{image.width} * kPixel;
    std::vector<std::uint8_t> out;
    out.reserve((stride + 1) * image.height);
    std::vector<std::uint8_t> row(stride), best(stride);
    for (std::size_t y = 0; y < image.height; ++y) {
        const std::uint8_t* here = image.rgba.data() + y * stride;
        std::size_t least = std::numeric_limits<std::size_t>::max();
        int chosen = 0;
        for (int filter = 0; filter < kFilters; ++filter) {
            std::size_t sum = 0;
            for (std::size_t x = 0; x < stride; ++x) {
                const int left = x >= kPixel ? here[x - kPixel] : 0;
                const int up = y > 0 ? *(here + x - stride) : 0;
                const int corner = x >= kPixel && y > 0 ? *(here + x - stride - kPixel) : 0;
                const std::array<int, kFilters> guesses{0, left, up, (left + up) / 2, paeth(left, up, corner)};
                row[x] = static_cast<std::uint8_t>(here[x] - guesses[static_cast<std::size_t>(filter)]);
                sum += static_cast<std::size_t>(std::abs(static_cast<std::int8_t>(row[x])));
            }
            if (sum < least) {
                least = sum;
                chosen = filter;
                best.swap(row);
            }
        }
        out.push_back(static_cast<std::uint8_t>(chosen));
        out.insert(out.end(), best.begin(), best.end());
    }
    return out;
}

class BitWriter {
public:
    explicit BitWriter(std::vector<std::uint8_t>& out) : out_(out) {}

    void put(std::uint32_t bits, int count) {
        held_ |= static_cast<std::uint64_t>(bits) << used_;
        used_ += count;
        while (used_ >= 8) {
            out_.push_back(static_cast<std::uint8_t>(held_));
            held_ >>= 8;
            used_ -= 8;
        }
    }
    // Huffman codes go highest bit first.
    void putCode(std::uint32_t code, int count) {
        std::uint32_t turned = 0;
        for (int i = 0; i < count; ++i) {
            turned = turned << 1 | (code >> i & 1);
        }
        put(turned, count);
    }
    void finish() {
        if (used_ > 0) {
            put(0, 8 - used_);
        }
    }

private:
    std::vector<std::uint8_t>& out_;
    std::uint64_t held_ = 0;
    int used_ = 0;
};

void putSymbol(BitWriter& bits, std::uint32_t symbol) {
    if (symbol < 144) {
        bits.putCode(0x30 + symbol, 8);
    } else if (symbol < 256) {
        bits.putCode(0x190 + symbol - 144, 9);
    } else if (symbol < 280) {
        bits.putCode(symbol - 256, 7);
    } else {
        bits.putCode(0xC0 + symbol - 280, 8);
    }
}

constexpr std::array<std::uint16_t, 29> kLengths{3,  4,  5,  6,  7,  8,  9,  10, 11, 13,  15,  17,  19,  23, 27,
                                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<std::uint8_t, 29> kLengthBits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<std::uint16_t, 30> kDistances{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                                   193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<std::uint8_t, 30> kDistanceBits{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void putMatch(BitWriter& bits, std::size_t length, std::size_t distance) {
    const auto l = static_cast<std::size_t>(std::upper_bound(kLengths.begin(), kLengths.end(), length) - kLengths.begin()) - 1;
    putSymbol(bits, static_cast<std::uint32_t>(257 + l));
    bits.put(static_cast<std::uint32_t>(length - kLengths[l]), kLengthBits[l]);
    const auto d = static_cast<std::size_t>(std::upper_bound(kDistances.begin(), kDistances.end(), distance) - kDistances.begin()) - 1;
    bits.putCode(static_cast<std::uint32_t>(d), 5);
    bits.put(static_cast<std::uint32_t>(distance - kDistances[d]), kDistanceBits[d]);
}

// One deflate block in the fixed code.
void deflate(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> data) {
    constexpr std::size_t kWindow = 32768, kLongest = 258, kShortest = 3, kSlots = 1 << 15;
    constexpr int kTries = 32;
    constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> latest(kSlots, kNone), before(kWindow, kNone);
    const auto slot = [&](std::size_t at) { return (data[at] << 10 ^ data[at + 1] << 5 ^ data[at + 2]) & (kSlots - 1); };
    const auto note = [&](std::size_t at) {
        if (at + kShortest <= data.size()) {
            auto& head = latest[static_cast<std::size_t>(slot(at))];
            before[at % kWindow] = head;
            head = at;
        }
    };
    BitWriter bits(out);
    bits.put(1, 1);  // the last block
    bits.put(1, 2);  // fixed code
    for (std::size_t at = 0; at < data.size();) {
        std::size_t length = 0, distance = 0;
        if (at + kShortest <= data.size()) {
            const std::size_t most = std::min(kLongest, data.size() - at);
            std::size_t from = latest[static_cast<std::size_t>(slot(at))];
            for (int i = 0; i < kTries && from != kNone && at - from < kWindow && length < most; ++i) {
                const auto same = static_cast<std::size_t>(
                    std::mismatch(data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(at + most),
                                  data.begin() + static_cast<std::ptrdiff_t>(from)).first - data.begin()) - at;
                if (same > length) {
                    length = same;
                    distance = at - from;
                }
                from = before[from % kWindow];
            }
        }
        if (length < kShortest) {
            putSymbol(bits, data[at]);
            length = 1;
        } else {
            putMatch(bits, length, distance);
        }
        for (const std::size_t end = at + length; at < end; ++at) {
            note(at);
        }
    }
    constexpr std::uint32_t kEnd = 256;
    putSymbol(bits, kEnd);
    bits.finish();
}

std::uint32_t adler32(std::span<const std::uint8_t> data) {
    constexpr std::uint32_t kPrime = 65521;
    std::uint32_t a = 1, b = 0;
    for (const std::uint8_t byte : data) {
        a = (a + byte) % kPrime;
        b = (b + a) % kPrime;
    }
    return b << 16 | a;
}

} // namespace

std::vector<std::uint8_t> encodePng(const tga::Pixels& image) {
    if (image.width == 0 || image.height == 0 || image.width > tga::kMaxSide || image.height > tga::kMaxSide ||
        image.rgba.size() != std::size_t{image.width} * image.height * kPixel) {
        throw std::invalid_argument("png: the picture's pixels don't fill it");
    }
    std::vector<std::uint8_t> file{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<std::uint8_t> header;
    put32(header, image.width);
    put32(header, image.height);
    // 8 bits a channel, RGBA, no interlacing.
    header.insert(header.end(), {8, 6, 0, 0, 0});
    chunk(file, "IHDR", header);
    const std::vector<std::uint8_t> rows = filteredRows(image);
    std::vector<std::uint8_t> packed{0x78, 0x01};
    deflate(packed, rows);
    put32(packed, adler32(rows));
    chunk(file, "IDAT", packed);
    chunk(file, "IEND", {});
    return file;
}

} // namespace ts2::image
