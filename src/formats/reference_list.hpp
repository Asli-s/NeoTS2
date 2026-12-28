#pragma once

#include "formats/scenegraph.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace ts2::reflist {

constexpr std::uint32_t kType = 0xAC506764;

// A reference list (3IDR): the resources a property set or a Sim's age data points to, by index
// (a property set's "resourcekeyidx" picks one). Version 1 entries carry no high instance.
std::vector<scenegraph::Link> parse(std::span<const std::uint8_t> data);

// From the fields "<name>restypeid", "<name>groupid" and "<name>id". Group 0xFFFFFFFF means `packageGroup`.
scenegraph::Link keyInFields(const std::map<std::string, std::string>& properties, const std::string& name, std::uint32_t packageGroup);

// A version 2 reference list, the one the game writes.
std::vector<std::uint8_t> write(std::span<const scenegraph::Link> links);

} // namespace ts2::reflist
