#include "scene/age_data.hpp"

#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/outfit_hair.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <tuple>

namespace ts2::scene {

namespace {

namespace sg = ts2::scenegraph;

constexpr std::uint32_t kHair = 0x01, kFace = 0x02, kTop = 0x04, kBody = 0x08, kBottom = 0x10, kGlasses = 0x20;
constexpr std::uint32_t kSkinCategory = 0x80, kPlantCategory = 0x800;
constexpr int kCategories = 13;  // 0x1 to 0x1000
constexpr std::uint32_t kToddler = 0x01, kChild = 0x02, kTeen = 0x04, kAdult = 0x08, kElder = 0x10, kBaby = 0x20, kYoungAdult = 0x40;
constexpr std::uint32_t kHuman = 1;
constexpr const char* kGreyHair = "00000005-0000-0000-0000-000000000000";
constexpr const char* kNoSkinTone = "00000002-0000-0000-0000-000000000000";
constexpr const char* kUnknownHair = "00000002-0000-0000-0000-000000000000";
constexpr const char* kOtherHair = "00000006-0000-0000-0000-000000000000";
// The outfits whose hairs the copy back keeps in the Sim's hair colour.
constexpr std::uint32_t kHairCopyCategories = 0x1779;

std::uint32_t listKey(std::uint32_t category, std::uint32_t part) {
    return category << 16 | part;
}

// The catalog's flags for an outfit category. 1 keeps hairs of flag 2 out of it, 2 leaves it out of
// the clothes drawn at random.
std::uint32_t categoryFlags(std::uint32_t category) {
    switch (category) {
    case 0x08: case 0x10: case 0x40: case 0x80: case 0x200: return 1;
    case 0x400: return 2;
    case 0x800: return 3;
    default: return 0;
    }
}

bool isList(const std::string& name) {
    for (const char* prefix : {"listcnt", "lk", "ls", "le"}) {
        if (name.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

// The parts a Sim of these looks wears, as the catalog has them for it.
struct Looks {
    std::uint32_t species = kHuman, age = 0, gender = 0, fitness = 0;
    std::string skin, hair;
};

Looks looksOf(const AgeData& d) {
    const auto text = [&](const char* name) {
        const auto it = d.properties.find(name);
        return it != d.properties.end() ? it->second : std::string();
    };
    Looks l;
    l.species = propset::number(d.properties, "species");
    if (l.species == 0) {
        l.species = kHuman;
    }
    l.age = propset::number(d.properties, "age");
    l.gender = propset::number(d.properties, "gender");
    l.fitness = propset::number(d.properties, "fitness");
    l.skin = text("skincolor");
    l.hair = text("haircolor");
    return l;
}

bool noTone(const std::string& tone) {
    return std::all_of(tone.begin(), tone.end(), [](char c) { return c == '0'; });
}

// Whether a GUID is all zeros, the catalog's "none".
bool none(const std::string& guid) {
    const std::string g = catalogGuid(guid);
    return std::all_of(g.begin(), g.end(), [](char c) { return c == '0'; });
}

// The catalog draws both makers of age data share: the bare skin outfit and clothes drawn at
// random, into the new data `n_`, for Sims of age `drawAge_`.
class CatalogDraws {
protected:
    CatalogDraws(const OutfitCatalog& catalog, OutfitRandom& random, std::uint32_t drawAge)
        : catalog_(catalog), random_(random), drawAge_(drawAge) {}

    // The bare skin outfit's parts from the catalog: per part, the first that matches the Sim's
    // fitness, else the last of fitness 0, else the first. A young adult wears an adult's.
    void defaultOutfits(AgeData& d) {
        const Looks now = looksOf(d);
        PartQuery q;
        q.age = now.age == kYoungAdult ? kAdult : now.age;
        q.gender = now.gender;
        q.species = now.species;
        q.skinTone = now.skin;
        q.hairTone = now.hair;
        q.category = kSkinCategory;
        for (const std::uint32_t part : {kFace, kHair, kTop, kBottom, kBody}) {
            d.lists.erase(listKey(kSkinCategory, part));
            q.part = part;
            const auto found = findParts(catalog_, q);
            const CatalogPart* pick = nullptr;
            for (const auto* p : found) {
                if (p->fitness == now.fitness) {
                    pick = p;
                    break;
                }
            }
            if (pick == nullptr) {
                for (const auto* p : found) {
                    if (p->fitness == 0) {
                        pick = p;
                    }
                }
            }
            if (pick == nullptr && !found.empty()) {
                pick = found.front();
            }
            if (pick != nullptr) {
                d.lists[listKey(kSkinCategory, part)].push_back(pick->key);
            }
        }
    }

    // The catalog's parts for the drawn age in an outfit category, kept by their flags: those with
    // one of `wanted` (any for -1) and none of `unwanted`.
    std::vector<const CatalogPart*> candidates(std::uint32_t part, std::uint32_t category, std::int64_t wanted,
                                               std::uint32_t unwanted) {
        const Looks now = looksOf(n_);
        PartQuery q;
        q.age = drawAge_;
        q.gender = now.gender;
        q.species = now.species;
        q.skinTone = now.skin;
        q.hairTone = now.hair;
        q.part = part;
        q.category = category;
        std::vector<const CatalogPart*> kept;
        if (wanted == 0) {
            if (unwanted == 0) {
                kept = findParts(catalog_, q);
            }
            return kept;
        }
        for (const auto* p : findParts(catalog_, q)) {
            if ((wanted == -1 || (p->flags & static_cast<std::uint32_t>(wanted))) && !(p->flags & unwanted)) {
                kept.push_back(p);
            }
        }
        return kept;
    }

    void put(std::uint32_t category, std::uint32_t part, const std::vector<const CatalogPart*>& from,
             std::initializer_list<std::uint32_t> clears) {
        for (const std::uint32_t c : clears) {
            n_.lists.erase(listKey(category, c));
        }
        n_.lists[listKey(category, part)].push_back(from[random_.below(static_cast<std::uint32_t>(from.size()))]->key);
    }

    // One round of clothes drawn at random for every outfit but the skin and the PlantSim's: a
    // full body about half the time, else a top and a bottom, else a body after all.
    void fill(std::int64_t wanted, std::uint32_t unwanted) {
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if ((c & (kSkinCategory | kPlantCategory)) || (categoryFlags(c) & 2)) {
                continue;
            }
            if (random_.below(100) > 50) {
                if (const auto bodies = candidates(kBody, c, wanted, unwanted); !bodies.empty()) {
                    put(c, kBody, bodies, {kBody, kBottom, kTop});
                    continue;
                }
            }
            if (const auto tops = candidates(kTop, c, wanted, unwanted); !tops.empty()) {
                put(c, kTop, tops, {kBody, kTop});
            }
            if (const auto bottoms = candidates(kBottom, c, wanted, unwanted); !bottoms.empty()) {
                put(c, kBottom, bottoms, {kBody, kBottom});
                continue;
            }
            if (const auto bodies = candidates(kBody, c, wanted, unwanted); !bodies.empty()) {
                put(c, kBody, bodies, {kBody, kBottom, kTop});
            }
        }
    }

    // Hairs as the copy keeps them: a hair of no colour, the Sim's colour or "Other" stays, and any
    // other becomes its family's hair for the outfit, else stays as it is.
    std::vector<sg::Link> inHairColour(const std::vector<sg::Link>& hairs, std::uint32_t category, const Looks& now) {
        std::vector<sg::Link> out;
        const std::string colour = catalogGuid(none(now.hair) ? std::string(kUnknownHair) : now.hair);
        for (const auto& hair : hairs) {
            const CatalogPart* p = findPart(catalog_, hair);
            if (p == nullptr || noTone(p->hairTone) || p->hairTone == colour || p->hairTone == catalogGuid(kOtherHair)) {
                out.push_back(hair);
                continue;
            }
            PartFilter q;
            q.parts = kHair;
            q.species = now.species;
            q.age = now.age;
            q.gender = now.gender;
            if (!none(now.skin)) {
                q.skinTone = now.skin;
            }
            q.hairTone = colour;
            q.category = category;
            q.family = p->family;
            if (categoryFlags(category) & 1) {
                q.excludedFlags = 2;
            }
            q.requiredFlags = p->flags;
            const CatalogPart* pick = first(q);
            if (pick == nullptr) {
                q.requiredFlags.reset();
                pick = first(q);
            }
            out.push_back(pick != nullptr ? pick->key : hair);
        }
        return out;
    }

    const CatalogPart* first(const PartFilter& f) {
        const auto found = filterParts(catalog_, f, 1);
        return found.empty() ? nullptr : found.front();
    }

    // The hair spread after a made Sim's look is put together: the first hair of the active outfit
    // goes into every outfit but the bare skin, the PlantSim's and the leaf one, each outfit taking
    // the version of it the game's Sim builder picks for it (outfitHair, any colour the game doesn't
    // ship counting as the Sim's). An outfit no version fits loses its hair list.
    void spreadHair(AgeData& d, HairFamilies* families) {
        std::uint32_t active = propset::number(d.properties, "activecat");
        if (active == 0) {
            active = 1;
        }
        const auto from = d.lists.find(listKey(active, kHair));
        if (from == d.lists.end() || from->second.empty()) {
            return;
        }
        spreadHair(d, from->second.front(), families);
    }

    // Spreads `hair` as above.
    void spreadHair(AgeData& d, scenegraph::Link hair, HairFamilies* families) {
        constexpr std::uint32_t kKeptCategories = 0xC80;
        // Hairs are matched for the age the look is drawn for, an adult's for a young adult.
        AgeData sim;
        sim.properties = d.properties;
        sim.properties["age"] = std::to_string(drawAge_);
        const auto tone = d.properties.find("haircolor");
        const std::string colour = tone != d.properties.end() ? tone->second : std::string();
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c & kKeptCategories) {
                continue;
            }
            if (const auto picked = outfitHair(catalog_, sim, hair, c, colour, true, families)) {
                d.lists[listKey(c, kHair)] = {*picked};
            } else {
                d.lists.erase(listKey(c, kHair));
            }
        }
    }

    const OutfitCatalog& catalog_;
    OutfitRandom& random_;
    std::uint32_t drawAge_;
    AgeData n_;
};

class AgeUp : CatalogDraws {
public:
    AgeUp(const AgeData& old, std::uint32_t age, const std::vector<CatalogPart>& own, const OutfitCatalog& catalog,
          OutfitRandom& random)
        : CatalogDraws(catalog, random, age), a_(old), age_(age), own_(own), was_(looksOf(old)) {}

