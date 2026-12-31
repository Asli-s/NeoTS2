#pragma once

#include "formats/fami.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace ts2::sim {

// The litter panels of one to four come one after another.
namespace naming_panel {
inline constexpr std::uint32_t kRenamedPerson = 0xCDC2CAA4, kBaby = 0xCDC2CAA5, kTwins = 0xCDC2CAA6, kServo = 0xCDC2CAA7;
inline constexpr std::uint32_t kPuppy = 0xCDC2CAA8, kKitten = 0xCDC2CAAC, kRenamedPet = 0xCDC2CAB0, kSpectralCat = 0xCDC2CAB2;
} // namespace naming_panel

struct NamedSim {
    std::int16_t lifeStage = 0;  // person data 0x3A
    std::int16_t species = 0;    // person data 0xBA, 0 for a person
    std::int16_t family = 0;     // person data 0x3D
    bool servo = false;
    bool spectralCat = false;
    bool onLot = false;
};

struct NamingPanel {
    std::uint32_t id = naming_panel::kRenamedPerson;
    bool renames = false;
    bool keepsText = false;  // the box starts with the script's text, not the Sim's name
};

inline NamingPanel namingPanel(const NamedSim& first, const std::array<bool, 3>& others) {
    constexpr std::int16_t kBabyStage = 1, kCat = 3;
    NamingPanel panel;
    panel.renames = first.lifeStage > kBabyStage && !others[0] && !others[1] && !others[2];
    if (panel.renames) {
        if (first.servo) {
            panel.id = naming_panel::kServo;
        } else if (first.spectralCat && (!first.onLot || first.family >= static_cast<std::int16_t>(fami::kFirstGameFamily))) {
            // A spectral cat on the lot that already lives with a household is renamed as any pet.
            panel.id = naming_panel::kSpectralCat;
            panel.keepsText = first.onLot;
        } else if (first.species != 0) {
            panel.id = naming_panel::kRenamedPet;
        }
        return panel;
    }
    if (first.species != 0) {
        // The last place in use counts the litter, even when one before it is empty.
        const std::uint32_t more = others[2] ? 3u : others[1] ? 2u : others[0] ? 1u : 0u;
        if (first.species >= 1 && first.species <= kCat) {
            panel.id = (first.species == kCat ? naming_panel::kKitten : naming_panel::kPuppy) + more;
        }
    } else if (first.servo) {
        panel.id = naming_panel::kServo;
    } else {
        panel.id = others[0] ? naming_panel::kTwins : naming_panel::kBaby;
    }
    return panel;
}

inline bool takesName(std::string_view name) {
    return name.find_first_not_of(" \t") != std::string_view::npos && name.find_first_of("\\/:;*?<>|") == std::string_view::npos;
}

} // namespace ts2::sim
