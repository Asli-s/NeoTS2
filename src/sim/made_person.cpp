#include "sim/made_person.hpp"

#include "content/turn_ons.hpp"
#include "sim/genetics.hpp"

#include <algorithm>
#include <array>
#include <numeric>

namespace ts2::sim {

namespace {

constexpr std::size_t kSign = 0x46, kAspiration = 0x2E, kFitness = 0x52, kBodyFlags = 0x51;

void set(std::span<std::int16_t> data, std::size_t index, std::int16_t value) {
    if (index < data.size()) {
        data[index] = value;
    }
}

} // namespace

// The letters a name can't have, as Windows file names can't.
bool hasForbiddenLetter(const std::string& name) {
    return name.find_first_of("\\/:;*?<>|") != std::string::npos;
}

MadePerson MadePerson::fromPersonData(std::span<const std::int16_t> personData) {
    const auto at = [&](std::size_t index) { return index < personData.size() ? personData[index] : std::int16_t{0}; };
    MadePerson person;
    for (std::size_t i = 0; i < person.traits.size(); ++i) {
        person.traits[i] = std::clamp<std::int16_t>(at(kPersonalityTraits[i]), 0, kMostTrait);
    }
    for (std::size_t i = 0; i < person.traitCopy.size(); ++i) {
        person.traitCopy[i] = at(kTraitCopies + i);
    }
    person.sign = at(kSign);
    person.aspiration = at(kAspiration);
    person.fitness = at(kFitness);
    person.bodyFlags = at(kBodyFlags);
    content::listTurnOns(personData, false, std::span(person.turnOns).first(kTurnOnSlots));
    content::listTurnOns(personData, true, std::span(person.turnOns).subspan(kTurnOnSlots));
    return person;
}

void MadePerson::toPersonData(std::span<std::int16_t> personData) const {
    for (std::size_t i = 0; i < traits.size(); ++i) {
        set(personData, kPersonalityTraits[i], traits[i]);
    }
    for (std::size_t i = 0; i < traitCopy.size(); ++i) {
        set(personData, kTraitCopies + i, traitCopy[i]);
    }
    set(personData, kSign, sign);
    set(personData, kAspiration, aspiration);
    set(personData, kFitness, fitness);
    set(personData, kBodyFlags, bodyFlags);
    const auto ons = content::turnOnBits(std::span(turnOns).first(kTurnOnSlots));
    const auto offs = content::turnOnBits(std::span(turnOns).subspan(kTurnOnSlots));
    for (std::size_t g = 0; g < content::kTurnOnGroups.size(); ++g) {
        set(personData, content::kTurnOnGroups[g].turnOns, ons[g]);
        set(personData, content::kTurnOnGroups[g].turnOffs, offs[g]);
    }
}

int MadePerson::pointsLeft() const {
    return kPoints - std::accumulate(traits.begin(), traits.end(), 0);
}

void MadePerson::setTrait(std::size_t trait, std::int16_t value) {
    if (trait >= traits.size()) {
        return;
    }
    traits[trait] = std::clamp<std::int16_t>(value, 0, kMostTrait);
    if (const int left = pointsLeft(); left < 0) {
        traits[trait] = static_cast<std::int16_t>(std::max(0, traits[trait] + left));
    }
    Personality personality;
    for (std::size_t i = 0; i < traits.size(); ++i) {
        personality[kPersonalityTraits[i]] = traits[i];
    }
    sign = zodiacSign(personality);
}

void MadePerson::setSign(std::int16_t newSign) {
    const Personality own = signPersonality(newSign);
    if (own.empty()) {
        return;
    }
    sign = newSign;
    for (std::size_t i = 0; i < traits.size(); ++i) {
        const auto it = own.find(kPersonalityTraits[i]);
        traits[i] = it != own.end() ? it->second : std::int16_t{0};
    }
}

void MadePerson::startOver(std::int16_t drawnSign) {
    setSign(drawnSign);
    for (std::size_t i = 0; i < traitCopy.size(); ++i) {
        const auto trait = std::ranges::find(kPersonalityTraits, kCopiedTraits[i]);
        traitCopy[i] = traits[static_cast<std::size_t>(trait - kPersonalityTraits.begin())];
    }
    aspiration = 0;
    setFitness(kNormalFitness);
}

std::string_view traitStepSound(int value) {
    static constexpr std::array<std::string_view, 10> kSounds{"ui_cas_personalityone",   "ui_cas_personalitytwo",   "ui_cas_personalitythree",
                                                              "ui_cas_personalityfour",  "ui_cas_personalityfive",  "ui_cas_personalitysix",
                                                              "ui_cas_personalityseven", "ui_cas_personalityeight", "ui_cas_personalitynine",
                                                              "ui_cas_personalityten"};
    if (value <= 0 || value > MadePerson::kMostTrait || value % MadePerson::kTraitStep != 0) {
        return {};
    }
    return kSounds[static_cast<std::size_t>(value / MadePerson::kTraitStep - 1)];
}

MadeSimProblem madeSimProblem(const MadePerson& person, int age, const std::string& firstName, const std::string& lastName, bool student) {
    constexpr int kToddlerOrChild = 1 | 2;
    if ((age & kToddlerOrChild) == 0) {
        if (person.aspiration == 0) {
            return MadeSimProblem::Aspiration;
        }
        if (std::find(person.turnOns.begin(), person.turnOns.end(), 0) != person.turnOns.end()) {
            return MadeSimProblem::TurnOns;
        }
    }
    if (person.pointsLeft() > 0) {
        return MadeSimProblem::Points;
    }
    if (firstName.empty()) {
        return MadeSimProblem::FirstName;
    }
    if (student && lastName.empty()) {
        return MadeSimProblem::LastName;
    }
    if (hasForbiddenLetter(firstName)) {
        return MadeSimProblem::FirstNameLetters;
    }
    return student && hasForbiddenLetter(lastName) ? MadeSimProblem::LastNameLetters : MadeSimProblem::None;
}

} // namespace ts2::sim