    std::optional<AgeData> run() {
        if (was_.species != kHuman) {
            return growPet();
        }
        copy();
        n_.properties["age"] = std::to_string(age_);
        if (age_ == kElder) {
            n_.properties["haircolor"] = kGreyHair;
        }
        n_.properties["stretch"] = age_ == kTeen ? "0.94" : "1";
        standOnOwnSkeleton(n_);
        if (!faces()) {
            return std::nullopt;
        }
        defaultOutfits(n_);
        hairs();
        clothes();
        plantParts();
        return copyBack();
    }

private:
    // The new age stands on its own skeleton, whatever the file named.
    void standOnOwnSkeleton(AgeData& data) const {
        constexpr std::uint32_t kModel = 0xE519C933, kSharedGroup = 0x1C0532FA;
        for (const char* name : {"skeletonkeyidx", "skeltype", "skelgroup", "skelinst"}) {
            data.properties.erase(name);
        }
        const hash::ScenegraphKey key = hash::scenegraphKey(skeletonOf(age_, was_.species) + "_cres");
        data.skeleton = sg::Link{kModel, kSharedGroup, key.instance, key.instanceHigh};
    }

    // A pet's file holds its parts for every age it can reach. Each kind (face, body, fur cards, ears,
    // tail) that has some of the new age is swapped in every outfit but the bare skin.
    std::optional<AgeData> growPet() {
        constexpr std::uint32_t kPetParts = 0x3FEA, kCatSpecies = 8, kNotForCats = 0x280;
        const std::uint32_t swapped = was_.species == kCatSpecies ? kPetParts & ~kNotForCats : kPetParts;
        const std::uint32_t allowed = propset::number(a_.properties, "allowedparts");
        std::map<std::uint32_t, std::vector<sg::Link>> grown;  // by kind
        for (const auto& p : own_) {
            for (std::uint32_t kinds = p.parts; p.age == age_ && p.gender == was_.gender && kinds != 0; kinds &= kinds - 1) {
                grown[kinds & (~kinds + 1)].push_back(p.key);
            }
        }
        if (grown.empty()) {
            return std::nullopt;
        }
        AgeData d = a_;
        d.properties["age"] = std::to_string(age_);
        d.properties["stretch"] = "1";
        standOnOwnSkeleton(d);
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t category = 1u << i;
            for (std::uint32_t kinds = category != kSkinCategory ? kPetParts : 0; kinds != 0; kinds &= kinds - 1) {
                const std::uint32_t kind = kinds & (~kinds + 1);
                if ((kind & allowed) == 0) {
                    d.lists.erase(listKey(category, kind));
                } else if (const auto it = grown.find(kind); it != grown.end() && (kind & swapped) != 0) {
                    d.lists[listKey(category, kind)] = it->second;
                }
            }
        }
        return d;
    }

    void copyList(std::uint32_t key) {
        if (const auto it = a_.lists.find(key); it != a_.lists.end() && !it->second.empty()) {
            n_.lists[key] = it->second;
        }
    }

    // Everything but the hairs. The bare skin outfit comes along only when the catalog knows the
    // Sim's skin tone. Otherwise the tone becomes "none" and the default skin outfit is put on.
    void copy() {
        for (const auto& [name, value] : a_.properties) {
            if (!isList(name)) {
                n_.properties[name] = value;
            }
        }
        if (hasSkinTone(catalog_, was_.skin, was_.species, was_.age, was_.gender)) {
            for (const std::uint32_t part : {kBody, kBottom, kTop, kHair, kFace, kGlasses}) {
                copyList(listKey(kSkinCategory, part));
            }
        } else {
            n_.properties["skincolor"] = kNoSkinTone;
            defaultOutfits(n_);
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t category = 1u << i;
            if (category == kSkinCategory || category == kPlantCategory) {
                continue;
            }
            for (const std::uint32_t part : {kGlasses, kFace, kTop, kBottom, kBody}) {
                copyList(listKey(category, part));
            }
        }
        for (const std::uint32_t part : {kBody, kBottom, kTop, kHair}) {
            copyList(listKey(kPlantCategory, part));
        }
    }

    // Faces of exactly the new age and gender among the Sim's own parts, worn in every outfit.
    // False when there are none for a young adult, whose parts are made before this.
    bool faces() {
        const std::uint32_t gender = propset::number(n_.properties, "gender");
        std::vector<sg::Link> found;
        for (const auto& p : own_) {
            if (p.age == age_ && p.gender == gender) {
                found.push_back(p.key);
            }
        }
        if (found.empty()) {
            return age_ != kYoungAdult;
        }
        for (int i = 0; i < kCategories; ++i) {
            n_.lists[listKey(1u << i, kFace)] = found;
        }
        return true;
    }

