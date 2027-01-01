#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// Animate primitives name an animation by an entry of a string list in the object's code. Each object
// keeps parallel lists for the ages of Sims, the same entry meaning the same action in each: adult,
// child, toddler, teen, elder and baby. A Sim plays its own age's entry when it names an animation
// the game has, else the adult one.
namespace animation_list {
constexpr std::uint8_t kAdult = 0x81, kChild = 0x82, kSocial = 0x83, kObject = 0x86, kToddler = 0x89, kTeen = 0x8A,
                       kElder = 0x8B, kBaby = 0x91, kCat = 0x8C, kLargeDog = 0x8D, kPuppy = 0x99, kKitten = 0x9A, kSmallDog = 0x9B,
                       kElderLargeDog = 0x9C, kElderSmallDog = 0x9D, kElderCat = 0x9E;
}

// The list a Sim of this age (person data "age": 0 baby, 2 toddler, 3-15 child, 16-18 teen,
// 19-50 adult, over 50 elder) reads for an animation from `list`: its age's list for the adult
// list, any other list as it is. A pet (`species` is person data 0xBA) reads its species' list for
// the adult list or the large dog's, and a cat for the cat's too. `grownUp` gives the list tried
// next, when the first names no animation: the adult one, though a puppy or kitten keeps its own.
std::uint8_t ageAnimationList(std::uint8_t list, std::int16_t age, std::int16_t species = 0, bool grownUp = false);

// The list an object's animation is read from when it plays with a Sim (Animate Object byte 10 flag
// 0x02): the object list 0x86 for an adult human, else one list per age and species. `species` is
// person data 0xBA, `age` as above. Other species read 0x86 too.
std::uint16_t objectAnimationList(std::int16_t species, std::int16_t age);

// A person in a social animation: its species (person data 0xBA: 0 human, 1 big dog, 2 small dog,
// 3 cat) and age.
struct SocialActor {
    std::int16_t species = 0;
    std::int16_t age = 0;
};
// Social animations (list 0x83) are named for who plays them with whom: "<actor>2<partner>-" before
// the entry, as in "a2t-" for an adult with a teen. Humans' letters are e elder, a adult, t teen,
// c child, p toddler and b baby. Pets' are d big dog, l small dog, f cat, w puppy and k kitten, with
// i, j and g for the elders.
// Returns the prefixes to look for, in order: their own, then with a teen, an elder or a human with a
// pet as an adult, then with the partner as another pet.
std::vector<std::string> socialPrefixes(SocialActor actor, SocialActor partner);

// The clips to try in order: the actor's own letter in place of "a2o-", then for a teen, an elder or an elder
// pet its kind's adult clip.
std::vector<std::string> objectClipNames(std::string_view clip, SocialActor actor);

// The age value Sims of an age data age flag (SimLook::age) have in their person data.
std::int16_t ageValue(std::uint32_t ageFlag);

// The animation an entry names: the entry without its kind ("a-idle-...-breatheloop(idle)" names
// "a-idle-...-breatheloop"), and without the "_anim" that ends every animation's resource name.
std::string animationName(std::string_view entry);

// What kind of animation an entry is, from the word in its "(...)" suffix (any case), as Animate Stop's category
// stops pick them. An entry without one is kNoCategory (the game makes it Normal, or Carry when its
// clip has a target of type 2). An unknown word is kUnknownCategory.
namespace animation_category {
constexpr std::uint8_t kUnknownCategory = 0, kNoCategory = 1, kNormal = 2, kCarry = 3, kIdle = 4, kGesture = 5, kReaction = 6,
                       kFacial = 7, kFacialIdle = 8, kReceptivity = 9;
}
std::uint8_t animationCategory(std::string_view entry);

// "Idle - System": the code whose lists hold the Sims' standing idles. Entry 0x25 is each age's
// plain standing breathing loop.
constexpr std::uint32_t kIdleSystemGroup = 0x7F05CC2C;
constexpr std::uint16_t kStandingIdleEntry = 0x25;

} // namespace ts2::content
