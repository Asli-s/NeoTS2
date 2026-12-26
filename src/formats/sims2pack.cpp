#include "formats/sims2pack.hpp"

#include "formats/long_path.hpp"
#include "formats/qfs.hpp"
#include "formats/str.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace ts2::sims2pack {

namespace {

constexpr std::string_view kSignature = "Sims2 Packager 1.0";
constexpr std::uint32_t kPackageInfoType = 0xCDB467B8, kPackageInfoGroup = 3, kPackageInfoInstance = 1;
constexpr std::uint32_t kCompressionDirectory = 0xE86B1EEF;

// The packs of the last game version as string ids of their names (text group, table, string). The
// game lists them all whatever is installed.
constexpr std::uint32_t kPackNames = 2141707388;  // 0x7FA7DC7C
constexpr std::array<std::pair<int, int>, 18> kPacks{{{153, 1}, {182, 1}, {222, 1}, {272, 1}, {1, 5}, {1, 6}, {1, 7}, {1, 8}, {1, 9},
                                                      {1, 10}, {1, 11}, {1, 12}, {1, 13}, {1, 14}, {1, 15}, {1, 16}, {1, 17}, {1, 18}}};
constexpr int kCodeVersion = 17;

using Digest = std::array<std::uint8_t, 16>;

const std::array<Digest, 256>& table() {
    static const std::array<Digest, 256> made = [] {
        constexpr Digest kPolynomial{0xA0, 0, 0, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        std::array<Digest, 256> out{};
        for (std::size_t i = 0; i < out.size(); ++i) {
            Digest& d = out[i];
            d[0] = static_cast<std::uint8_t>(i);
            for (int bit = 0; bit < 8; ++bit) {
                const bool carry = (d[0] & 0x80) != 0;
                for (std::size_t b = 0; b < d.size(); ++b) {
                    const int next = b + 1 < d.size() ? d[b + 1] >> 7 : 0;
                    d[b] = static_cast<std::uint8_t>((d[b] << 1 | next) ^ (carry ? kPolynomial[b] : 0));
                }
            }
        }
        return out;
    }();
    return made;
}

// A package info resource: a count, then each name and value with 32-bit lengths. Empty when broken.
std::vector<std::pair<std::string, std::string>> packageInfo(std::span<const std::uint8_t> data) {
    std::size_t at = 0;
    const auto u32 = [&]() -> std::optional<std::uint32_t> {
        if (data.size() - at < 4) {
            return std::nullopt;
        }
        std::uint32_t v = 0;
        std::memcpy(&v, data.data() + at, 4);
        at += 4;
        return v;
    };
    const auto text = [&]() -> std::optional<std::string> {
        const auto size = u32();
        if (!size || *size > data.size() - at) {
            return std::nullopt;
        }
        std::string out(reinterpret_cast<const char*>(data.data() + at), *size);
        at += *size;
        return out;
    };
    std::vector<std::pair<std::string, std::string>> out;
    const auto count = u32();
    for (std::uint32_t i = 0; count && i < *count; ++i) {
        auto name = text();
        auto value = name ? text() : std::nullopt;
        if (!value) {
            return {};
        }
        std::transform(name->begin(), name->end(), name->begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
        out.emplace_back(std::move(*name), std::move(*value));
    }
    return out;
}

bool isHex(std::string_view s) { return s.size() == 32 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos; }

Identity identify(std::vector<std::pair<dbpf::ResourceKey, std::size_t>> keys, const std::function<std::vector<std::uint8_t>(std::size_t)>& read) {
    Identity out;
    for (const auto& [key, place] : keys) {
        if (key.type != kPackageInfoType || key.group != kPackageInfoGroup || key.instance != kPackageInfoInstance) {
            continue;
        }
        for (auto& [name, value] : packageInfo(read(place))) {
            if (name == "crc" && isHex(value)) {
                std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c); });
                out.checksum = value;
            } else if (name == "version" && !value.empty() && value.find_first_not_of("0123456789") == std::string::npos) {
                out.version = value;
            }
        }
    }
    if (!out.checksum.empty()) {
        return out;
    }
    std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) {
        return std::tie(a.first.type, a.first.group, a.first.instance) < std::tie(b.first.type, b.first.group, b.first.instance);
    });
    Checksum sum;
    for (const auto& [key, place] : keys) {
        if (key.type != kCompressionDirectory) {
            sum.add(read(place));
        }
    }
    out.checksum = sum.text();
    return out;
}

std::string escaped(std::string_view text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string cdata(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' && c != '\r') {
            continue;
        }
        if (c == '>' && out.ends_with("]]")) {
            out += "]]><![CDATA[";
        }
        out += c;
    }
    return out;
}

// CON, NUL, COM1 and so on, whatever follows the first dot.
bool deviceName(std::string_view name) {
    std::string base(name.substr(0, name.find('.')));
    while (!base.empty() && base.back() == ' ') {
        base.pop_back();
    }
    std::transform(base.begin(), base.end(), base.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
    const bool numbered = base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '0' && base[3] <= '9';
    return numbered || base == "con" || base == "prn" || base == "aux" || base == "nul";
}

} // namespace