    // The new data copied back into the Sim's own, as aging ends. The bare skin outfit, glasses and
    // PlantSim lists are replaced outright. Faces, hairs and clothes are replaced only by lists that
    // have something, so an outfit the new data left empty keeps the old one.
    AgeData copyBack() {
        AgeData d = a_;
        for (const char* name : {"skeletonkeyidx", "skeltype", "skelgroup", "skelinst"}) {
            d.properties.erase(name);
        }
        for (const auto& [name, value] : n_.properties) {
            d.properties[name] = value;
        }
        d.skeleton = n_.skeleton;
        const Looks now = looksOf(d);
        const auto has = [&](std::uint32_t key) {
            const auto it = n_.lists.find(key);
            return it != n_.lists.end() && !it->second.empty();
        };
        // A top or bottom put on takes the body off, and a body takes both off.
        const auto replace = [&](std::uint32_t category, std::uint32_t part) {
            const std::uint32_t key = listKey(category, part);
            d.lists.erase(key);
            if (!has(key)) {
                return;
            }
            if (part == kTop || part == kBottom) {
                d.lists.erase(listKey(category, kBody));
            } else if (part == kBody) {
                d.lists.erase(listKey(category, kTop));
                d.lists.erase(listKey(category, kBottom));
            }
            d.lists[key] = n_.lists.at(key);
        };
        if (hasSkinTone(catalog_, now.skin, now.species, now.age, now.gender)) {
            for (const std::uint32_t part : {kBody, kBottom, kTop, kHair, kFace, kGlasses}) {
                replace(kSkinCategory, part);
            }
        } else {
            d.properties["skincolor"] = kNoSkinTone;
            std::erase_if(d.lists, [](const auto& l) { return (l.first >> 16) == kSkinCategory; });
            defaultOutfits(d);
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c == kSkinCategory || c == kPlantCategory) {
                continue;
            }
            replace(c, kGlasses);
            if (has(listKey(c, kFace))) {
                replace(c, kFace);
            }
        }
        for (const std::uint32_t part : {kBody, kBottom, kTop, kHair}) {
            replace(kPlantCategory, part);
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if ((c & kHairCopyCategories) && has(listKey(c, kHair))) {
                d.lists[listKey(c, kHair)] = inHairColour(n_.lists.at(listKey(c, kHair)), c, now);
            }
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c == kSkinCategory || c == kPlantCategory) {
                continue;
            }
            for (const std::uint32_t part : {kTop, kBottom, kBody}) {
                if (has(listKey(c, part))) {
                    replace(c, part);
                }
            }
        }
        return d;
    }

    // The new age's hair for an old hair in an outfit category: of the same family when it has
    // one, loosening the search step by step until one is found.
    std::optional<sg::Link> convert(const sg::Link& hair, std::uint32_t category) {
        const CatalogPart* old = findPart(catalog_, hair);
        if (old == nullptr) {
            return std::nullopt;
        }
        PartFilter q;
        q.parts = kHair;
        q.species = was_.species;
        q.age = age_;
        q.gender = was_.gender;
        if (!none(was_.skin)) {
            q.skinTone = was_.skin;
        }
        const std::string tone = age_ == kElder ? std::string(kGreyHair) : was_.hair;
        if (!none(tone)) {
            q.hairTone = tone;
        }
        q.category = category;
        q.family = old->family;
        if (categoryFlags(category) & 1) {
            q.excludedFlags = 2;
        }
        if (const auto it = converted_.find(hair); it != converted_.end()) {
            if (const auto* cached = findPart(catalog_, it->second); cached != nullptr && fitsFilter(*cached, q)) {
                return it->second;
            }
        }
        const CatalogPart* pick = none(old->family) ? familyless(q) : sameFamily(q);
        if (pick == nullptr) {
            return std::nullopt;
        }
        converted_[hair] = pick->key;
        return pick->key;
    }

    // A hair with no family: one of flag 4, then any, then the bare skin outfit's hair that suits
    // the Sim's fitness best.
    const CatalogPart* familyless(PartFilter q) {
        q.requiredFlags = 4;
        if (const auto* p = first(q)) {
            return p;
        }
        q.requiredFlags.reset();
        if (const auto* p = first(q)) {
            return p;
        }
        if (age_ == kYoungAdult) {
            q.age = kAdult;
        }
        q.category = kSkinCategory;
        const CatalogPart* last = nullptr;
        for (const auto* p : filterParts(catalog_, q, SIZE_MAX)) {
            if (p->fitness == was_.fitness) {
                return p;
            }
            if (p->fitness == 0) {
                last = p;
            }
        }
        return last;
    }

    // A hair of a family: the same family first, then without flags 1 and 8 and any family, then
    // the family in any hair colour, then any hair at all.
    const CatalogPart* sameFamily(PartFilter q) {
        if (const auto* p = first(q)) {
            return p;
        }
        if (age_ == kYoungAdult) {
            q.age = kAdult;
            if (const auto* p = first(q)) {
                return p;
            }
        }
        const auto family = q.family;
        q.excludedFlags = q.excludedFlags.value_or(0) | 9;
        q.family.reset();
        if (const auto* p = first(q)) {
            return p;
        }
        q.family = family;
        q.hairTone.reset();
        if (const auto* p = first(q)) {
            return p;
        }
        q.family.reset();
        return first(q);
    }

    // A baby has no hair of its own but on its bare skin, so it grows up with one drawn from those of the
    // new age, the same in every outfit that takes a hair.
    const CatalogPart* firstHair() {
        PartFilter q;
        q.parts = kHair;
        q.species = was_.species;
        q.age = age_;
        q.gender = was_.gender;
        if (!none(was_.skin)) {
            q.skinTone = was_.skin;
        }
        if (!none(was_.hair)) {
            q.hairTone = was_.hair;
        }
        q.category = kHairCopyCategories;
        q.excludedFlags = 0xB;
        const auto found = filterParts(catalog_, q, SIZE_MAX);
        return found.empty() ? nullptr : found[random_.below(static_cast<std::uint32_t>(found.size()))];
    }

    // Every outfit but the bare skin gets the new age's version of each of its old hairs.
    void hairs() {
        const CatalogPart* drawn = was_.age == kBaby ? firstHair() : nullptr;
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t category = 1u << i;
            if (category == kSkinCategory) {
                continue;
            }
            n_.lists.erase(listKey(category, kHair));
            const auto old = a_.lists.find(listKey(category, kHair));
            if (old == a_.lists.end() || old->second.empty()) {
                if (drawn != nullptr && (category & kHairCopyCategories) != 0) {
                    n_.lists[listKey(category, kHair)] = {drawn->key};
                }
                continue;
            }
            for (const auto& hair : old->second) {
                if (const auto key = convert(hair, category)) {
                    n_.lists[listKey(category, kHair)].push_back(*key);
                }
            }
        }
    }

    // The old clothes go, and two rounds of new ones are drawn: first among parts of flag 4, then
    // among all but those of flags 1 or 8. A part the second round finds replaces the first's.
    void clothes() {
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c == kSkinCategory) {
                continue;
            }
            for (const std::uint32_t part : {kTop, kBody, kBottom}) {
                n_.lists.erase(listKey(c, part));
            }
        }
        fill(4, 0);
        fill(-1, 9);
    }

    // A PlantSim's leaf hair and plant body: kept when they fit the new age, else the catalog's
    // first of the same family.
    void plantParts() {
        const Looks now = looksOf(n_);
        for (const std::uint32_t part : {kHair, kBody}) {
            const std::uint32_t key = listKey(kPlantCategory, part);
            n_.lists.erase(key);
            const auto old = a_.lists.find(key);
            if (old == a_.lists.end()) {
                continue;
            }
            for (const auto& link : old->second) {
                const CatalogPart* p = findPart(catalog_, link);
                if (p == nullptr) {
                    continue;
                }
                if (p->age & age_) {
                    n_.lists[key].push_back(link);
                    continue;
                }
                PartFilter q;
                q.parts = part;
                q.species = now.species;
                q.age = age_;
                q.gender = now.gender;
                if (!none(now.skin)) {
                    q.skinTone = now.skin;
                }
                if (!none(now.hair)) {
                    q.hairTone = now.hair;
                }
                q.category = kPlantCategory;
                q.family = p->family;
                if (const auto* swap = first(q)) {
                    n_.lists[key].push_back(swap->key);
                }
            }
        }
    }

    const AgeData& a_;
    std::uint32_t age_;
    const std::vector<CatalogPart>& own_;
    const Looks was_;
    struct LinkLess {
        bool operator()(const sg::Link& a, const sg::Link& b) const {
            return std::tie(a.type, a.group, a.instance, a.instanceHigh) < std::tie(b.type, b.group, b.instance, b.instanceHigh);
        }
    };
    std::map<sg::Link, sg::Link, LinkLess> converted_;
};

