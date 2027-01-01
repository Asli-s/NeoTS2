#include "content/animation_lists.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace ts2::content {

std::uint8_t ageAnimationList(std::uint8_t list, std::int16_t age, std::int16_t species, bool grownUp) {
    constexpr std::int16_t kLargeDog = 1, kSmallDog = 2, kCat = 3;
    const bool anyPets = list == animation_list::kAdult || list == animation_list::kLargeDog;
    if ((anyPets && species >= kLargeDog && species <= kCat) || (list == animation_list::kCat && species == kCat)) {
        constexpr std::int16_t kOldestYoung = 18, kOldestAdult = 50;
        if (age <= kOldestYoung) {
            return species == kCat ? animation_list::kKitten : animation_list::kPuppy;
        }
        const bool elder = age > kOldestAdult && !grownUp;
        switch (species) {
        case kLargeDog: return elder ? animation_list::kElderLargeDog : animation_list::kLargeDog;
        case kSmallDog: return elder ? animation_list::kElderSmallDog : animation_list::kSmallDog;
        default:        return elder ? animation_list::kElderCat : animation_list::kCat;
        }
    }
    if (list != animation_list::kAdult || species != 0 || grownUp) {
        return list;
    }
    if (age <= 1) {
        return animation_list::kBaby;
    }
    if (age == 2) {
        return animation_list::kToddler;
    }
    if (age <= 15) {
        return animation_list::kChild;
    }
    if (age <= 18) {
        return animation_list::kTeen;
    }
    return age <= 50 ? animation_list::kAdult : animation_list::kElder;
}

std::uint16_t objectAnimationList(std::int16_t species, std::int16_t age) {
    constexpr std::uint16_t kHumanElder = 0x190, kHumanTeen = 0x191, kHumanChild = 0x192, kHumanToddler = 0x193, kHumanBaby = 0x194;
    constexpr std::int16_t kOldestYoung = 18, kOldestAdult = 50;
    switch (species) {
    case 0:
        if (age > kOldestAdult) {
            return kHumanElder;
        }
        if (age > kOldestYoung) {
            return animation_list::kObject;
        }
        return age > 15 ? kHumanTeen : age > 2 ? kHumanChild : age == 2 ? kHumanToddler : kHumanBaby;
    case 1:
        return age > kOldestAdult ? 0x19A : age > kOldestYoung ? 0x195 : 0x197;
    case 2:
        return age > kOldestAdult ? 0x19B : age > kOldestYoung ? 0x199 : 0x197;
    case 3:
        return age > kOldestAdult ? 0x19C : age > kOldestYoung ? 0x196 : 0x198;
    default:
        return animation_list::kObject;
    }
}

namespace {

char socialLetter(SocialActor actor) {
    const std::int16_t age = actor.age;
    const auto pet = [age](char elder, char adult, char young) { return age > 50 ? elder : age > 18 ? adult : young; };
    switch (actor.species) {
    case 1: return pet('i', 'd', 'w');
    case 2: return pet('j', 'l', 'w');
    case 3: return pet('g', 'f', 'k');
    default: break;
    }
    if (age > 50) {
        return 'e';
    }
    if (age > 18) {
        return 'a';
    }
    if (age > 15) {
        return 't';
    }
    if (age >= 3) {
        return 'c';
    }
    return age == 2 ? 'p' : 'b';
}

// The letter tried in place of a pet partner's own. A big dog keeps its own.
char otherPet(char letter) {
    switch (letter) {
    case 'g': return 'f';
    case 'j': return 'l';
    case 'i': return 'd';
    case 'f': return 'l';
    case 'l': return 'd';
    case 'k': return 'w';
    case 'w': return 'k';
    default: return letter;
    }
}

// The next pet to try after `letter`, which came after `before`: puppies go on as cats, kittens as small
// dogs, and cats and small dogs as each other, then as big dogs. 0 after a big dog and for humans.
char nextPet(char letter, char before) {
    switch (letter) {
    case 'k': return 'l';
    case 'w': return 'f';
    case 'l': return before == 'f' ? 'd' : 'f';
    case 'f': return before == 'l' ? 'd' : 'l';
    default: return 0;
    }
}

} // namespace

