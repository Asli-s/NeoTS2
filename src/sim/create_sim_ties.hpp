// Create a Sim's Family Tree page: the family ties a drag of one Sim onto another makes.
#pragma once

#include "formats/famt.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace ts2::sim::castie {

// The chooser's choices, by their button ids.
enum class Choice : std::uint32_t { None = 0, Roomie = 0x2000, Sibling = 0x2001, Spouse = 0x2002, ChildOf = 0x2003, ParentOf = 0x2004 };

// The page's age groups of person data 0x3A (life stage): 1 baby, 2 toddler, 15 child, 18 teen,
// 50 adult (a young adult too) and 51 elder.
int ageGroup(std::int16_t lifeStage);

struct Member {
    std::int16_t lifeStage = 0;  // person data 0x3A
    std::uint32_t species = 1;   // 1 human, 2 and 4 dogs, 8 cats
    std::vector<famt::Tie> ties;
};

using Household = std::map<std::int16_t, Member>;

// A Sim's ties copied for the page: its spouse, its two parents, its siblings, then its children.
std::vector<famt::Tie> pageCopy(const std::vector<famt::Tie>& ties);

// Two Sims of different species open no chooser, apart from a small dog with a large one.
bool opensChooser(const Member& source, const Member& target);

// The choices offered for `source` dropped onto `target`, in the chooser's order. A college offers no
// Spouse.
std::vector<Choice> offered(const Member& source, const Member& target, bool college);

// The choice picked first: what the two already are to each other, else one from their ages.
Choice current(const Household& household, std::int16_t source, std::int16_t target);
Choice preselected(const Member& source, const Member& target);

// Whether accepting a household Sim whose age flag went from `before` to `after` cuts its family
// ties: any change from an adult age, or into one. Changes among toddler, child and teen keep them.
bool ageChangeCutsTies(std::uint32_t before, std::uint32_t after);

// Whether a neighbor holds a tie to a father or mother in `ties`, null without a neighborhood.
bool hasParent(const std::map<std::int16_t, std::vector<famt::Tie>>* ties, std::int16_t neighbor);

// The source first loses every tie in the household, then takes the family the choice gives it.
void apply(Household& household, std::int16_t source, std::int16_t target, Choice choice);

} // namespace ts2::sim::castie