// Lock bits of a Sim's age data ("validparts"): a set bit keeps that look as it is, a clear one has
// it drawn.
constexpr std::uint32_t kLockSkin = 0x01, kLockHairColour = 0x02, kLockHair = 0x04, kLockFace = 0x08, kLockEyes = 0x10,
                        kLockOutfits = 0x20, kLockFitness = 0x40, kLockAge = 0x80, kLockGender = 0x100, kLockSpecies = 0x200,
                        kLockPlant = 0x400, kLockLocks = 0x4000;
constexpr const char* kNoGuid = "00000000-0000-0000-0000-000000000000";
// What the catalog falls back to when it has no skin or hair tone for the Sim.
constexpr const char* kFallbackSkin = "b9a94827-7544-450c-a8f4-6f643ae89a71";
constexpr const char* kFallbackHair = "00000001-0000-0000-0000-000000000000";
// Face overlay kinds the random face draws.
constexpr std::uint32_t kFacialHair = 0, kEyebrows = 1, kEyes = 3, kGlassesOverlay = 5;

// Whether a catalog entry of these flags is kept by a draw for one of `wanted` (any for -1) and none
// of `unwanted`. A draw for neither keeps everything.
bool keptBy(std::uint32_t flags, std::int64_t wanted, std::uint32_t unwanted) {
    if (wanted == 0 && unwanted == 0) {
        return true;
    }
    return (wanted == -1 || (flags & static_cast<std::uint32_t>(wanted))) && !(flags & unwanted);
}

// An age data's lock, 0xFF meaning every bit of the low word, as the game reads it.
std::uint32_t lockOf(const AgeData& d) {
    if (!d.properties.contains("validparts")) {
        return 0xFFFF;
    }
    const std::uint32_t lock = propset::number(d.properties, "validparts");
    return lock == 0xFF ? 0xFFFF : lock;
}

// What an outfit's lock names is put on. Its tops, bottoms and bodies replace the Sim's in each
// outfit it has them for (a top or bottom takes the body off, a body takes both off), its faces
// replace the Sim's in each outfit but the bare skin and the PlantSim's where it has them, and its
// PlantSim lists replace the Sim's outright. The lock bits in `handled` are put on by the caller.
void putOnOutfit(AgeData& data, const AgeData& outfit, std::vector<std::string>& problems, std::uint32_t handled = 0) {
    const std::uint32_t lock = lockOf(outfit) | kLockSpecies | kLockLocks;
    const auto copy = [&](const char* name) {
        if (const auto it = outfit.properties.find(name); it != outfit.properties.end()) {
            data.properties[name] = it->second;
        }
    };
    if (lock & kLockAge) {
        copy("age");
        copy("stretch");
    }
    if (lock & kLockGender) {
        copy("gender");
    }
    if (lock & kLockFitness) {
        copy("fitness");
    }
    if (lock & (kLockSkin | kLockHairColour | kLockHair | kLockEyes) & ~handled) {
        problems.push_back("an outfit's skin, hair or eyes aren't put on yet");
    }
    const auto listOf = [&](std::uint32_t key) -> const std::vector<sg::Link>* {
        const auto it = outfit.lists.find(key);
        return it != outfit.lists.end() && !it->second.empty() ? &it->second : nullptr;
    };
    if (lock & kLockFace) {
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            const auto* faces = listOf(listKey(c, kFace));
            if (faces != nullptr && !(c & (kSkinCategory | kPlantCategory))) {
                data.lists[listKey(c, kFace)] = *faces;
            }
        }
    }
    if (lock & kLockPlant) {
        for (const std::uint32_t part : {kBody, kBottom, kTop, kHair}) {
            data.lists.erase(listKey(kPlantCategory, part));
            if (const auto* list = listOf(listKey(kPlantCategory, part))) {
                data.lists[listKey(kPlantCategory, part)] = *list;
            }
        }
    }
    if (lock & kLockOutfits) {
        for (const std::uint32_t part : {kTop, kBottom, kBody}) {
            for (int i = 0; i < kCategories; ++i) {
                const std::uint32_t c = 1u << i;
                const auto* list = (c & (kSkinCategory | kPlantCategory)) ? nullptr : listOf(listKey(c, part));
                if (list == nullptr) {
                    continue;
                }
                data.lists.erase(listKey(c, kBody));
                if (part == kBody) {
                    data.lists.erase(listKey(c, kTop));
                    data.lists.erase(listKey(c, kBottom));
                }
                data.lists[listKey(c, part)] = *list;
            }
        }
    }
}

class MadeLookDraws : CatalogDraws {
public:
    MadeLookDraws(const NewCharacter& who, const std::vector<AgeData>& outfits, const OutfitCatalog& catalog, OutfitRandom& random,
                  HairFamilies* families)
        : CatalogDraws(catalog, random, who.age == kYoungAdult ? kAdult : who.age), who_(who), outfits_(outfits), families_(families) {}

    MadeLook run() {
        n_.properties["age"] = std::to_string(who_.age);
        n_.properties["gender"] = std::to_string(who_.gender);
        n_.properties["species"] = std::to_string(kHuman);
        n_.properties["fitness"] = "0";
        n_.properties["stretch"] = who_.age == kTeen ? "0.94" : "1";
        for (const char* tone : {"skincolor", "haircolor", "eyecolor"}) {
            n_.properties[tone] = kNoGuid;
        }
        draw(~kLockOutfits, 4, 0);
        // An outfit of exactly the Sim's kind that brings its own face keeps the face from being drawn.
        std::uint32_t lock = ~(kLockHairColour | kLockHair | kLockFace | kLockEyes | kLockOutfits);
        const AgeData* faceOutfit = nullptr;
        for (const auto& outfit : outfits_) {
            if (fits(outfit) && (lockOf(outfit) & kLockFace)) {
                lock |= kLockFace;
                faceOutfit = &outfit;
                break;
            }
        }
        draw(lock, -1, 9);
        if (who_.skin >= 1 && who_.skin <= 4) {
            n_.properties["skincolor"] = "0000000" + std::to_string(who_.skin) + "-0000-0000-0000-000000000000";
        } else {
            draw(~kLockSkin, -1, 9);
        }
        for (const auto& outfit : outfits_) {
            if (fits(outfit)) {
                putOn(outfit);
            }
        }
        spreadHair(n_, families_);
        // The face is the first part of the outfit's face list in its active category.
        if (faceOutfit != nullptr) {
            const auto list = faceOutfit->lists.find(listKey(propset::number(faceOutfit->properties, "activecat"), kFace));
            if (list != faceOutfit->lists.end() && !list->second.empty()) {
                look_.outfitFaceGroup = list->second.front().group;
            } else {
                look_.problems.push_back("the outfit that brings the face has no face in its active outfit");
            }
        }
        defaultOutfits(n_);
        look_.data = std::move(n_);
        return std::move(look_);
    }

