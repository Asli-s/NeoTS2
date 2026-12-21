#include "content/wants.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "parse_float.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <exception>
#include <system_error>
#include <utility>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

template <typename Enum, std::size_t N>
std::optional<Enum> lookup(const std::pair<const char*, Enum> (&names)[N], const std::string& name) {
    for (const auto& [text, value] : names) {
        if (name == text) {
            return value;
        }
    }
    return std::nullopt;
}

constexpr std::pair<const char*, WantArgument> kArguments[] = {
    {"None", WantArgument::None},   {"Sim", WantArgument::Sim},       {"Guid", WantArgument::Object},
    {"Category", WantArgument::Category}, {"Skill", WantArgument::Skill}, {"Career", WantArgument::Career},
    {"Badge", WantArgument::Badge},
};

constexpr std::pair<const char*, WantLevel> kLevels[] = {
    {"Transitory", WantLevel::Transitory}, {"Memorable", WantLevel::Memorable}, {"Power", WantLevel::Power},
};

// The definitions use "Then" for "Than".
constexpr std::pair<const char*, WantOperator> kOperators[] = {
    {"None", WantOperator::None},
    {"Equals", WantOperator::Equals},
    {"Less_Then", WantOperator::LessThan},
    {"Greater_Then", WantOperator::GreaterThan},
    {"Less_Then_Or_Equals", WantOperator::LessThanOrEquals},
    {"Greater_Then_Or_Equals", WantOperator::GreaterThanOrEquals},
};

} // namespace

