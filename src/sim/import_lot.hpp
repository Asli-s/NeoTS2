#pragma once

#include "sim/vm.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace ts2::sim {

// Runs the tree once on each thing put away in the inventory of a Sim on the lot. The thing goes back
// under a new archive, and keeps the old one when that fails.
void runTreeOnInventories(World& world, CodeSource& code, Vm& vm, const std::string& name, std::span<const std::int16_t> args,
                          const std::function<void(const RunResult& result, std::int16_t object)>& ran);

} // namespace ts2::sim