    MadeLook again(MadeLook look, const LookDraw& what) {
        n_ = std::move(look.data);
        look_ = std::move(look);
        std::uint32_t lock = ~0u;
        const auto open = [&](bool wanted, std::uint32_t bit) { lock = wanted ? lock & ~bit : lock; };
        open(what.skin, kLockSkin);
        open(what.hairColour, kLockHairColour);
        open(what.hair, kLockHair);
        open(what.clothes, kLockOutfits);
        open(what.face, kLockFace);
        if (what.face) {
            look_.faceFamily.clear();
            look_.faceOverlays.clear();
        }
        draw(lock, what.starting ? 4 : -1, what.starting ? 0 : 9);
        look_.data = std::move(n_);
        return std::move(look_);
    }

private:
    bool fits(const AgeData& outfit) const {
        const Looks o = looksOf(outfit);
        return o.age == who_.age && o.gender == who_.gender && o.species == kHuman;
    }

    // A tone list as the catalog gives it for the Sim, kept by the draw's flags.
    std::vector<const CatalogPart*> tones(const std::vector<CatalogPart>& from, std::int64_t wanted, std::uint32_t unwanted) const {
        std::vector<const CatalogPart*> kept;
        for (const auto& t : from) {
            if ((drawAge_ & t.age) && (who_.gender & t.gender) && (kHuman & t.species) && keptBy(t.flags, wanted, unwanted)) {
                kept.push_back(&t);
            }
        }
        return kept;
    }

    const CatalogPart* pick(const std::vector<const CatalogPart*>& from) {
        return from.empty() ? nullptr : from[random_.below(static_cast<std::uint32_t>(from.size()))];
    }

    // One pass of the game's random fill: everything `lock` leaves clear is drawn, among catalog
    // entries with one of `wanted` flags and none of `unwanted`. The bare skin outfit is put on
    // afresh each pass.
    void draw(std::uint32_t lock, std::int64_t wanted, std::uint32_t unwanted) {
        if (!(lock & kLockSkin)) {
            const auto* t = pick(tones(catalog_.skinTones, wanted, unwanted));
            n_.properties["skincolor"] = t != nullptr ? t->family : std::string(kFallbackSkin);
        }
        if (!(lock & kLockHairColour)) {
            const auto* t = pick(tones(catalog_.hairTones, wanted, unwanted));
            n_.properties["haircolor"] = t != nullptr ? t->family : std::string(kFallbackHair);
        }
        defaultOutfits(n_);
        if (!(lock & kLockHair)) {
            hair(wanted, unwanted);
        }
        if (!(lock & kLockFace)) {
            face(wanted, unwanted);
        }
        if (!(lock & kLockOutfits)) {
            fill(wanted, unwanted);
        }
    }

    // One everyday hair, worn in every outfit but the skin and the PlantSim's. Where an outfit keeps
    // hairs of flag 2 out, that hair's family member without the flag is worn there instead.
    void hair(std::int64_t wanted, std::uint32_t unwanted) {
        const auto* p = pick(candidates(kHair, 1, wanted, unwanted));
        if (p == nullptr) {
            return;
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c & (kSkinCategory | kPlantCategory)) {
                continue;
            }
            n_.lists.erase(listKey(c, kHair));
            sg::Link key = p->key;
            if ((p->flags & 2) && (categoryFlags(c) & 1)) {
                for (const auto* other : candidates(kHair, c, 0, 0)) {
                    if (other->family == p->family && !(other->flags & 2)) {
                        key = other->key;
                        break;
                    }
                }
            }
            n_.lists[listKey(c, kHair)].push_back(key);
        }
    }

    // The face overlays and the face template, drawn among those that fit the Sim's skin and hair.
    void face(std::int64_t wanted, std::uint32_t unwanted) {
        const Looks now = looksOf(n_);
        const std::string skin = catalogGuid(now.skin), hairTone = catalogGuid(now.hair);
        const auto toneFits = [](const std::string& own, const std::string& asked) { return noTone(own) || noTone(asked) || own == asked; };
        std::map<std::uint32_t, std::vector<const CatalogPart*>> kinds;
        for (const auto& o : catalog_.faceOverlays) {
            if ((drawAge_ & o.age) && (who_.gender & o.gender) && (kHuman & o.species) && toneFits(o.skinTone, skin) &&
                toneFits(o.hairTone, hairTone) && (o.category == 0 || (o.category & 1)) && keptBy(o.flags, wanted, unwanted)) {
                kinds[o.subtype].push_back(&o);
            }
        }
        if (const auto* brows = pick(kinds[kEyebrows])) {
            look_.faceOverlays.push_back(brows->key);
        }
        if (const auto* eyes = pick(kinds[kEyes])) {
            n_.properties["eyecolor"] = eyes->family;
            look_.faceOverlays.push_back(eyes->key);
        }
        if (who_.gender == 2 && drawAge_ != 1 && drawAge_ != 2 && !kinds[kFacialHair].empty() && random_.below(100) > 25) {
            look_.faceOverlays.push_back(pick(kinds[kFacialHair])->key);
        }
        if (!kinds[kGlassesOverlay].empty() && random_.below(100) > 90) {
            look_.faceOverlays.push_back(pick(kinds[kGlassesOverlay])->key);
        }
        std::vector<const CatalogPart*> templates;
        for (const auto& t : catalog_.faceTemplates) {
            if ((drawAge_ & t.age) && (who_.gender & t.gender) && (kHuman & t.species) && keptBy(t.flags, wanted, unwanted)) {
                templates.push_back(&t);
            }
        }
        if (const auto* t = pick(templates)) {
            look_.faceFamily = t->family;
        }
    }

    // Beyond what putOnOutfit does: its skin tone with its bare skin outfit, its hair colour, its eye
    // colour with its glasses in every outfit (bit 0x8000 too), and its hairs in the outfits that take
    // a copied hair, in the Sim's hair colour. A skin tone the catalog lacks becomes tone 2.
    void putOn(const AgeData& outfit) {
        constexpr std::uint32_t kLockEyesToo = 0x8000, kNoCopy = kSkinCategory | kPlantCategory;
        const std::uint32_t lock = lockOf(outfit);
        putOnOutfit(n_, outfit, look_.problems, kLockSkin | kLockHairColour | kLockHair | kLockEyes);
        if (lock & kLockSkin) {
            const auto tone = outfit.properties.find("skincolor");
            if (tone != outfit.properties.end() && hasSkinTone(catalog_, tone->second, kHuman, who_.age, who_.gender)) {
                n_.properties["skincolor"] = tone->second;
                for (const std::uint32_t part : {kBody, kBottom, kTop, kHair, kFace, kGlasses}) {
                    const auto it = outfit.lists.find(listKey(kSkinCategory, part));
                    if (it != outfit.lists.end() && !it->second.empty()) {
                        n_.lists[listKey(kSkinCategory, part)] = it->second;
                    } else {
                        n_.lists.erase(listKey(kSkinCategory, part));
                    }
                }
            } else {
                n_.properties["skincolor"] = kNoSkinTone;
                defaultOutfits(n_);
            }
        }
        const auto copy = [&](const char* name) {
            if (const auto it = outfit.properties.find(name); it != outfit.properties.end()) {
                n_.properties[name] = it->second;
            }
        };
        const auto listOf = [&](std::uint32_t key) -> const std::vector<sg::Link>* {
            const auto it = outfit.lists.find(key);
            return it != outfit.lists.end() && !it->second.empty() ? &it->second : nullptr;
        };
        if (lock & kLockHairColour) {
            copy("haircolor");
        }
        if (lock & (kLockEyes | kLockEyesToo)) {
            copy("eyecolor");
        }
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c & kNoCopy) {
                continue;
            }
            if (lock & kLockEyes) {
                n_.lists.erase(listKey(c, kGlasses));
                if (const auto* glasses = listOf(listKey(c, kGlasses))) {
                    n_.lists[listKey(c, kGlasses)] = *glasses;
                }
            }
        }
        if (lock & kLockHair) {
            const Looks now = looksOf(n_);
            for (int i = 0; i < kCategories; ++i) {
                const std::uint32_t c = 1u << i;
                if (const auto* hairs = (c & kHairCopyCategories) ? listOf(listKey(c, kHair)) : nullptr) {
                    n_.lists[listKey(c, kHair)] = inHairColour(*hairs, c, now);
                }
            }
        }
    }

    const NewCharacter& who_;
    const std::vector<AgeData>& outfits_;
    HairFamilies* families_;
    MadeLook look_;
};

