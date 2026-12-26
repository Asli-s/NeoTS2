#pragma once

#include <cstdint>
#include <deque>
#include <optional>

namespace ts2::sim {

// The numbers the backdrop's scripts get.
enum class CreateSimEvent : std::int16_t {
    ViewJewelry = 0,  // turns the camera to where the jewelry is worn (see Raised::place)
    EditSim = 1,
    DoneEditSim = 2,
    EditFace = 3,
    DoneEditFace = 4,
    Age = 5,
    Gender = 6,
    Hair = 7,
    Top = 8,
    Bottom = 9,
    FullOutfit = 10,
    RelationshipsChanged = 11,
    SaveFamily = 12,
    RotateClockwise = 13,
    RotateCounterClockwise = 14,
    RotateStop = 15,
    Personality = 16,
    CreateBaby = 17,
    DoneCreateBaby = 18,
    UsedSimBin = 19,
    UsedHeadBin = 20,
    SimDeleted = 21,
    SimRotated = 22,
    Zodiac = 23,
    PetCamera = 100,
};

constexpr std::optional<CreateSimEvent> lookEvent(std::uint32_t changed, std::uint32_t clothing = 0) {
    constexpr std::uint32_t kAge = 2, kGender = 4, kHairColour = 8, kHair = 0x20;
    if (changed == 0 || changed == ~0u) {
        return std::nullopt;
    }
    if ((changed & kAge) != 0) {
        return CreateSimEvent::Age;
    }
    if ((changed & kGender) != 0) {
        return CreateSimEvent::Gender;
    }
    if ((changed & ~(kHairColour | kHair)) == 0) {
        return CreateSimEvent::Hair;
    }
    switch (clothing) {
    case 4: return CreateSimEvent::Top;
    case 8: return CreateSimEvent::FullOutfit;
    case 16: return CreateSimEvent::Bottom;
    default: return std::nullopt;
    }
}

constexpr bool petPersonalityChanged(std::uint32_t changed) {
    constexpr std::uint32_t kPersonData = 0x80, kPersonality = 0x400;
    return (changed & kPersonality) != 0 && (changed & ~(kPersonData | kPersonality)) == 0;
}

// Some events take the place of ones still waiting, as their scripts do the older one's work too.
class CreateSimEvents {
public:
    struct Raised {
        CreateSimEvent event;
        std::int16_t sim = 0;  // object id, 0 for none
        // For ViewJewelry: 1 earrings, 2 necklaces, 3 bracelets, 4 rings, 5 the rest. The scripts
        // turn the camera to the hands for 3 and 4 and to the face for the others.
        // For PetCamera: 1 brows and eyes, 3 snout, 4 the whole pet, 5 face, 6 ears, 7 tail.
        // For SimDeleted: 1 when the pet is made again in another size, so the scripts don't go back to
        // the household's other Sims, else 0.
        std::int16_t place = 0;
    };

    void raise(CreateSimEvent event, std::int16_t sim, std::int16_t place = 0) {
        switch (event) {
        case CreateSimEvent::EditSim: waiting_.clear(); break;
        case CreateSimEvent::Age:
        case CreateSimEvent::UsedSimBin: drop(event); break;
        case CreateSimEvent::EditFace: drop(CreateSimEvent::DoneEditFace); break;
        case CreateSimEvent::SimDeleted: drop(CreateSimEvent::DoneEditSim); break;
        default: break;
        }
        waiting_.push_back({event, sim, place});
    }

    std::optional<Raised> next() {
        if (waiting_.empty()) {
            return std::nullopt;
        }
        const Raised first = waiting_.front();
        waiting_.pop_front();
        return first;
    }

    bool empty() const { return waiting_.empty(); }

private:
    // Only the first one waiting goes.
    void drop(CreateSimEvent event) {
        for (auto it = waiting_.begin(); it != waiting_.end(); ++it) {
            if (it->event == event) {
                waiting_.erase(it);
                return;
            }
        }
    }

    std::deque<Raised> waiting_;
};

} // namespace ts2::sim
