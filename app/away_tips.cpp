#include "away_tips.hpp"

#include "content/ui_data.hpp"
#include "lot_life.hpp"
#include "sim/clock.hpp"
#include "sim/inventory.hpp"
#include "sim/pet_learning.hpp"

#include <cstddef>

namespace app {

namespace {

constexpr std::uint32_t kLiveText = 0x7F96C284;
constexpr std::uint16_t kSchool = 0x2;
constexpr std::uint32_t kAtSchool = 0x89 << 16 | 0x1F, kAtClass = 0xC8 << 16 | 0x1B;
struct AwayLine {
    std::uint16_t flag;
    std::uint32_t text;
    bool thumbnailOnly;
};
// After school: at work, run away, sneaked out, on tour, hiking, jogging, banished by a witch and roommate
// walkabout.
constexpr AwayLine kAwayLines[] = {{0x1, 0x89 << 16 | 0x20, false},  {0x4, 0x89 << 16 | 0x21, false},  {0x8, 0x89 << 16 | 0x22, false},
                                   {0x20, 0x89 << 16 | 0x23, true},  {0x40, 0x89 << 16 | 0x24, true},  {0x80, 0x89 << 16 | 0x25, true},
                                   {0x100, 0x89 << 16 | 0x26, true}, {0x200, 0x89 << 16 | 0x27, true}};

std::uint16_t personValue(LotLife& life, std::int16_t sim, std::size_t field) {
    const auto data = life.personData(sim);
    return field < data.size() ? static_cast<std::uint16_t>(data[field]) : std::uint16_t{0};
}

bool isYoungAdult(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kAge = 0x3A, kYoungAdult = 0xAF, kSpecies = 0xBA;
    const int age = static_cast<std::int16_t>(personValue(life, sim, kAge));
    return personValue(life, sim, kSpecies) == 0 && personValue(life, sim, kYoungAdult) != 0 && age > 18 && age < 51;
}

// Lines of an object's string list 0x95, numbered from 1.
struct TimeLines {
    std::size_t hours, oneHour, underOneHour;
};

std::string typeLine(LotLife& life, std::uint32_t guid, std::size_t line) {
    constexpr std::uint16_t kSkewerStrings = 0x95;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(guid);
    return type != nullptr ? code.string(type->group, kSkewerStrings, line - 1).value_or("") : std::string();
}

std::string timeText(LotLife& life, std::uint32_t guid, int hours, const TimeLines& lines) {
    if (hours > 1) {
        return std::to_string(hours) + " " + typeLine(life, guid, lines.hours);
    }
    return typeLine(life, guid, hours == 1 ? lines.oneHour : lines.underOneHour);
}

// The token's properties: 0 which mood, 1 the minutes left.
std::string vacationMoods(LotLife& life, const ts2::sim::Inventory& inventory) {
    constexpr std::uint32_t kToken = 0x334F2151, kController = 0x534CB40B;
    constexpr TimeLines kLines{9, 11, 10};
    constexpr int kMoods = 8, kMinutesPerHour = 60;
    std::string text;
    bool first = true;
    for (const auto& token : inventory.singular) {
        if (!token || token->guid != kToken || token->properties.empty()) {
            continue;
        }
        const int mood = token->properties[0];
        if (mood < 0 || mood >= kMoods || token->properties.size() < 2) {
            break;
        }
        text += (first ? ": " : "") + typeLine(life, kController, static_cast<std::size_t>(mood) + 1) +
                timeText(life, kController, token->properties[1] / kMinutesPerHour, kLines);
        first = false;
    }
    return text;
}

// The token's properties: 0 mean below 1, else nice, 1 the day of the month it ends on, 2 the hour.
std::string spellMoods(LotLife& life, const ts2::sim::Inventory& inventory) {
    constexpr std::uint32_t kToken = 0xB4C9B749, kController = 0xB4B33AB5;
    constexpr TimeLines kLines{3, 5, 4};
    constexpr std::size_t kNice = 1, kMean = 2;
    constexpr int kHoursPerDay = 24;
    const auto globals = life.simulation().globals();
    const auto global = [&](std::size_t index) { return index < globals.size() ? static_cast<int>(globals[index]) : 0; };
    std::string text;
    for (const auto& token : inventory.singular) {
        if (!token || token->guid != kToken || token->properties.empty()) {
            if (!text.empty()) {
                break;  // only spells that follow one another count
            }
            continue;
        }
        const int endDay = static_cast<std::uint16_t>(ts2::sim::propertyOf(*token, 1));
        const int endHour = static_cast<std::uint16_t>(ts2::sim::propertyOf(*token, 2));
        const int hours = endHour - global(ts2::sim::global::kHour) + (global(ts2::sim::global::kDayOfMonth) == endDay ? 0 : kHoursPerDay);
        text += typeLine(life, kController, token->properties[0] < 1 ? kMean : kNice) + timeText(life, kController, hours, kLines);
    }
    return text;
}

} // namespace

std::uint16_t uiIconFlags(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kUiIconFlags = 0x34;
    return personValue(life, sim, kUiIconFlags);
}

std::uint16_t awayFlagsOf(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kPersonFlags = 0x54, kSpecies = 0xBA;
    std::uint16_t flags = uiIconFlags(life, sim);
    if (personValue(life, sim, kSpecies) == 0) {
        return flags;
    }
    // Person data 0x54, bit 0x80: the pet ran away.
    constexpr std::uint16_t kRunAway = 0x4, kReinforceBehavior = 0x10;
    if ((personValue(life, sim, kPersonFlags) & 0x80) != 0) {
        flags |= kRunAway;
    }
    if (const auto* trained = life.simulation().world().find(sim); trained != nullptr && ts2::sim::pet_learning::trainingTimeLeft(*trained) > 0) {
        flags |= kReinforceBehavior;
    }
    return flags;
}

std::string awayText(ts2::content::UiData& data, LotLife& life, std::int16_t sim, std::uint16_t flags, bool thumbnail) {
    std::string text;
    const auto add = [&](std::uint32_t line) { text += " " + data.text(kLiveText, line); };
    if ((flags & kSchool) != 0) {
        add(isYoungAdult(life, sim) ? kAtClass : kAtSchool);
    }
    for (const AwayLine& line : kAwayLines) {
        if ((flags & line.flag) != 0 && (thumbnail || !line.thumbnailOnly)) {
            add(line.text);
        }
    }
    return text;
}

std::string moodTimeText(LotLife& life, std::int16_t sim) {
    const std::int16_t neighbor = life.neighborId(sim);
    const auto* inventory = neighbor != 0 ? life.simulation().world().inventory(ts2::sim::InventoryKind::Neighbor, neighbor) : nullptr;
    return inventory != nullptr ? vacationMoods(life, *inventory) + spellMoods(life, *inventory) : std::string();
}

bool takeTipRefresh(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kTipFlags = 0x9F;
    constexpr std::uint16_t kRefresh = 0x4;
    const std::uint16_t flags = personValue(life, sim, kTipFlags);
    if ((flags & kRefresh) == 0) {
        return false;
    }
    life.setPersonData(sim, kTipFlags, static_cast<std::int16_t>(flags & ~kRefresh));
    return true;
}

} // namespace app