class OutfitHair : CatalogDraws {
public:
    explicit OutfitHair(const OutfitCatalog& catalog) : CatalogDraws(catalog, unused_, 0) {}

    void putOn(AgeData& data, const AgeData& outfit) {
        const std::uint32_t lock = lockOf(outfit);
        if (lock & kLockHairColour) {
            if (const auto tone = outfit.properties.find("haircolor"); tone != outfit.properties.end()) {
                data.properties["haircolor"] = tone->second;
            }
        }
        if ((lock & kLockHair) == 0) {
            return;
        }
        const Looks now = looksOf(data);
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            const auto hairs = outfit.lists.find(listKey(c, kHair));
            if ((c & kHairCopyCategories) && hairs != outfit.lists.end() && !hairs->second.empty()) {
                data.lists[listKey(c, kHair)] = inHairColour(hairs->second, c, now);
            }
        }
    }

private:
    OutfitRandom unused_{0};  // nothing is drawn
};

} // namespace

bool isYoungPet(std::uint32_t age) {
    return age == kToddler || age == kChild || age == kTeen || age == kBaby;
}

std::string skeletonOf(std::uint32_t age, std::uint32_t species) {
    constexpr std::uint32_t kLargeDog = 2, kSmallDog = 4, kCat = 8;
    switch (species) {
    case kLargeDog: return isYoungPet(age) ? "wuskel" : "duskel";
    case kSmallDog: return isYoungPet(age) ? "wuskel" : "luskel";
    case kCat:      return isYoungPet(age) ? "kuskel" : "fuskel";
    default:        break;
    }
    return age == kToddler ? "puskel" : age == kChild ? "cuskel" : age == kBaby ? "buskel" : "auskel";
}

AgeData readAgeData(const std::map<std::string, std::string>& file, const std::vector<sg::Link>& references) {
    AgeData data;
    for (const auto& [name, value] : file) {
        if (!isList(name)) {
            data.properties[name] = value;
        }
    }
    const bool newer = file.contains("listcntStd");
    const std::string count = newer ? "listcntStd" : "listcnt", key = newer ? "lks" : "lk", size = newer ? "lss" : "ls",
                      entry = newer ? "les" : "le";
    // A broken file could claim billions of lists or entries. Each is a property of its own, so all
    // the lists together can't hold more entries than the file has properties.
    std::uint32_t budget = static_cast<std::uint32_t>(std::min<std::size_t>(file.size(), UINT32_MAX));
    const std::uint32_t lists = std::min(propset::number(file, count), budget);
    for (std::uint32_t i = 0; i < lists; ++i) {
        const std::uint32_t k = propset::number(file, key + std::to_string(i));
        const std::uint32_t entries = std::min(propset::number(file, size + std::to_string(i)), budget);
        budget -= entries;
        auto& list = data.lists[k];
        for (std::uint32_t j = 0; j < entries; ++j) {
            const std::uint32_t index = propset::number(file, entry + std::to_string(i) + "_" + std::to_string(j));
            if (index < references.size()) {
                list.push_back(references[index]);
            }
        }
    }
    if (const std::uint32_t s = propset::number(file, "skeletonkeyidx"); file.contains("skeletonkeyidx") && s < references.size()) {
        data.skeleton = references[s];
    }
    return data;
}

AgeData workingCopy(AgeData data) {
    const auto filled = [&](std::uint32_t key) {
        const auto it = data.lists.find(key);
        return it != data.lists.end() && !it->second.empty();
    };
    for (auto it = data.lists.begin(); it != data.lists.end();) {
        const std::uint32_t category = it->first & 0xFFFF0000u;
        if ((it->first & 0xFFFF) == kBody && (filled(category | kTop) || filled(category | kBottom))) {
            it = data.lists.erase(it);
        } else {
            ++it;
        }
    }
    return data;
}

namespace {

std::vector<CatalogPart> partsOf(content::ResourceIndex& file) {
    constexpr std::uint32_t kPartProperties = 0xEBCF3E27;
    std::vector<CatalogPart> parts;
    for (const auto& r : file.resources()) {
        const auto& k = r.entry.key;
        if (k.type == kPartProperties) {
            parts.push_back(catalogPart({k.type, k.group, k.instance, k.instanceHigh}, propset::parse(file.read(r))));
        }
    }
    return parts;
}

} // namespace

std::vector<CatalogPart> characterParts(const std::filesystem::path& characterFile) {
    content::ResourceIndex file;
    file.addPackage(characterFile);
    return partsOf(file);
}

std::vector<CatalogPart> characterParts(std::span<const std::uint8_t> characterFile) {
    content::ResourceIndex file;
    file.addPackage("character", characterFile, 0xFFFFFFFF);
    return partsOf(file);
}

std::uint32_t OutfitRandom::below(std::uint32_t n) {
    if (n == 0) {
        return 0;
    }
    const std::uint64_t p = static_cast<std::uint64_t>(state_) * 0x41C64E6Du + 0x3039u;
    state_ = static_cast<std::uint32_t>(p);
    const auto draw = static_cast<std::uint32_t>(p >> 16);
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(draw) * n) >> 32);
}

std::optional<AgeData> ageUp(const AgeData& old, std::uint32_t age, const std::vector<CatalogPart>& ownParts,
                             const OutfitCatalog& catalog, OutfitRandom& random) {
    return AgeUp(old, age, ownParts, catalog, random).run();
}

namespace {

class SkinOutfits : CatalogDraws {
public:
    SkinOutfits(const OutfitCatalog& catalog, OutfitRandom& random) : CatalogDraws(catalog, random, 0) {}
    void put(AgeData& data) { defaultOutfits(data); }
};

// The outfit check before a neighbor's Sim is made (see checkNeighborOutfits).
class NeighborOutfitCheck : CatalogDraws {
public:
    NeighborOutfitCheck(const OutfitCatalog& catalog, OutfitRandom& random, std::uint32_t age, HairFamilies* families, const FilesFound& filesFound)
        : CatalogDraws(catalog, random, age), families_(families), filesFound_(filesFound) {}