namespace {

// The WantTuning text: its resource in WantTuning.package.
constexpr std::uint32_t kWantTuningGroup = 0xCDA53B6F, kWantTuningInstance = 0x2D7EE26B;

// The largest file of this name in a "Wants" folder of the install: each product ships a
// cumulative copy, so the largest is the newest.
std::optional<fs::path> newestWantsFile(const fs::path& installRoot, const std::string& name) {
    std::optional<fs::path> best;
    std::uintmax_t bestSize = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(installRoot, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const auto& path = it->path();
        if (!it->is_regular_file() || lower(path.filename().string()) != name ||
            lower(path.parent_path().filename().string()) != "wants") {
            continue;
        }
        const auto size = it->file_size(ec);
        if (!ec && size > bestSize) {
            bestSize = size;
            best = path;
        }
    }
    return best;
}

// An attribute's number in an XML entry, written between the quotes after `name="`.
std::optional<std::uint32_t> attribute(std::string_view entry, std::string_view name) {
    const std::string key = std::string(name) + "=\"";
    const auto at = entry.find(key);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    const auto start = at + key.size();
    const auto end = entry.find('"', start);
    if (end == std::string_view::npos || end - start > 16) {
        return std::nullopt;
    }
    try {
        return static_cast<std::uint32_t>(std::stoul(std::string(entry.substr(start, end - start)), nullptr, 0));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

std::optional<fs::path> wantsPackage(const fs::path& installRoot) { return newestWantsFile(installRoot, "wants.package"); }

std::optional<fs::path> wantTuningPackage(const fs::path& installRoot) { return newestWantsFile(installRoot, "wanttuning.package"); }

std::map<std::uint32_t, WantCategory> parseWantCategories(std::string_view tuning) {
    std::map<std::uint32_t, WantCategory> out;
    for (auto at = tuning.find("<category "); at != std::string_view::npos; at = tuning.find("<category ", at + 1)) {
        const auto end = tuning.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const auto entry = tuning.substr(at, end - at);
        const auto id = attribute(entry, "id");
        if (!id) {
            continue;
        }
        out[*id] = {attribute(entry, "primaryIcon").value_or(0), attribute(entry, "secondaryIcon").value_or(0)};
    }
    return out;
}

std::string nameWithObject(std::string name, const std::string& type, const std::string& typePlural, const std::string& object) {
    // The longest token goes first, as the shorter ones are how it starts.
    for (const auto& [token, value] : {std::pair<std::string_view, const std::string&>{"$ObjectTypePlural", typePlural}, {"$ObjectType", type}, {"$Object", object}}) {
        for (auto at = name.find(token); at != std::string::npos; at = name.find(token, at + value.size())) {
            name.replace(at, token.size(), value);
        }
    }
    return name;
}

std::uint32_t skillNameLine(std::int32_t personData) {
    switch (personData) {
    case 0x09: return 1;  // cleaning
    case 0x0A: return 2;  // cooking
    case 0x0B: return 4;  // charisma
    case 0x0C: return 3;  // mechanical
    case 0x0F: return 7;  // creativity
    case 0x11: return 5;  // body
    case 0x12: return 6;  // logic
    default: return 0;
    }
}

std::uint32_t wantBadge(WantArgument kind, std::int32_t argument, std::int16_t value, std::uint32_t definitionBadge) {
    // A want about something shows no badge until it says what it is about. A value alone is enough,
    // except for a want about a Sim.
    if (kind != WantArgument::None && argument == 0 && (kind == WantArgument::Sim || value == 0)) {
        return 0;
    }
    if (kind == WantArgument::Skill || kind == WantArgument::Career) {
        constexpr std::array<std::uint32_t, 10> kLevelBadges{0xC0050411, 0xC0050412, 0xC0050415, 0xC0050420, 0xC0050425,
                                                        0xC0050430, 0xC0050435, 0xC0050440, 0xC0050445, 0xC0050450};
        if (value >= 1 && value <= static_cast<std::int16_t>(kLevelBadges.size())) {
            return kLevelBadges[static_cast<std::size_t>(value - 1)];
        }
        if (value == 20) {
            return 0xC0050455;
        }
        if (value == 50) {
            return 0xC0050460;
        }
    }
    return definitionBadge;
}

std::vector<LifetimeWant> parseLifetimeWants(std::string_view tuning) {
    // A broken file can't make the list grow past this.
    constexpr std::size_t kMaxWants = 1024;
    std::vector<LifetimeWant> out;
    const auto start = tuning.find("<lifetimeWants>"), stop = tuning.find("</lifetimeWants>");
    if (start == std::string_view::npos || stop == std::string_view::npos || stop < start) {
        return out;
    }
    const auto block = tuning.substr(start, stop - start);
    for (auto at = block.find("<want "); at != std::string_view::npos && out.size() < kMaxWants; at = block.find("<want ", at + 1)) {
        const auto end = block.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const auto entry = block.substr(at, end - at);
        if (const std::uint32_t guid = attribute(entry, "guid").value_or(0); guid != 0) {
            out.push_back({guid, static_cast<std::int32_t>(attribute(entry, "object").value_or(0)),
                           static_cast<std::int16_t>(attribute(entry, "number").value_or(0))});
        }
    }
    return out;
}

std::map<int, std::vector<std::uint32_t>> parseLifetimeGoals(std::string_view tuning) {
    static constexpr std::pair<std::string_view, int> kAspirations[] = {
        {"Romance", 1}, {"Family", 2}, {"Wealth", 4}, {"Reputation", 0x10}, {"Knowledge", 0x20}, {"GrowUp", 0x40}, {"PleasureSeeker", 0x80},
        {"GrilledCheese", 0x100}};
    // A broken file can't make the lists grow past this.
    constexpr std::size_t kMaxWants = 64;
    auto quoted = [](std::string_view tag, std::string_view name) -> std::string_view {
        const std::string key = std::string(name) + "=\"";
        const auto at = tag.find(key);
        if (at == std::string_view::npos) {
            return {};
        }
        const auto end = tag.find('"', at + key.size());
        return end == std::string_view::npos ? std::string_view{} : tag.substr(at + key.size(), end - at - key.size());
    };
    std::map<int, std::vector<std::uint32_t>> out;
    const auto start = tuning.find("<lifetimeGoals>"), stop = tuning.find("</lifetimeGoals>");
    if (start == std::string_view::npos || stop == std::string_view::npos || stop < start) {
        return out;
    }
    const auto block = tuning.substr(start, stop - start);
    std::vector<std::uint32_t>* wants = nullptr;
    for (auto at = block.find('<', 1); at != std::string_view::npos; at = block.find('<', at + 1)) {
        const auto end = block.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const auto tag = block.substr(at, end - at);
        if (tag.starts_with("<aspiration ")) {
            wants = nullptr;
            for (const auto& [name, flag] : kAspirations) {
                if (quoted(tag, "name") == name) {
                    wants = &out[flag];
                }
            }
        } else if (tag.starts_with("</aspiration")) {
            wants = nullptr;
        } else if (tag.starts_with("<want ") && wants != nullptr && wants->size() < kMaxWants) {
            const auto value = quoted(tag, "guid");
            if (value.empty() || value.size() > 16) {
                continue;
            }
            try {
                wants->push_back(static_cast<std::uint32_t>(std::stoul(std::string(value), nullptr, 0)));
            } catch (const std::exception&) {
            }
        }
    }
    return out;
}

std::map<int, std::array<std::int32_t, 7>> parseAspirationLevels(std::string_view tuning) {
    static constexpr std::pair<std::string_view, int> kAges[] = {{"Baby", 13}, {"Toddler", 2}, {"Child", 1}, {"Teen", 3}, {"Adult", 0}, {"Elder", 4}};
    static constexpr std::string_view kThresholds[] = {"rock bottom", "severe failure", "neutral", "bronze", "silver", "gold", "perfect"};
    // The game keeps scores in this range.
    constexpr std::int32_t kLowest = -327680, kHighest = 327670;
    auto quoted = [](std::string_view tag, std::string_view name) -> std::string_view {
        const std::string key = std::string(name) + "=\"";
        const auto at = tag.find(key);
        if (at == std::string_view::npos) {
            return {};
        }
        const auto end = tag.find('"', at + key.size());
        return end == std::string_view::npos ? std::string_view{} : tag.substr(at + key.size(), end - at - key.size());
    };
    std::map<int, std::array<std::int32_t, 7>> out;
    const auto start = tuning.find("<levels>"), stop = tuning.find("</levels>");
    if (start == std::string_view::npos || stop == std::string_view::npos || stop < start) {
        return out;
    }
    const auto block = tuning.substr(start, stop - start);
    // An age with an unknown name keeps the previous age's table, so its thresholds go into that one. An age that
    // appears twice goes on with the values it already has.
    std::array<std::int32_t, 7>* age = nullptr;
    for (auto at = block.find('<', 1); at != std::string_view::npos; at = block.find('<', at + 1)) {
        const auto end = block.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const auto tag = block.substr(at, end - at);
        if (tag.starts_with("<age ")) {
            for (const auto& [name, code] : kAges) {
                if (quoted(tag, "name") == name) {
                    age = &out[code];
                }
            }
        } else if (tag.starts_with("</age") && age != nullptr) {
            // Each threshold ends up above the one before it.
            for (std::size_t i = 0; i + 1 < age->size(); ++i) {
                if ((*age)[i + 1] <= (*age)[i]) {
                    (*age)[i + 1] = (*age)[i] + 1;
                }
            }
        } else if (tag.starts_with("<threshold ") && age != nullptr) {
            // A threshold without a known name is stored as the first one. A missing or unreadable score counts
            // as the lowest score, and the number may be written in decimal, hex or octal.
            std::size_t index = 0;
            for (std::size_t i = 0; i < std::size(kThresholds); ++i) {
                if (quoted(tag, "name") == kThresholds[i]) {
                    index = i;
                }
            }
            long value = kLowest;
            if (tag.find("score=\"") != std::string_view::npos) {
                value = std::strtol(std::string(quoted(tag, "score")).c_str(), nullptr, 0);
            }
            (*age)[index] = static_cast<std::int32_t>(std::clamp<long>(value, kLowest, kHighest));
        }
    }
    return out;
}

std::optional<fs::path> wantTreesPackage(const fs::path& installRoot) { return newestWantsFile(installRoot, "wanttrees.package"); }

namespace {

// Calls take(key, read) for each resource of `type` in the package, in its order, where read() gives
// its bytes, or those of the mod resource with the same key. Then for each mod resource left.
template <typename Take>
void forEachWantResource(const fs::path& path, std::uint32_t type, std::span<const WantResource> mods, const Take& take) {
    dbpf::Package package{path};
    std::vector<char> used(mods.size());
    for (const auto& e : package.entries()) {
        if (e.key.type != type) {
            continue;
        }
        const auto mod = std::ranges::find(mods, e.key, &WantResource::key);
        if (mod != mods.end()) {
            used[static_cast<std::size_t>(mod - mods.begin())] = 1;
        }
        take(e.key, [&] { return mod != mods.end() ? mod->data : package.read(e); });
    }
    for (std::size_t i = 0; i < mods.size(); ++i) {
        if (used[i] == 0 && mods[i].key.type == type) {
            take(mods[i].key, [&] { return mods[i].data; });
        }
    }
}

} // namespace

std::vector<want_trees::Tree> loadWantTrees(const fs::path& treesPackage, std::span<const WantResource> mods) {
    std::vector<want_trees::Tree> trees;
    try {
        forEachWantResource(treesPackage, types::kWantTree, mods, [&](const dbpf::ResourceKey&, const auto& read) {
            const std::vector<std::uint8_t> data = read();
            auto tree = want_trees::parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
            if (!tree.nodes.empty()) {
                trees.push_back(std::move(tree));
            }
        });
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("wants: the want trees can't be read and are left out: ") + ex.what());
        trees.clear();
    }
    return trees;
}

std::string loadWantTuning(const fs::path& tuningPackage) {
    try {
        dbpf::Package package{tuningPackage};
        for (const auto& e : package.entries()) {
            if (e.key.type == 0 && e.key.group == kWantTuningGroup && e.key.instance == kWantTuningInstance) {
                const auto data = package.read(e);
                return std::string(data.begin(), data.end());
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("wants: the tuning file can't be read and is left out: ") + ex.what());
    }
    return {};
}

float TuningCurve::at(float x) const {
    if (points.empty()) {
        return 0;
    }
    // Finds the last point x is past. Before the first point the curve is the first point's y, and
    // past the last it is the last's.
    std::size_t i = points.size();
    while (i > 0 && !(x - points[i - 1].first > 0)) {
        --i;
    }
    if (i == 0) {
        return points.front().second;
    }
    if (i == points.size()) {
        return points.back().second;
    }
    const auto& [x0, y0] = points[i - 1];
    const auto& [x1, y1] = points[i];
    // The game keeps 1 / (x1 - x0) per span as a float and works in x87 precision.
    const double span = static_cast<float>(1.0f / (x1 - x0));
    return static_cast<float>((static_cast<double>(x) - x0) * span * (static_cast<double>(y1) - y0) + y0);
}

TuningCurve TuningCurve::inverse() const {
    TuningCurve out;
    for (const auto& [x, y] : points) {
        out.points.emplace_back(y, x);
    }
    return out;
}

std::optional<TuningCurve> parseInfluenceCurve(std::string_view tuning) {
    const auto entry = tuning.find("<influenceTuning");
    if (entry == std::string_view::npos) {
        return std::nullopt;
    }
    const auto open = tuning.find('"', entry);
    const auto close = open == std::string_view::npos ? open : tuning.find('"', open + 1);
    if (close == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view text = tuning.substr(open + 1, close - open - 1);
    constexpr std::size_t kMaxPoints = 64;
    // A number running up to `end`, all of it read.
    auto number = [](std::string_view s) -> std::optional<float> {
        return parseFloat(s);
    };
    TuningCurve curve;
    for (std::size_t at = text.find('('); at != std::string_view::npos; at = text.find('(', at + 1)) {
        const auto split = text.find(';', at), end = text.find(')', at);
        if (curve.points.size() >= kMaxPoints || split == std::string_view::npos || end == std::string_view::npos || split > end) {
            return std::nullopt;
        }
        const auto x = number(text.substr(at + 1, split - at - 1)), y = number(text.substr(split + 1, end - split - 1));
        if (!x || !y) {
            return std::nullopt;
        }
        curve.points.emplace_back(*x, *y);
    }
    if (curve.points.empty()) {
        return std::nullopt;
    }
    return curve;
}

int influenceMeterValue(const TuningCurve* influenceLevels, std::int16_t points) {
    const float x = static_cast<float>(points);
    double level = influenceLevels ? static_cast<double>(influenceLevels->at(x)) * 0.2f : static_cast<double>(x) * (1.0f / 75.0f);
    level = std::clamp(level, 0.0, 1.0);
    return static_cast<int>(level * 100.0f);
}

WantDefinition readWantDefinition(std::span<const std::uint8_t> data, std::vector<std::string>& problems) {
    const auto props = propset::parse(data);
    auto text = [&props](const char* key) {
        const auto it = props.find(key);
        return it != props.end() ? it->second : std::string();
    };
    auto unsignedNumber = [&](const char* key, std::uint32_t missing) {
        const std::string value = text(key);
        return value.empty() ? missing : static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
    };
    auto signedNumber = [&](const char* key, std::int32_t missing) {
        const std::string value = text(key);
        return value.empty() ? missing : static_cast<std::int32_t>(std::stoi(value, nullptr, 0));
    };
    auto truth = [&](const char* key) { return lower(text(key)) == "true"; };
    WantDefinition d;
    d.guid = static_cast<std::uint32_t>(std::stoul(text("id"), nullptr, 0));
    d.name = props.contains("nodeText") ? text("nodeText") : text("name");
    const auto argument = lookup(kArguments, text("objectType"));
    const auto op = lookup(kOperators, text("integerOperator"));
    if ((!argument && props.contains("objectType")) || (!op && props.contains("integerOperator"))) {
        problems.push_back(d.name + ": unknown object type or operator");
    }
    if (truth("eventRequiresSim")) {
        d.argument = WantArgument::Sim;
    }
    if (truth("eventRequiresObject")) {
        d.argument = WantArgument::Object;
    }
    if (argument && *argument != WantArgument::None) {
        d.argument = *argument;
    }
    d.op = op.value_or(WantOperator::None);
    d.score = signedNumber("score", d.score);
    d.influence = signedNumber("influence", d.influence);
    d.integerMultiplier = signedNumber("integerMultiplier", d.integerMultiplier);
    d.level = lookup(kLevels, text("level")).value_or(WantLevel::Transitory);
    d.primaryIcon = unsignedNumber("primaryIcon", 0);
    d.secondaryIcon = unsignedNumber("secondaryIcon", 0);
    // The text numbers of a set are the set's number and a row in 16 bits each.
    constexpr std::uint32_t kLastStringSet = 0x7FFF;
    d.stringSet = unsignedNumber("stringSet", 0);
    d.stringSet = d.stringSet <= kLastStringSet ? d.stringSet : 0;
    d.isFear = props.contains("isFear") ? truth("isFear") : d.score < 0;
    d.simArrayTree = text("simArrayTree");
    d.checkTree = text("checkTree");
    if (props.contains("feedbackTree")) {
        d.feedbackTree = text("feedbackTree");
    }
    d.gameVersionFlags = unsignedNumber("gameVersionFlags", d.gameVersionFlags);
    return d;
}

WantDefinitions loadWantDefinitions(const fs::path& wantsPackage, std::span<const WantResource> mods) {
    WantDefinitions defs;
    forEachWantResource(wantsPackage, types::kWantDefinition, mods, [&](const dbpf::ResourceKey& key, const auto& read) {
        try {
            WantDefinition d = readWantDefinition(read(), defs.problems);
            defs.byGuid[d.guid] = std::move(d);
        } catch (const std::exception& ex) {
            defs.problems.push_back("want definition " + std::to_string(key.instance) + ": " + ex.what());
        }
    });
    return defs;
}

} // namespace ts2::content
