#pragma once

#include "formats/ngbh.hpp"
#include "formats/sdsc.hpp"
#include "formats/tga.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

constexpr std::size_t kMostCardSims = 8;
constexpr std::uint32_t kCardSimSide = 36;  // pixels

// What a Sim's small portrait is drawn from: its character file, its shape (see bodyShapes) and whether
// it is a vampire, a zombie or a werewolf.
struct PortraitSim {
    std::filesystem::path file;
    int age = 0, bodyFlags = 0, lifeStates = 0;  // person data 0x3A, 0x51 and 0x54
};

struct CardSim {
    std::uint32_t guid = 0;
    bool pet = false;
    bool woman = false;
    std::int16_t lifeStage = 0;
    std::int16_t bodyFlags = 0, lifeStates = 0;
    std::int16_t aspiration = 0;  // the first aspiration's flag
    std::int32_t points = 0;
    std::optional<std::uint32_t> portraitImage;
    // Only completeCardSims fills in the rest.
    std::filesystem::path file;
    std::string name;
    ts2::tga::Pixels portrait;
    std::int32_t level = 0;  // 0 failure to 5 gold
    std::int32_t meter = 0;  // -100 to 100
};

using CharacterFiles = std::map<std::uint32_t, std::filesystem::path>;
std::pair<std::string, std::string> characterName(const std::filesystem::path& file);
std::shared_future<CharacterFiles> charactersOnDemand(const std::filesystem::path& neighborhood);

// `inventory` is the Sim's own in the neighborhood record, which holds its secondary aspiration, or null.
CardSim cardSim(const ts2::sdsc::SimDescription& sim, const ts2::ngbh::Inventory* inventory);

// It opens files, so it is for a thread that can wait.
void completeCardSims(std::vector<CardSim>& sims, const CharacterFiles& files, const std::filesystem::path& install);

} // namespace app