    void run(AgeData& d, const AgeData* maternity) {
        constexpr std::uint32_t kEveryday = 0x01, kMaternity = 0x100, kUnchecked = 0xC80;
        constexpr std::uint32_t kEmptied = 0x02 | 0x04;
        knownHairColour(d);
        bool changed = false;
        for (int i = 0; i < kCategories; ++i) {
            const std::uint32_t c = 1u << i;
            if (c & kUnchecked) {
                continue;
            }
            if (c & kEmptied) {
                std::erase_if(d.lists, [c](const auto& list) { return list.first >> 16 == c; });
                continue;
            }
            if (c == kEveryday) {
                if (refit(d, kHair, c)) {
                    spreadHair(d, d.lists[listKey(c, kHair)].front(), families_);
                    changed = true;
                }
            } else if (!has(d, c, kHair)) {
                copy(d, c, kHair);
                changed = true;
            }
            // A face copied in doesn't count as a change.
            if (c != kEveryday && !has(d, c, kFace)) {
                copy(d, c, kFace);
            }
            if (has(d, c, kTop) && has(d, c, kBottom)) {
                const bool top = refit(d, kTop, c);
                const bool bottom = refit(d, kBottom, c);
                changed = changed || top || bottom;
            } else if (refit(d, kBody, c)) {
                changed = true;
            }
            if (c == kMaternity && maternity != nullptr) {
                const auto body = maternity->lists.find(listKey(c, kBody));
                if (body != maternity->lists.end()) {
                    d.lists[listKey(c, kBody)] = body->second;
                } else {
                    d.lists.erase(listKey(c, kBody));
                }
                changed = true;
            }
        }
        if (changed) {
            defaultOutfits(d);
        }
    }

private:
    static bool has(const AgeData& d, std::uint32_t category, std::uint32_t part) {
        const auto list = d.lists.find(listKey(category, part));
        return list != d.lists.end() && !list->second.empty();
    }

    // The everyday outfit's list for `part` copied into outfit `category`, in place of its own.
    static void copy(AgeData& d, std::uint32_t category, std::uint32_t part) {
        const auto from = d.lists.find(listKey(1, part));
        if (from != d.lists.end() && !from->second.empty()) {
            d.lists[listKey(category, part)] = from->second;
        } else {
            d.lists.erase(listKey(category, part));
        }
    }

    void knownHairColour(AgeData& d) const {
        const std::string colour = catalogGuid(looksOf(d).hair);
        for (const auto& t : catalog_.hairTones) {
            if (catalogGuid(t.family) == colour) {
                return;
            }
        }
        d.properties["haircolor"] = drawAge_ == kElder ? kGreyHair : "00000001-0000-0000-0000-000000000000";
    }

    // Whether the outfit's list for `part` had to be drawn anew: true when a piece listed there or one of
    // its files is missing or it doesn't fit, and one was drawn in its place. With nothing to draw the
    // list is kept.
    bool refit(AgeData& d, std::uint32_t part, std::uint32_t category) {
        constexpr std::uint32_t kLeftOut = 0x01 | 0x08;
        const Looks now = looksOf(d);
        if (const auto list = d.lists.find(listKey(category, part)); list != d.lists.end() && !list->second.empty()) {
            const bool fits = std::all_of(list->second.begin(), list->second.end(), [&](const scenegraph::Link& key) {
                const CatalogPart* p = findPart(catalog_, key);
                return p != nullptr && (p->age & now.age) && (p->gender & now.gender) && (p->category == 0 || (p->category & category)) &&
                       (p->parts & part);
            });
            if (fits && (!filesFound_ || filesFound_(list->second))) {
                return false;
            }
        }
        PartQuery q;
        q.age = now.age;
        q.gender = now.gender;
        q.species = now.species;
        q.part = part;
        q.category = category;
        if (!noTone(catalogGuid(now.skin))) {
            q.skinTone = now.skin;
        }
        if (!noTone(catalogGuid(now.hair))) {
            q.hairTone = now.hair;
        }
        std::vector<const CatalogPart*> found = findParts(catalog_, q);
        std::erase_if(found, [](const CatalogPart* p) { return (p->flags & kLeftOut) != 0; });
        if (found.empty()) {
            return false;
        }
        d.lists[listKey(category, part)] = {found[random_.below(static_cast<std::uint32_t>(found.size()))]->key};
        return true;
    }

    HairFamilies* families_;
    const FilesFound& filesFound_;
};

} // namespace

void defaultSkinOutfits(AgeData& data, const OutfitCatalog& catalog) {
    constexpr std::uint32_t kPetSpecies = 0xE;  // the species flags of cats, dogs and small dogs
    if ((propset::number(data.properties, "species") & kPetSpecies) != 0) {
        return;
    }
    OutfitRandom unused(0);  // the skin outfit draws nothing at random
    SkinOutfits(catalog, unused).put(data);
}

void checkNeighborOutfits(AgeData& data, const OutfitCatalog& catalog, OutfitRandom& random, const AgeData* maternity,
                          HairFamilies* families, const FilesFound& filesFound) {
    const std::uint32_t age = propset::number(data.properties, "age");
    NeighborOutfitCheck(catalog, random, age, families, filesFound).run(data, maternity);
}

MadeLook makeLook(const NewCharacter& who, const std::vector<AgeData>& outfits, const OutfitCatalog& catalog, OutfitRandom& random,
                  HairFamilies* families) {
    return MadeLookDraws(who, outfits, catalog, random, families).run();
}

void redrawLook(MadeLook& look, const LookDraw& what, const OutfitCatalog& catalog, OutfitRandom& random) {
    const Looks now = looksOf(look.data);
    const NewCharacter who{now.age, now.gender, 0};
    const std::vector<AgeData> noOutfits;
    look = MadeLookDraws(who, noOutfits, catalog, random, nullptr).again(std::move(look), what);
}

const AgeData* pickOutfit(const std::vector<AgeData>& outfits, std::uint32_t age, std::uint32_t gender, std::uint32_t simGuid) {
    std::vector<const AgeData*> fitting;
    for (const auto& outfit : outfits) {
        const std::uint32_t a = propset::number(outfit.properties, "age"), g = propset::number(outfit.properties, "gender");
        if ((a == 0 || (a & age)) && (g == 0 || (g & gender))) {
            fitting.push_back(&outfit);
        }
    }
    if (fitting.size() <= 1) {
        return fitting.empty() ? nullptr : fitting.front();
    }
    OutfitRandom draw(simGuid);
    return fitting[draw.below(static_cast<std::uint32_t>(fitting.size()))];
}

std::vector<std::string> putOn(AgeData& data, const AgeData& outfit) {
    std::vector<std::string> problems;
    putOnOutfit(data, outfit, problems);
    return problems;
}

std::vector<std::string> putOn(AgeData& data, const AgeData& outfit, const OutfitCatalog& catalog) {
    std::vector<std::string> problems;
    putOnOutfit(data, outfit, problems, kLockHairColour | kLockHair);
    OutfitHair(catalog).putOn(data, outfit);
    return problems;
}

