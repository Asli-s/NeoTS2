#include "sim/family_funds.hpp"

#include "formats/fami.hpp"
#include "formats/qfs.hpp"
#include "sim/clock.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::int64_t kMostFunds = 9'999'999;

bool sameName(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
    return std::ranges::equal(a, b, [&](char x, char y) { return lower(x) == lower(y); });
}

} // namespace

std::optional<FundsChange> readFundsChange(std::string_view family, std::string_view amount) {
    constexpr std::size_t kMostDigits = 7;
    const bool sign = !amount.empty() && (amount.front() == '+' || amount.front() == '-');
    const std::string_view digits = sign ? amount.substr(1) : amount;
    if (digits.empty() || digits.size() > kMostDigits || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    std::int32_t value = 0;
    for (const char c : digits) {
        value = value * 10 + (c - '0');
    }
    if (value == 0) {
        return std::nullopt;
    }
    return FundsChange{std::string(family), sign && amount.front() == '-' ? -value : value, sign};
}

std::int32_t changedFunds(std::int32_t funds, const FundsChange& change) {
    const std::int64_t changed = change.add ? std::int64_t{funds} + change.amount : change.amount;
    return static_cast<std::int32_t>(std::clamp(changed, -kMostFunds, kMostFunds));
}

std::optional<std::uint32_t> familyNamed(const std::map<std::uint32_t, std::string>& names, std::string_view name,
                                         const std::function<std::int32_t(std::uint32_t family)>& rank) {
    std::optional<std::uint32_t> first;
    for (const auto& [family, called] : names) {
        if (sameName(called, name) && (!first || std::pair(rank(family), family) > std::pair(rank(*first), *first))) {
            first = family;
        }
    }
    return first;
}

void changeFamilyFunds(World& world, std::span<std::int16_t> globals, const FundsChange& change) {
    const SavedNeighborhood* hood = world.savedNeighborhood();
    if (hood == nullptr) {
        return;
    }
    const auto family = familyNamed(hood->familyNames, change.family, [&](std::uint32_t id) {
        const auto it = hood->familyRanks.find(id);
        return it != hood->familyRanks.end() ? it->second : 0;
    });
    if (!family || !world.hasFamily(*family)) {
        return;
    }
    const bool playing = world.lotHousehold() == *family && globals.size() > global::kBudgetHigh;
    const std::int32_t before = playing ? funds(globals) : world.familyFunds(*family).value_or(0);
    const std::int32_t after = changedFunds(before, change);
    if (after == before) {
        return;
    }
    if (playing) {
        globals[global::kBudgetHigh] = static_cast<std::int16_t>(after / 10000);
        globals[global::kBudgetLow] = static_cast<std::int16_t>(after % 10000);
    }
    world.setFamilyFunds(*family, after);
    world.setFamilyLastSavedFunds(*family, after);
}

bool changeFamilyFunds(dbpf::PackageImage& package, const content::Neighborhood& hood, const FundsChange& change) {
    const auto id = familyNamed(hood.familyNames, change.family, [&](std::uint32_t family) {
        const auto it = hood.families.find(family);
        return it != hood.families.end() ? it->second.value4 : 0;
    });
    const auto record = std::ranges::find_if(package.resources, [&](const dbpf::StoredResource& r) {
        return id && r.key.type == fami::kType && r.key.instance == *id && r.key.instanceHigh == 0;
    });
    if (!id || record == package.resources.end()) {
        return false;
    }
    fami::Family family = fami::parse(record->compressed ? qfs::decompress(record->bytes) : record->bytes);
    if (family.extraBytes != 0) {
        throw std::runtime_error("the family record holds bytes NeoTS2 can't write back");
    }
    const std::int32_t after = changedFunds(family.funds, change);
    if (after == family.funds) {
        return false;
    }
    family.funds = family.funds2 = after;
    *record = dbpf::storeResource(record->key, fami::write(family));
    return true;
}

} // namespace ts2::sim