std::vector<std::string> socialPrefixes(SocialActor actor, SocialActor partner) {
    const auto prefix = [](char me, char them) { return std::string{me, '2', them, '-'}; };
    const char mine = socialLetter(actor), theirs = socialLetter(partner);
    // An actor who is an elder pet plays as an adult of its kind.
    const char mineOlder = actor.age <= 15 || (actor.species != 0 && actor.age <= 50) ? mine
                           : actor.species == 0                                       ? 'a'
                                                                                      : otherPet(mine);
    const char theirsOlder = partner.species != 0                       ? otherPet(theirs)
                             : actor.species != 0 || partner.age > 15 ? 'a'
                                                                        : theirs;
    std::vector<std::string> out{prefix(mine, theirs), prefix(mineOlder, theirs), prefix(mine, theirsOlder), prefix(mineOlder, theirsOlder)};
    for (const char me : mine == mineOlder ? std::string{mine} : std::string{mine, mineOlder}) {
        char before = theirs;
        for (char them = theirsOlder; const char next = nextPet(them, before);) {
            out.push_back(prefix(me, next));
            before = std::exchange(them, next);
        }
    }
    return out;
}

std::vector<std::string> objectClipNames(std::string_view clip, SocialActor actor) {
    constexpr std::size_t kPrefixDash = 3;
    constexpr std::int16_t kOldestAdult = 50;
    const std::string rest = "2o-" + std::string(clip.find('-') == kPrefixDash ? clip.substr(kPrefixDash + 1) : clip);
    const char mine = socialLetter(actor);
    std::vector<std::string> names{mine + rest};
    if (actor.species == 0 ? mine == 't' || mine == 'e' : actor.age > kOldestAdult) {
        names.push_back((actor.species == 0 ? 'a' : otherPet(mine)) + rest);
    }
    return names;
}

std::int16_t ageValue(std::uint32_t ageFlag) {
    switch (ageFlag) {
    case 0x20: return 0;   // baby
    case 0x01: return 2;   // toddler
    case 0x02: return 3;   // child
    case 0x04: return 16;  // teen
    case 0x10: return 51;  // elder
    default: return 19;    // adult, young adult
    }
}

std::uint8_t animationCategory(std::string_view entry) {
    namespace c = animation_category;
    const auto open = entry.rfind('(');
    if (entry.empty() || entry.back() != ')' || open == std::string_view::npos) {
        return c::kNoCategory;
    }
    const std::string_view word = entry.substr(open + 1, entry.size() - open - 2);
    static constexpr std::pair<std::string_view, std::uint8_t> kWords[] = {
        {"animation", c::kNormal}, {"carry", c::kCarry}, {"idle", c::kIdle}, {"gesture", c::kGesture}, {"reaction", c::kReaction},
        {"facial", c::kFacial}, {"facialidle", c::kFacialIdle}, {"facial idle", c::kFacialIdle}, {"receptivity", c::kReceptivity}};
    // The game compares the word ignoring case: "(Carry)" is a carry.
    const auto same = [&](std::string_view name) {
        return word.size() == name.size() && std::equal(word.begin(), word.end(), name.begin(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == b;
               });
    };
    for (const auto& [name, category] : kWords) {
        if (same(name)) {
            return category;
        }
    }
    return c::kUnknownCategory;
}

std::string animationName(std::string_view entry) {
    if (!entry.empty() && entry.back() == ')') {
        if (const auto open = entry.rfind('('); open != std::string_view::npos) {
            entry = entry.substr(0, open);
        }
    }
    // Some shipped entries end in a space ("a-soc-talkRespond-side-loop100-disagree-disgust ").
    const auto first = entry.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return {};
    }
    entry = entry.substr(first, entry.find_last_not_of(' ') - first + 1);
    // Some custom content writes the whole resource name.
    constexpr std::string_view kResourceEnd = "_anim";
    if (entry.ends_with(kResourceEnd)) {
        entry.remove_suffix(kResourceEnd.size());
    }
    return std::string(entry);
}

} // namespace ts2::content
