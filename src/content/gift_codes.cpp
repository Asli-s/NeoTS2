#include "content/gift_codes.hpp"

#include "content/household_wardrobes.hpp"
#include "content/install.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_append.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <exception>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

constexpr std::size_t kNumbers = 128;
constexpr int kMaxReward = 50;
constexpr std::uint32_t kStringTable = 0x53545223, kThisPackage = 0xFFFFFFFF;
// More rewards, or more codes in a file, than any real file has.
constexpr std::size_t kMaxRewards = 256, kMaxCodes = 4096;

using Numbers = std::array<std::uint16_t, kGiftCodeLength>;

// The characters codes and their names are made of, by their number. A code itself uses only the first 32,
// which leave out O, 0, 5 and S as they look alike.
const std::array<char32_t, kNumbers>& alphabet() {
    static const auto letters = [] {
        std::array<char32_t, kNumbers> out{};
        std::size_t at = 0;
        for (const char c : std::string_view("12346789ABCDEFGHIJKLMNPQRTUVWXYZO05Sabcdefghijklmnopqrstuvwxyz")) {
            out[at++] = static_cast<unsigned char>(c);
        }
        for (const char32_t c : {0xC0, 0xC1, 0xC4, 0xC6, 0xC8, 0xC9, 0xCC, 0xCD, 0xD1, 0xD2, 0xD3, 0xD6, 0xD9, 0xDA, 0xDC, 0x152, 0xE0, 0xE1, 0xE2, 0xE4, 0xE6,
                                 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF, 0xF1, 0xF2, 0xF3, 0xF4, 0xF6, 0xF9, 0xFA, 0xFB, 0xFC, 0xDF, 0x153}) {
            out[at++] = c;
        }
        for (const char c : std::string_view(" -.!@#~%^&*()+=:;,\\/?'\"{}")) {
            out[at++] = static_cast<unsigned char>(c);
        }
        return out;
    }();
    return letters;
}

// The characters of a UTF-8 text. A byte that isn't part of one stands for itself.
std::vector<char32_t> characters(std::string_view text) {
    std::vector<char32_t> out;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        const std::size_t length = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC2 ? 2 : 1;
        char32_t c = length == 1 ? first : first & (0x7F >> length);
        std::size_t read = 1;
        while (read < length && i + read < text.size() && (static_cast<unsigned char>(text[i + read]) & 0xC0) == 0x80) {
            c = c << 6 | (static_cast<unsigned char>(text[i + read]) & 0x3F);
            ++read;
        }
        if (read < length) {
            c = first;
            read = 1;
        }
        out.push_back(c);
        i += read;
    }
    return out;
}

void addCharacter(std::string& text, char32_t c) {
    if (c < 0x80) {
        text += static_cast<char>(c);
    } else {
        text += static_cast<char>(0xC0 | c >> 6);
        text += static_cast<char>(0x80 | (c & 0x3F));
    }
}