void Checksum::add(std::span<const std::uint8_t> bytes) {
    const auto& steps = table();
    for (const std::uint8_t byte : bytes) {
        const Digest& step = steps[state_[0] ^ byte];
        for (std::size_t i = 0; i + 1 < state_.size(); ++i) {
            state_[i] = state_[i + 1] ^ step[i];
        }
        state_.back() = step.back();
    }
}

std::string Checksum::text() const {
    std::string out;
    for (const std::uint8_t byte : state_) {
        out += std::format("{:02x}", byte);
    }
    return out;
}

Identity identify(dbpf::Package& package, std::uint32_t localGroup) {
    constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
    std::vector<std::pair<dbpf::ResourceKey, std::size_t>> keys;
    for (std::size_t i = 0; i < package.entries().size(); ++i) {
        dbpf::ResourceKey key = package.entries()[i].key;
        if (key.group == kLocalGroup) {
            key.group = localGroup;
        }
        keys.emplace_back(key, i);
    }
    return identify(std::move(keys), [&](std::size_t i) { return package.read(package.entries()[i]); });
}

Identity identify(const dbpf::PackageImage& package) {
    std::vector<std::pair<dbpf::ResourceKey, std::size_t>> keys;
    for (std::size_t i = 0; i < package.resources.size(); ++i) {
        keys.emplace_back(package.resources[i].key, i);
    }
    return identify(std::move(keys), [&](std::size_t i) {
        const auto& r = package.resources[i];
        return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
    });
}

std::vector<std::uint8_t> header(std::span<const PackedFile> files, PackKind kind) {
    std::string xml = std::format("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Sims2Package type=\"{}\">\n  <ArchiveVersion>1</ArchiveVersion>\n",
                                  kind == PackKind::Lot ? "Lot" : "Sim");
    if (kind == PackKind::Lot) {
        xml += "  <GameVersion>";
        for (std::size_t i = 0; i < kPacks.size(); ++i) {
            xml += std::format("{}{}.{}.{}", i == 0 ? "" : ",", kPackNames, kPacks[i].first, kPacks[i].second);
        }
        xml += "</GameVersion>\n";
    }
    xml += std::format("  <CodeVersion>{}</CodeVersion>\n", kCodeVersion);
    std::uint64_t offset = 0;
    for (const PackedFile& file : files) {
        xml += std::format("  <PackagedFile>\n    <Name>{}</Name>\n    <Length>{}</Length>\n    <Type>{}</Type>\n    <Identifiers>\n"
                           "      <Crc>{}</Crc>\n      <Guid>{}</Guid>\n      <Version>{}</Version>\n    </Identifiers>\n"
                           "    <Offset>{}</Offset>\n    <DisplayName><![CDATA[]]></DisplayName>\n    <Description><![CDATA[{}]]></Description>\n  </PackagedFile>\n",
                           escaped(file.name), file.size, file.type, file.identity.checksum, file.identity.checksum, file.identity.version, offset, cdata(file.description));
        offset += file.size;
    }
    xml += "</Sims2Package>";
    const std::uint64_t start = kSignature.size() + 4 + xml.size();
    if (start + offset > 0xFFFFFFFFu) {
        throw std::runtime_error("the packages are over 4 GB");
    }
    std::vector<std::uint8_t> out(kSignature.begin(), kSignature.end());
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(start >> (8 * i)));
    }
    out.insert(out.end(), xml.begin(), xml.end());
    return out;
}

void write(const std::filesystem::path& target, std::span<const PackedFile> files, PackKind kind) {
    const std::filesystem::path longTarget = files::longPath(target);
    if (std::filesystem::exists(longTarget)) {
        throw std::runtime_error("the file is there already");
    }
    try {
        std::ofstream out(longTarget, std::ios::binary);
        const auto put = [&](std::span<const std::uint8_t> bytes) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!out) {
                throw std::runtime_error("the file can't be written");
            }
        };
        put(header(files, kind));
        std::vector<std::uint8_t> buffer(1 << 20);
        for (const PackedFile& file : files) {
            if (file.source.empty()) {
                if (file.bytes.size() != file.size) {
                    throw std::runtime_error("a package's size is wrong: " + file.name);
                }
                put(file.bytes);
                continue;
            }
            std::ifstream in(files::longPath(file.source), std::ios::binary);
            std::uint64_t left = file.size;
            while (left > 0) {
                const auto part = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
                if (!in.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(part))) {
                    throw std::runtime_error("a package can't be read: " + file.name);
                }
                put(std::span(buffer).first(part));
                left -= part;
            }
        }
        out.close();
        if (!out) {
            throw std::runtime_error("the file can't be written");
        }
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(longTarget, ignored);
        throw;
    }
}

std::filesystem::path newFile(const std::filesystem::path& folder, std::string name, const char* unnamed) {
    for (char& c : name) {
        if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) {
            c = '_';
        }
    }
    if (deviceName(name)) {
        name.insert(0, "_");
    }
    const bool usable = !name.empty() && str::asUtf8(name) == name;
    const std::filesystem::path stem = folder / (usable ? paths::pathFromUtf8(name).value_or(unnamed) : std::filesystem::path(unnamed));
    auto target = std::filesystem::path(stem) += ".Sims2Pack";
    for (int n = 1; std::filesystem::exists(files::longPath(target)); ++n) {
        target = std::filesystem::path(stem) += std::format("_{}.Sims2Pack", n);
    }
    return target;
}

} // namespace ts2::sims2pack
