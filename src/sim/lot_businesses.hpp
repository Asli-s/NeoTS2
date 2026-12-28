#pragma once

#include "formats/business.hpp"
#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <set>
#include <span>

namespace ts2::sim {

class World;

// The category of what is bought and sold back in Buy and Build mode.
constexpr std::int32_t kBuildingCategory = 6;

// The business of the lot being played, null without one. Only with Open for Business, on a
// residential lot or on a community lot that the trip's household owns.
business::Business* currentBusiness(World& world, std::span<const std::int16_t> globals);
// The same to look at, which doesn't count it as changed.
const business::Business* seenBusiness(const World& world, std::span<const std::int16_t> globals);

// Takes `amount` from the lot's funds, or adds it when below 0, and books it under `category` in the
// household's budget and the current business. Without a world only the funds change.
void spendFunds(World* world, std::span<std::int16_t> globals, std::int32_t category, std::int64_t amount);

// What an hour does to the current business: its day grows by an hour. `midnight` also starts a new day.
void countBusinessHour(World& world, std::span<const std::int16_t> globals, bool midnight);

// Writes the businesses changed while playing into the package of the neighborhood that places their
// lots, and takes the removed ones out. `leftOut` are the neighbors the save has no record of, who are
// no customers or employees either. Returns how many changed.
int saveBusinesses(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut = {});

} // namespace ts2::sim