std::string_view trimmed(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (!text.empty() && space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

// An underscore is written as a space, and a character outside the alphabet as its first one.
std::uint16_t numberOf(char32_t c) {
    const auto& letters = alphabet();
    const auto found = std::find(letters.begin(), letters.end(), c == '_' ? U' ' : c);
    return found == letters.end() ? std::uint16_t{0} : static_cast<std::uint16_t>(found - letters.begin());
}

// The four numbers that guard a code: the CRC-32 of the first nine bytes of its numbers, two bytes each, so of the
// name's first four characters and a half.
std::array<std::uint16_t, 4> checksum(const Numbers& n) {
    std::uint32_t crc = 0xFFFFFFFF;
    for (std::size_t i = 0; i < 9; ++i) {
        crc ^= static_cast<std::uint8_t>(i % 2 == 0 ? n[i / 2] : n[i / 2] >> 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
        }
    }
    crc = ~crc;
    return {static_cast<std::uint16_t>(crc >> 24 & 0x7F), static_cast<std::uint16_t>(crc >> 16 & 0x7F), static_cast<std::uint16_t>(crc >> 8 & 0x7F),
            static_cast<std::uint16_t>(crc & 0x7F)};
}

// The bits a code spreads: the first ten numbers, seven bits each, in two blocks of five, then the next three with
// eight bits each. `each` is given a number, its bit, the place in the code and that place's bit.
template <typename Each>
void forEachBit(const Each& each) {
    for (std::size_t block = 0; block < 2; ++block) {
        for (std::size_t bit = 0; bit < 7; ++bit) {
            for (std::size_t i = 0; i < 5; ++i) {
                each(block * 5 + i, bit, block * 7 + bit, i);
            }
        }
    }
    for (std::size_t bit = 0; bit < 24; ++bit) {
        each(10 + bit / 8, bit % 8, 14 + bit % 5, bit / 5);
    }
}

Numbers spread(const Numbers& n) {
    Numbers out{};
    forEachBit([&](std::size_t from, std::size_t bit, std::size_t to, std::size_t toBit) {
        out[to] = static_cast<std::uint16_t>(out[to] | (n[from] >> bit & 1) << toBit);
    });
    return out;
}

Numbers gathered(const Numbers& n) {
    Numbers out{};
    forEachBit([&](std::size_t to, std::size_t toBit, std::size_t from, std::size_t bit) {
        out[to] = static_cast<std::uint16_t>(out[to] | (n[from] >> bit & 1) << toBit);
    });
    for (std::size_t i = 10; i < 13; ++i) {
        out[i] &= 0x7F;
    }
    return out;
}

// The hex numbers of a text such as "0x6c4f359d - 0x4f184aa9 - 0x00000000 - 0xd19ddaf3".
std::vector<std::uint32_t> hexNumbers(std::string_view text) {
    std::vector<std::uint32_t> out;
    for (std::size_t at = text.find("0x"); at != std::string_view::npos && out.size() < 4; at = text.find("0x", at + 2)) {
        std::uint32_t value = 0;
        std::from_chars(text.data() + at + 2, text.data() + text.size(), value, 16);
        out.push_back(value);
    }
    return out;
}

std::uint32_t hexNumber(std::string_view text) {
    const auto numbers = hexNumbers(text);
    return numbers.empty() ? 0 : numbers.front();
}

// A resource's key as the file writes it: its type, group, high instance and instance.
std::optional<dbpf::ResourceKey> keyOf(std::string_view text) {
    const auto n = hexNumbers(text);
    return n.size() == 4 ? std::optional(dbpf::ResourceKey{n[0], n[1], n[3], n[2]}) : std::nullopt;
}

// A part family as 32 lowercase hex digits, from any way of writing one.
std::string familyOf(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '0' && i + 1 < text.size() && text[i + 1] == 'x') {
            ++i;
        } else if (std::isxdigit(static_cast<unsigned char>(text[i])) != 0) {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
        }
    }
    return out.size() == 32 ? out : std::string();
}

// An attribute of a tag, spaces around its '=' allowed. Empty when the tag doesn't have it.
std::string_view attribute(std::string_view tag, std::string_view name) {
    for (std::size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        std::size_t i = at + name.size();
        if (at == 0 || (tag[at - 1] != ' ' && tag[at - 1] != '\t')) {
            continue;
        }
        while (i < tag.size() && (tag[i] == ' ' || tag[i] == '=')) {
            ++i;
        }
        if (i >= tag.size() || tag[i] != '"') {
            continue;
        }
        const std::size_t end = tag.find('"', i + 1);
        return end == std::string_view::npos ? std::string_view() : tag.substr(i + 1, end - i - 1);
    }
    return {};
}

} // namespace

std::string makeGiftCode(int reward, std::string_view name) {
    if (reward < 0 || reward > kMaxReward) {
        return {};
    }
    Numbers n{};
    auto letters = characters(trimmed(name));
    letters.resize(kGiftNameLength, U' ');
    std::transform(letters.begin(), letters.end(), n.begin(), numberOf);
    n[kGiftNameLength] = static_cast<std::uint16_t>(reward);
    const auto guard = checksum(n);
    std::copy(guard.begin(), guard.end(), n.begin() + kGiftNameLength + 1);
    std::string code;
    for (const std::uint16_t number : spread(n)) {
        addCharacter(code, alphabet()[number]);
    }
    return code;
}

