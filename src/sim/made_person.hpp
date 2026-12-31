#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace ts2::sim {

struct MadePerson {
    static constexpr std::int16_t kMostTrait = 1000, kTraitStep = 100;
    static constexpr int kPoints = 2500;
    static constexpr std::size_t kTurnOnSlots = 2;

    std::array<std::int16_t, 5> traits{};  // 0 to kMostTrait, in kPersonalityTraits' order
    std::int16_t sign = 0;                 // 1 to 12
    std::array<std::int16_t, 5> traitCopy{};  // person data 0x2F to 0x33, in kCopiedTraits' order
    std::int16_t aspiration = 0;
    std::array<int, 3> turnOns{};          // two turn-ons and a turn-off by number, 0 for none
    std::string bio;
    static constexpr std::int16_t kNormalFitness = 500, kFatFitness = 1000;
    // Person data 0x52 and 0x51, the body flags (1 fat).
    std::int16_t fitness = kNormalFitness, bodyFlags = 0;
    // Writes the body flags whole, so a fit or pregnant Sim's other flags go.
    void setFitness(std::int16_t value) {
        fitness = value;
        bodyFlags = value > 501 ? 1 : 0;
    }

    bool operator==(const MadePerson&) const = default;

    static MadePerson fromPersonData(std::span<const std::int16_t> personData);
    void toPersonData(std::span<std::int16_t> personData) const;

    int pointsLeft() const;
    // Sets a trait, less what the points left don't cover, and the sign nearest to the new personality.
    void setTrait(std::size_t trait, std::int16_t value);
    // Sets a sign and the personality that belongs to it.
    void setSign(std::int16_t newSign);
    // Create a Sim's dice, besides the new look. The name, biography and turn-ons stay.
    void startOver(std::int16_t drawnSign);
};

// Empty for 0 and between the ten steps.
std::string_view traitStepSound(int value);

// What keeps a Sim from being accepted, in the order the game asks for them.
enum class MadeSimProblem : std::uint8_t { None, Aspiration, TurnOns, Points, FirstName, LastName, FirstNameLetters, LastNameLetters };

// True when `name` has a letter Create a Sim refuses in a name.
bool hasForbiddenLetter(const std::string& name);

// `age` is the Sim's age flag: a toddler or child needs no aspiration and no turn-ons. `student` asks
// for a last name too, as a family's Sims get the family's.
MadeSimProblem madeSimProblem(const MadePerson& person, int age, const std::string& firstName, const std::string& lastName, bool student);

} // namespace ts2::sim