bool wearPiece(std::map<std::uint32_t, std::vector<sg::Link>>& lists, const sg::Link& piece, std::uint32_t category, std::uint32_t part,
               std::uint32_t age, std::uint32_t gender, const std::vector<const CatalogPart*>& binned) {
    if (part != kTop && part != kBottom && part != kBody) {
        return false;
    }
    const auto before = lists;
    if (part == kBody) {
        lists.erase(listKey(category, kTop));
        lists.erase(listKey(category, kBottom));
    } else {
        lists.erase(listKey(category, kBody));
        const std::uint32_t other = part == kTop ? kBottom : kTop;
        const auto worn = lists.find(listKey(category, other));
        if (worn == lists.end() || worn->second.empty()) {
            if (const auto* found = firstClothing(binned, age, gender, other, category)) {
                lists[listKey(category, other)] = {found->key};
            }
        }
    }
    lists[listKey(category, part)] = {piece};
    return lists != before;
}

namespace {

constexpr std::uint32_t kPlannedParts[] = {kHair, kFace, kTop, kBody, kBottom, kGlasses};

// A GUID of none, as the catalog leaves an unset tone.
bool noGuid(const std::string& guid) {
    return std::all_of(guid.begin(), guid.end(), [](char c) { return c == '0' || c == '-'; });
}

} // namespace

OutfitRack outfitRack(const OutfitCatalog& catalog, const std::vector<sg::Link>& wardrobe, const AgeData& sim, std::uint32_t category) {
    const Looks looks = looksOf(sim);
    const std::string skin = catalogGuid(looks.skin), hair = catalogGuid(looks.hair);
    OutfitRack rack;
    for (const auto& key : wardrobe) {
        const CatalogPart* part = findPart(catalog, key);
        if (part == nullptr || (part->age & looks.age) == 0 || (part->gender & looks.gender) == 0 || (part->species & looks.species) == 0) {
            continue;
        }
        if (part->category != 0 && (part->category & category) == 0) {
            continue;
        }
        if ((!noGuid(part->skinTone) && part->skinTone != skin) || (!noGuid(part->hairTone) && part->hairTone != hair)) {
            continue;
        }
        if (part->parts & kTop) {
            rack.tops.push_back(key);
        } else if (part->parts & kBottom) {
            rack.bottoms.push_back(key);
        } else if (part->parts & kBody) {
            rack.bodies.push_back(key);
        }
    }
    return rack;
}

std::uint32_t wardrobeOutfitCount(const OutfitCatalog& catalog, const std::vector<sg::Link>& wardrobe, std::uint32_t age,
                                  std::uint32_t gender, std::uint32_t category) {
    const bool custom = content::customContentAllowed();
    std::uint32_t tops = 0, bottoms = 0, bodies = 0;
    for (const auto& key : wardrobe) {
        const CatalogPart* part = findPart(catalog, key);
        if (part == nullptr || (part->age & age) == 0 || (part->gender & gender) == 0 || (part->species & kHuman) == 0 || (!custom && markedProduct(*part) == 0)) {
            continue;
        }
        if (part->category != 0 && (part->category & category) == 0) {
            continue;
        }
        if (part->parts & kTop) {
            ++tops;
        } else if (part->parts & kBottom) {
            ++bottoms;
        } else if (part->parts & kBody) {
            ++bodies;
        }
    }
    return tops * bottoms + bodies;
}

bool cartMakesOutfits(const OutfitCatalog& catalog, const std::vector<sg::Link>& wardrobe, const std::vector<sg::Link>& cart,
                      std::uint32_t category) {
    struct Worn {
        std::uint32_t ages = 0, genders = 0;
    };
    std::vector<Worn> tops, bottoms, newTops, newBottoms;
    const auto add = [&](const std::vector<sg::Link>& pieces, bool isNew) {
        for (const auto& key : pieces) {
            const CatalogPart* part = findPart(catalog, key);
            if (part == nullptr || (part->parts & (kTop | kBottom)) == 0 || (part->species & kHuman) == 0 ||
                (part->category != 0 && (part->category & category) == 0)) {
                continue;
            }
            const bool top = (part->parts & kTop) != 0;
            const Worn worn{part->age, part->gender};
            (top ? tops : bottoms).push_back(worn);
            if (isNew) {
                (top ? newTops : newBottoms).push_back(worn);
            }
        }
    };
    add(wardrobe, false);
    add(cart, true);
    const auto allMatch = [](const std::vector<Worn>& pieces, const std::vector<Worn>& others) {
        return std::ranges::all_of(pieces, [&](const Worn& piece) {
            return std::ranges::any_of(others, [&](const Worn& other) {
                return (piece.ages & other.ages) != 0 && (piece.genders & other.genders) != 0;
            });
        });
    };
    return allMatch(newTops, bottoms) && allMatch(newBottoms, tops);
}

std::map<std::uint32_t, std::vector<sg::Link>> wornOutfit(const AgeData& sim, std::uint32_t category) {
    std::map<std::uint32_t, std::vector<sg::Link>> worn;
    for (const std::uint32_t part : kPlannedParts) {
        if (const auto it = sim.lists.find(listKey(category, part)); it != sim.lists.end() && !it->second.empty()) {
            worn[part] = it->second;
        }
    }
    return worn;
}

std::map<std::uint32_t, std::vector<sg::Link>> plannedOutfit(const AgeData& sim, std::uint32_t category, const OutfitPick& pick) {
    auto planned = wornOutfit(sim, category);
    for (const std::uint32_t part : {kTop, kBottom, kBody}) {
        planned.erase(part);
    }
    if (pick.body) {
        planned[kBody] = {*pick.body};
    } else {
        if (pick.top) {
            planned[kTop] = {*pick.top};
        }
        if (pick.bottom) {
            planned[kBottom] = {*pick.bottom};
        }
    }
    return planned;
}

bool wearPlannedOutfit(AgeData& sim, std::uint32_t category, const std::map<std::uint32_t, std::vector<sg::Link>>& planned) {
    bool changed = false;
    for (const std::uint32_t part : kPlannedParts) {
        const auto own = sim.lists.find(listKey(category, part));
        const bool has = own != sim.lists.end() && !own->second.empty();
        const auto plan = planned.find(part);
        const bool plans = plan != planned.end() && !plan->second.empty();
        if (has != plans) {
            changed = true;
        } else if (has) {
            for (const auto& key : own->second) {
                // A find for the key itself doesn't build with Clang on Microsoft's newest library.
                if (std::ranges::none_of(plan->second, [&](const sg::Link& k) { return k == key; })) {
                    changed = true;
                }
            }
        }
    }
    if (!changed) {
        return false;
    }
    for (const std::uint32_t part : kPlannedParts) {
        const auto plan = planned.find(part);
        if (plan != planned.end() && !plan->second.empty()) {
            sim.lists[listKey(category, part)] = plan->second;
        } else {
            sim.lists.erase(listKey(category, part));
        }
    }
    return true;
}

bool wearBoughtClothes(std::map<std::uint32_t, std::vector<sg::Link>>& lists, std::uint32_t category, const std::vector<sg::Link>& pieces,
                       const OutfitCatalog& catalog) {
    const auto before = lists;
    for (const auto& piece : pieces) {
        const CatalogPart* found = findPart(catalog, piece);
        if (found == nullptr || !std::has_single_bit(found->parts)) {
            continue;
        }
        if (found->parts == kBody) {
            lists.erase(listKey(category, kTop));
            lists.erase(listKey(category, kBottom));
        } else if (found->parts == kTop || found->parts == kBottom) {
            lists.erase(listKey(category, kBody));
        }
        lists[listKey(category, found->parts)] = {piece};
    }
    return lists != before;
}

} // namespace ts2::scene