std::optional<GiftCode> readGiftCode(std::string_view code) {
    const auto letters = characters(trimmed(code));
    // The game reads only the start of a longer text.
    if (letters.size() < kGiftCodeLength) {
        return std::nullopt;
    }
    Numbers n{};
    std::transform(letters.begin(), letters.begin() + kGiftCodeLength, n.begin(), numberOf);
    n = gathered(n);
    const auto guard = checksum(n);
    if (!std::equal(guard.begin(), guard.end(), n.begin() + kGiftNameLength + 1) || n[kGiftNameLength] > kMaxReward) {
        return std::nullopt;
    }
    GiftCode out;
    out.reward = n[kGiftNameLength];
    for (std::size_t i = 0; i < kGiftNameLength; ++i) {
        addCharacter(out.name, alphabet()[n[i]]);
    }
    out.name = std::string(trimmed(out.name));
    return out;
}

bool giftNameFits(std::string_view name) {
    auto letters = characters(trimmed(name));
    letters.resize(std::min(letters.size(), kGiftNameLength));
    return std::all_of(letters.begin(), letters.end(), [](char32_t c) { return std::find(alphabet().begin(), alphabet().end(), c) != alphabet().end(); });
}

GiftRewardList parseGiftRewards(std::string_view xml) {
    GiftRewardList out;
    for (std::size_t at = xml.find('<'); at != std::string_view::npos; at = xml.find('<', at)) {
        if (xml.substr(at, 4) == "<!--") {
            at = xml.find("-->", at);
            continue;
        }
        const std::size_t end = xml.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const std::string_view tag = xml.substr(at + 1, end - at - 1);
        const std::string_view name = tag.substr(0, tag.find_first_of(" \t\r\n/"));
        at = end;
        if (name == "binpair") {
            const auto locked = keyOf(attribute(tag, "lockedkey")), unlocked = keyOf(attribute(tag, "unlockedkey"));
            if (locked && unlocked && out.collections.size() < kMaxRewards) {
                out.collections.emplace_back(*locked, *unlocked);
            }
        } else if (name == "reward" && out.rewards.size() < kMaxRewards) {
            GiftReward& r = out.rewards.emplace_back();
            const std::string_view id = attribute(tag, "ID");
            std::from_chars(id.data(), id.data() + id.size(), r.id);
            const std::uint32_t text = hexNumber(attribute(tag, "string"));
            r.textSet = static_cast<std::uint16_t>(text >> 16);
            r.textNumber = static_cast<std::uint16_t>(text);
            r.textGroup = hexNumber(attribute(tag, "group"));
            r.icon = hexNumber(attribute(tag, "icon"));
            const std::string_view never = attribute(tag, "norandom");
            r.neverRandom = !never.empty() && never != "0";
        }
        if ((name == "reward" || name == "familyid") && !out.rewards.empty() && out.rewards.back().families.size() < kMaxRewards) {
            if (std::string family = familyOf(attribute(tag, "familyid")); !family.empty()) {
                out.rewards.back().families.push_back(std::move(family));
            }
        } else if (name == "reskey" && !out.rewards.empty() && out.rewards.back().parts.size() < kMaxRewards) {
            if (const auto part = keyOf(attribute(tag, "key"))) {
                out.rewards.back().parts.push_back(*part);
            }
        }
    }
    return out;
}

fs::path giftRewardsFile(const fs::path& userFolder) {
    return userFolder / "LockedBins" / "kissingpoints.package";
}

GiftRewards::GiftRewards(GiftRewardList list, fs::path parts, fs::path file, bool writes)
    : list_(std::move(list)), parts_(std::move(parts)), file_(std::move(file)), writes_(writes) {
    for (const GiftReward& r : list_.rewards) {
        states_.push_back({r, false, {}});
    }
    std::error_code error;
    if (file_.empty() || !fs::is_regular_file(file_, error)) {
        return;
    }
    dbpf::Package package{file_};
    for (const auto& e : package.entries()) {
        if (e.key.type != kStringTable || e.key.instance != kGiftCodesInstance) {
            continue;
        }
        for (const str::Entry& text : str::parse(package.read(e)).entries) {
            if (text.language != 1 || codes_.size() >= kMaxCodes) {
                continue;
            }
            codes_.push_back(text.value);
            if (const auto code = readGiftCode(text.value)) {
                if (State* state = find(code->reward)) {
                    state->unlocked = true;
                    state->name = code->name;
                }
            }
        }
        break;
    }
}

