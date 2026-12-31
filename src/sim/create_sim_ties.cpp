#include "sim/create_sim_ties.hpp"

#include <algorithm>
#include <iterator>

namespace ts2::sim::castie {

namespace {

constexpr std::uint32_t kParent0 = 0, kParent1 = 1, kSpouse = 2, kSibling = 3, kChild = 4;
constexpr int kAdult = 50, kElder = 51;

void add(Household& h, std::int16_t sim, std::uint32_t type, std::int16_t other) {
    if (const auto it = h.find(sim); it != h.end()) {
        it->second.ties.push_back({type, other});
    }
}

void remove(Household& h, std::int16_t sim, std::int16_t other) {
    if (const auto it = h.find(sim); it != h.end()) {
        std::erase_if(it->second.ties, [&](const famt::Tie& t) { return t.other == other; });
    }
}

void cut(Household& h, std::int16_t a, std::int16_t b) {
    remove(h, a, b);
    remove(h, b, a);
}

// The first household Sim `sim` holds a tie of `type` to.
std::optional<std::int16_t> first(const Household& h, std::int16_t sim, std::uint32_t type) {
    const auto it = h.find(sim);
    if (it == h.end()) {
        return std::nullopt;
    }
    for (const auto& t : it->second.ties) {
        if (t.type == type) {
            return h.contains(t.other) ? std::optional(t.other) : std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<std::int16_t> all(const Household& h, std::int16_t sim, std::uint32_t type) {
    std::vector<std::int16_t> out;
    if (const auto it = h.find(sim); it != h.end()) {
        for (const auto& t : it->second.ties) {
            if (t.type == type) {
                out.push_back(t.other);
            }
        }
    }
    return out;
}

void makeSibling(Household& h, std::int16_t source, std::int16_t target) {
    for (const std::uint32_t slot : {kParent0, kParent1}) {
        if (const auto parent = first(h, target, slot)) {
            add(h, *parent, kChild, source);
            add(h, source, slot, *parent);
        }
    }
    for (const std::int16_t s : all(h, target, kSibling)) {
        if (h.contains(s)) {
            add(h, s, kSibling, source);
            add(h, source, kSibling, s);
        }
    }
    add(h, target, kSibling, source);
    add(h, source, kSibling, target);
}

void makeSpouse(Household& h, std::int16_t source, std::int16_t target) {
    const auto children = all(h, target, kChild);
    // The target's old spouse leaves the target and its children.
    if (const auto old = first(h, target, kSpouse)) {
        cut(h, *old, target);
        for (const std::int16_t c : children) {
            if (h.contains(c)) {
                cut(h, *old, c);
            }
        }
    }
    add(h, target, kSpouse, source);
    add(h, source, kSpouse, target);
    for (const std::int16_t c : children) {
        if (h.contains(c)) {
            add(h, c, first(h, c, kParent0) ? kParent1 : kParent0, source);
            add(h, source, kChild, c);
        }
    }
}

void makeChild(Household& h, std::int16_t source, std::int16_t target) {
    // A sibling of the target's children, with the parents of the first of them that has any.
    bool parents = false;
    for (const std::int16_t c : all(h, target, kChild)) {
        if (!h.contains(c)) {
            continue;
        }
        add(h, c, kSibling, source);
        add(h, source, kSibling, c);
        if (!parents) {
            for (const std::uint32_t slot : {kParent0, kParent1}) {
                if (const auto parent = first(h, c, slot)) {
                    add(h, *parent, kChild, source);
                    add(h, source, slot, *parent);
                    parents = true;
                }
            }
        }
    }
    if (parents) {
        return;
    }
    const auto spouse = first(h, target, kSpouse);
    add(h, source, kParent0, target);
    add(h, target, kChild, source);
    if (spouse) {
        add(h, source, kParent1, *spouse);
        add(h, *spouse, kChild, source);
    }
}

void makeParent(Household& h, std::int16_t source, std::int16_t target) {
    const auto siblings = all(h, target, kSibling);
    const auto p0 = first(h, target, kParent0), p1 = first(h, target, kParent1);
    // With two parents already, the second leaves the first, the target and its siblings.
    if (p0 && p1) {
        cut(h, *p0, *p1);
        cut(h, *p1, target);
        for (const std::int16_t s : siblings) {
            if (h.contains(s)) {
                cut(h, *p1, s);
            }
        }
    }
    std::uint32_t slot = kParent0;
    if (p0) {
        slot = kParent1;
        add(h, *p0, kSpouse, source);
        add(h, source, kSpouse, *p0);
    } else if (p1) {
        add(h, *p1, kSpouse, source);
        add(h, source, kSpouse, *p1);
    }
    add(h, target, slot, source);
    add(h, source, kChild, target);
    for (const std::int16_t s : siblings) {
        if (h.contains(s)) {
            add(h, s, slot, source);
            add(h, source, kChild, s);
        }
    }
}

} // namespace

int ageGroup(std::int16_t lifeStage) {
    if (lifeStage <= 1) {
        return 1;
    }
    if (lifeStage == 2) {
        return 2;
    }
    if (lifeStage <= 15) {
        return 15;
    }
    if (lifeStage <= 18) {
        return 18;
    }
    return lifeStage <= kAdult ? kAdult : kElder;
}

std::vector<famt::Tie> pageCopy(const std::vector<famt::Tie>& ties) {
    std::vector<famt::Tie> out;
    const auto firstOf = [&](std::uint32_t type) {
        const auto it = std::find_if(ties.begin(), ties.end(), [&](const famt::Tie& t) { return t.type == type; });
        if (it != ties.end()) {
            out.push_back(*it);
        }
    };
    firstOf(kSpouse);
    firstOf(kParent0);
    firstOf(kParent1);
    for (const std::uint32_t type : {kSibling, kChild}) {
        std::copy_if(ties.begin(), ties.end(), std::back_inserter(out), [&](const famt::Tie& t) { return t.type == type; });
    }
    return out;
}

bool opensChooser(const Member& source, const Member& target) {
    const bool dogs = (source.species == 2 && target.species == 4) || (source.species == 4 && target.species == 2);
    return source.species == target.species || dogs;
}

std::vector<Choice> offered(const Member& source, const Member& target, bool college) {
    const int a = ageGroup(source.lifeStage), b = ageGroup(target.lifeStage);
    std::vector<Choice> out{Choice::Roomie};
    if (a == b || (a < kAdult && b < kAdult)) {
        out.push_back(Choice::Sibling);
    }
    if (!college && a == b && a >= kAdult && source.species == 1) {
        out.push_back(Choice::Spouse);
    }
    if (a < b) {
        if (b == kAdult || (b == kElder && a == kAdult)) {
            out.push_back(Choice::ChildOf);
        }
    } else if (a > b && (a == kAdult || (a == kElder && b == kAdult))) {
        out.push_back(Choice::ParentOf);
    }
    return out;
}

Choice current(const Household& household, std::int16_t source, std::int16_t target) {
    const auto s = household.find(source), t = household.find(target);
    if (s == household.end() || t == household.end()) {
        return Choice::None;
    }
    const auto toSource = std::find_if(t->second.ties.begin(), t->second.ties.end(), [&](const famt::Tie& x) { return x.other == source; });
    const bool back = std::any_of(s->second.ties.begin(), s->second.ties.end(), [&](const famt::Tie& x) { return x.other == target; });
    if (toSource == t->second.ties.end() || !back) {
        return Choice::None;
    }
    switch (toSource->type) {
    case kParent0:
    case kParent1: return Choice::ParentOf;
    case kSpouse: return Choice::Spouse;
    case kSibling: return Choice::Sibling;
    case kChild: return Choice::ChildOf;
    default: return Choice::None;
    }
}

Choice preselected(const Member& source, const Member& target) {
    const int a = ageGroup(source.lifeStage), b = ageGroup(target.lifeStage);
    if (a == b) {
        return a < kAdult ? Choice::Sibling : Choice::Roomie;
    }
    if (a == kAdult || b == kAdult) {
        return b < a ? Choice::ParentOf : Choice::ChildOf;
    }
    // With no adult among them, they are siblings while the older is under adult.
    return (b < a ? a : b) < kAdult ? Choice::Sibling : Choice::Roomie;
}

bool ageChangeCutsTies(std::uint32_t before, std::uint32_t after) {
    constexpr std::uint32_t kAdultAges = 0x08 | 0x10 | 0x40;
    const bool wasAdult = (before & kAdultAges) != 0, isAdult = (after & kAdultAges) != 0;
    return before != after && (wasAdult || isAdult);
}

bool hasParent(const std::map<std::int16_t, std::vector<famt::Tie>>* ties, std::int16_t neighbor) {
    if (ties == nullptr) {
        return false;
    }
    const auto own = ties->find(neighbor);
    return own != ties->end() && std::ranges::any_of(own->second, [](const famt::Tie& t) { return t.type == kParent0 || t.type == kParent1; });
}

void apply(Household& household, std::int16_t source, std::int16_t target, Choice choice) {
    if (choice == Choice::None || !household.contains(source) || !household.contains(target)) {
        return;
    }
    for (const auto& [id, member] : household) {
        if (id != source) {
            cut(household, source, id);
        }
    }
    switch (choice) {
    case Choice::Sibling: makeSibling(household, source, target); break;
    case Choice::Spouse: makeSpouse(household, source, target); break;
    case Choice::ChildOf: makeChild(household, source, target); break;
    case Choice::ParentOf: makeParent(household, source, target); break;
    default: break;
    }
}

} // namespace ts2::sim::castie
