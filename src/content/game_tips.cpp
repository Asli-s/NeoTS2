#include "content/game_tips.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <cstring>
#include <exception>
#include <map>
#include <utility>

namespace ts2::content {

namespace {

constexpr std::uint32_t kTipType = 0xB1827A47, kTipGroup = 0x7FE066DD, kTipStrings = 0x12D;
constexpr std::size_t kRecordSize = 14;

template <typename T>
T readAt(std::span<const std::uint8_t> bytes, std::size_t at) {
    T value{};
    std::memcpy(&value, bytes.data() + at, sizeof(T));
    return value;
}

std::string stringAt(const std::vector<const str::Entry*>& texts, std::int16_t number) {
    if (number < 1 || static_cast<std::size_t>(number) > texts.size() || texts[number - 1] == nullptr) {
        return {};
    }
    return str::asUtf8(texts[number - 1]->value);
}

} // namespace

std::optional<GameTipRecord> parseGameTipRecord(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kRecordSize) {
        return std::nullopt;
    }
    GameTipRecord r;
    r.version = readAt<std::uint16_t>(bytes, 0);
    r.name = r.version > 1 ? readAt<std::int16_t>(bytes, 2) : std::int16_t{0};
    r.title = readAt<std::int16_t>(bytes, 4);
    r.body = readAt<std::int16_t>(bytes, 6);
    r.product = readAt<std::uint16_t>(bytes, 8);
    r.image = readAt<std::uint32_t>(bytes, 10);
    return r;
}

std::vector<GameTip> readGameTips(const std::vector<Product>& products, std::uint8_t language) {
    std::map<std::uint32_t, GameTipRecord> records;
    std::optional<str::StringTable> strings;
    for (const auto& product : inGameOrder(products)) {
        for (const auto& file : product.objectPackages) {
            try {
                dbpf::Package package(file);
                for (const auto& entry : package.entries()) {
                    if (entry.key.group != kTipGroup) {
                        continue;
                    }
                    if (entry.key.type == kTipType) {
                        if (const auto record = parseGameTipRecord(package.read(entry))) {
                            records[entry.key.instance] = *record;
                        }
                    } else if (entry.key.type == types::kStringTable && entry.key.instance == kTipStrings) {
                        const auto bytes = package.read(entry);
                        strings = str::parse(bytes);
                    }
                }
            } catch (const std::exception&) {
                diag::warnOnce("game tips: an objects package could not be read, so its tips are left out");
            }
        }
    }
    std::vector<GameTip> tips;
    if (!strings) {
        return tips;
    }
    const auto texts = strings->inLanguage(language);
    for (const auto& [id, r] : records) {
        GameTip tip{id, r.product, stringAt(texts, r.name), stringAt(texts, r.title), stringAt(texts, r.body), r.image};
        if (tip.name.empty()) {
            tip.name = tip.title;
        }
        tips.push_back(std::move(tip));
    }
    return tips;
}

} // namespace ts2::content