GiftRewards::State* GiftRewards::find(int reward) {
    const auto found = std::find_if(states_.begin(), states_.end(), [&](const State& s) { return s.reward.id == reward; });
    return found == states_.end() ? nullptr : &*found;
}

int GiftRewards::lockedCount() const {
    return static_cast<int>(std::count_if(states_.begin(), states_.end(), [](const State& s) { return !s.unlocked; }));
}

// BUGFIX: the original never picks the last locked reward while there are others. Here each is as likely.
int GiftRewards::unlockRandom(const std::function<std::uint32_t(std::uint32_t)>& below) {
    std::vector<State*> left;
    for (State& s : states_) {
        if (!s.unlocked && !s.reward.neverRandom) {
            left.push_back(&s);
        }
    }
    if (left.empty()) {
        return -1;
    }
    State& picked = *left[below(static_cast<std::uint32_t>(left.size())) % left.size()];
    picked.unlocked = picked.toFile = true;
    keepCode(picked.reward.id, makeGiftCode(picked.reward.id, picked.name));
    save();
    return picked.reward.id;
}

bool GiftRewards::unlockCode(std::string_view code) {
    const auto read = readGiftCode(code);
    State* state = read ? find(read->reward) : nullptr;
    if (state == nullptr) {
        return false;
    }
    // Entering the code of a reward the player has files its parts again, which a save that failed can have left out.
    state->unlocked = state->toFile = true;
    state->name = read->name;
    keepCode(read->reward, makeGiftCode(read->reward, read->name));
    save();
    return true;
}

// Puts a reward's code in place of the one it has, or after the others.
void GiftRewards::keepCode(int reward, std::string code) {
    const auto own = std::find_if(codes_.begin(), codes_.end(), [&](const std::string& c) {
        const auto read = readGiftCode(c);
        return read && read->reward == reward;
    });
    if (own != codes_.end()) {
        *own = std::move(code);
    } else {
        codes_.push_back(std::move(code));
    }
}

// BUGFIX: the original writes a renamed code over the text numbered one above the reward's id, whichever reward's
// code is there, and that reward was locked again at the next start. The reward's own code is replaced instead.
bool GiftRewards::rename(int reward, std::string_view name) {
    State* state = find(reward);
    if (state == nullptr || !state->unlocked || !giftNameFits(name)) {
        return false;
    }
    const std::string code = makeGiftCode(reward, name);
    state->name = readGiftCode(code).value_or(GiftCode{}).name;
    keepCode(reward, code);
    save();
    return true;
}

