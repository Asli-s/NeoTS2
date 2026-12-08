// Graphics cards as Linux lists them in /sys/class/drm. Plain file reading, so it builds and is
// tested everywhere.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ts2::render {

struct SystemCard {
    std::string name;  // the card's folder, such as "card0"
    unsigned vendor = 0, device = 0;  // PCI ids, 0 for a card that isn't on PCI
    std::string driver;  // the kernel driver, such as "amdgpu" or "i915"
    bool bootDisplay = false;
    std::uint64_t memory = 0, memoryUsed = 0;  // video memory in bytes, 0 where the driver doesn't say
};

// The cards in `drm`, in the order of their numbers.
std::vector<SystemCard> systemCards(const std::filesystem::path& drm);

// Bytes as the log writes them, such as "812 MB" or "3.9 GB".
std::string memoryText(std::uint64_t bytes);

// The card as a line of the log, such as "card0: PCI 1002:73ff, driver amdgpu, boot display".
std::string describe(const SystemCard& card);

} // namespace ts2::render