// What `read` gives, or nothing for a resource that can't be read, so that one broken resource stops no other.
template <class Read>
auto readable(const Read& read) -> std::optional<decltype(read())> {
    try {
        return read();
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// Writes the codes, and files the parts of rewards just unlocked under the collections players are offered. The parts are
// filed by the package's own catalog entries, whose reference lists name the collection.
void GiftRewards::save() {
    std::error_code error;
    if (!writes_ || !fs::is_regular_file(file_, error)) {
        return;
    }
    std::vector<State*> moved;
    for (State& s : states_) {
        if (s.toFile) {
            moved.push_back(&s);
        }
    }
    const bool byFamily = std::any_of(moved.begin(), moved.end(), [](const State* s) { return !s->reward.families.empty(); });
    try {
        std::vector<dbpf::StoredResource> changed;
        {
            dbpf::Package package{file_};
            std::unordered_map<dbpf::ResourceKey, dbpf::IndexEntry, dbpf::ResourceKeyHash> families;
            std::optional<dbpf::Package> parts;
            if (byFamily && fs::is_regular_file(parts_, error)) {
                parts.emplace(parts_);
                for (const auto& e : parts->entries()) {
                    families.emplace(e.key, e);
                }
            }
            const auto unlocks = [&](const dbpf::ResourceKey& part) {
                // A find for the key itself doesn't build with Clang on Microsoft's newest library.
                const auto same = [&](const dbpf::ResourceKey& k) { return k == part; };
                if (std::any_of(moved.begin(), moved.end(), [&](const State* s) { return std::ranges::any_of(s->reward.parts, same); })) {
                    return true;
                }
                const auto e = families.find(part);
                if (e == families.end()) {
                    return false;
                }
                const auto properties = readable([&] { return propset::parse(parts->read(e->second)); });
                if (!properties) {
                    return false;
                }
                const auto family = properties->find("family");
                return family != properties->end() && std::any_of(moved.begin(), moved.end(), [name = familyOf(family->second)](const State* s) {
                    return std::ranges::find(s->reward.families, name) != s->reward.families.end();
                });
            };
            std::unordered_map<dbpf::ResourceKey, dbpf::IndexEntry, dbpf::ResourceKeyHash> lists;
            for (const auto& e : package.entries()) {
                if (e.key.type == reflist::kType) {
                    lists.emplace(e.key, e);
                }
            }
            dbpf::ResourceKey codesKey{kStringTable, kThisPackage, kGiftCodesInstance, 0};
            for (const auto& e : package.entries()) {
                if (e.key.type == kStringTable && e.key.instance == kGiftCodesInstance) {
                    codesKey = e.key;
                }
                if (moved.empty() || e.key.type != kBinaryIndexType) {
                    continue;
                }
                const auto list = lists.find({reflist::kType, e.key.group, e.key.instance, e.key.instanceHigh});
                if (list == lists.end()) {
                    continue;
                }
                auto read = readable([&] { return reflist::parse(package.read(list->second)); });
                const auto entry = readable([&] { return propset::parse(package.read(e)); });
                if (!read || !entry) {
                    continue;
                }
                auto& links = *read;
                const auto keys = binaryIndexKeys(*entry, links);
                if (!keys) {
                    continue;
                }
                const auto& c = keys->collection;
                const dbpf::ResourceKey filed{c.type, c.group, c.instance, c.instanceHigh};
                const auto pair = std::find_if(list_.collections.begin(), list_.collections.end(), [&](const auto& p) { return p.first == filed; });
                if (pair == list_.collections.end() || !unlocks({keys->object.type, keys->object.group, keys->object.instance, keys->object.instanceHigh})) {
                    continue;
                }
                for (auto& link : links) {
                    if (dbpf::ResourceKey{link.type, link.group, link.instance, link.instanceHigh} == filed) {
                        link.type = pair->second.type;
                        link.group = pair->second.group;
                        link.instance = pair->second.instance;
                        link.instanceHigh = pair->second.instanceHigh;
                    }
                }
                changed.push_back(dbpf::storeResource(list->first, reflist::write(links)));
            }
            str::Record codes;
            for (const std::string& c : codes_) {
                codes.entries.push_back({1, c, {}});
            }
            changed.push_back(dbpf::storeResource(codesKey, str::writeRecord(codes)));
        }
        if (const std::string problem = dbpf::appendToPackage(file_, changed); !problem.empty()) {
            diag::warnOnce("gift codes: " + problem);
            return;
        }
        for (State* s : moved) {
            s->toFile = false;
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("gift codes: the unlocked reward can't be saved: ") + ex.what());
    }
}

GiftRewards readGiftRewards(const fs::path& install, const fs::path& userFolder, bool writes) {
    for (const Product& product : findProducts(install)) {
        if (product.objectPackages.empty()) {
            continue;
        }
        const fs::path skins = paths::anyCase(product.objectPackages.front().parent_path().parent_path() / "Catalog" / "Skins" / "Skins.package");
        std::error_code error;
        if (!fs::is_regular_file(skins, error)) {
            continue;
        }
        try {
            dbpf::Package package{skins};
            for (const auto& e : package.entries()) {
                if (e.key.type == kGiftRewardsType && e.key.group == kGiftRewardsGroup && e.key.instance == kGiftRewardsInstance) {
                    const auto xml = package.read(e);
                    return {parseGiftRewards({reinterpret_cast<const char*>(xml.data()), xml.size()}), skins, giftRewardsFile(userFolder), writes};
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("gift codes: ") + ex.what());
        }
    }
    return {};
}

} // namespace ts2::content
