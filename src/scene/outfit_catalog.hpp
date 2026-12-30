#pragma once

#include "content/install.hpp"
#include "formats/scenegraph.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

class OutfitRandom;

// An outfit part (a part property set) with the fields the skin catalog matches on. Tones are GUIDs
// as lowercase hex digits only, all zeros for none.
struct CatalogPart {
    scenegraph::Link key;
    std::uint32_t age = 0, gender = 0, species = 1, parts = 0, flags = 0, category = 0, fitness = 0;
    std::uint32_t subtype = 0, layer = 0;  // a face overlay's kind (1 eyebrows, 3 eyes...) and drawing order
    std::uint32_t bin = 0;  // a face overlay's place within its kind, such as eyeliner (6) or eye shadow (7)
    // A face overlay's "priority": a worn overlay of its bin gives way to it only when its own is no
    // higher. 0 when the part has none.
    std::uint32_t priority = 0;
    // The product the game files the part under (1 the base game, then each pack's number plus one),
    // which orders Create-A-Sim's lists newest first. 0xFFFF when not known.
    std::uint32_t product = 0xFFFF;
    std::string skinTone, hairTone, family;
    // The tone its eyebrows and facial hair take, empty for its own.
    std::string proxy;
    std::string creator;  // empty or all zeros for the game's own parts
    std::string name;
    bool downloaded = false;
    // The Downloads package it came from, as a place in OutfitCatalog::downloads counted from 1. 0 for the
    // game's own parts and those that only replace one of them.
    std::uint32_t download = 0;
};

bool madeByPlayer(std::string_view creator);

std::uint32_t markedProduct(const CatalogPart& part);

// One age band of a face slider (face modifier). The records of one family are one slider.
struct FaceSlider {
    scenegraph::Link key;
    std::string name, family;
    std::uint32_t age = 0, gender = 0, species = 1;
    std::uint32_t part = 0;  // "groupindex": 0 face, 1 brow, 2 eyes, 3 nose, 4 mouth, 5 chin
    // The value's range, and how far a value of 1 moves the face on each side of 0.
    float negativeLimit = -1.5f, positiveLimit = 1.5f, negativeScale = 1.0f, positiveScale = 1.0f;
    std::array<std::uint32_t, 2> images{};
    int validRange = 3;
    std::uint32_t parts = 0;
    // The age and gender flags of the face its offsets were made from, 0 for the Sim's own.
    std::uint32_t compareAge = 0, compareGender = 0;
};

// One copy of a part property set: the product number of the package that holds it, and its own
// "product" field when it has one.
struct PartCopy {
    std::uint32_t packageProduct = 0xFFFF;
    std::optional<std::uint32_t> field;
};

// The product the game gives a part from all its copies: the field of the copy from the newest
// package that has one, else the oldest package's own number.
std::uint32_t partProduct(const std::vector<PartCopy>& copies);

// The skin catalog's outfit parts, skin and hair tones, face overlays (mesh overlays, then texture
// overlays), face templates (face archetypes) and face sliders, one per key, in the order the game lists them: by
// type, group, high instance, then instance. A key in several packages keeps the copy of the last
// one read. A tone's, overlay's or template's own GUID is its family.
struct OutfitCatalog {
    std::vector<CatalogPart> parts, skinTones, hairTones, faceOverlays, faceTemplates;
    std::vector<FaceSlider> faceSliders;
    std::vector<std::filesystem::path> downloads;
};

// A part property set's outfit categories as the game reads them. Outerwear (0x1000) came later, so
// everyday hairs of version 4 or older, and everyday faces for one gender of version 5 or older,
// are worn with outerwear too.
std::uint32_t partCategories(const std::map<std::string, std::string>& properties);

// A part's or face slider's age flags as the game reads them. Young adults (0x40) came with version
// 2, so a version 1 part that fits both teens and adults fits them too, and any other version 1
// part fits none, whatever its higher bits say.
std::uint32_t partAges(const std::map<std::string, std::string>& properties);

// An adult man's bare lower half that goes with a bare top of this fitness (0 normal, 1 fit, 2 heavy)
// in place of `bottom`. Other parts come back as they are.
// BUGFIX: the game's catalog lists the heavy ones as fit. A fit man of medium skin then gets a heavy
// lower half and a heavy man a normal one, which shows as a seam at the waist.
scenegraph::Link matchingBareBottom(const scenegraph::Link& bottom, std::uint32_t fitness);

// Reads a part property set's fields as the catalog keeps them.
CatalogPart catalogPart(const scenegraph::Link& key, const std::map<std::string, std::string>& properties);

// Adds a part made during play, or puts it in the place of the one with its key.
void addPart(OutfitCatalog& catalog, CatalogPart part);

// Takes out everything that came from this package of Downloads, except face sliders, and returns it.
std::vector<CatalogPart> dropDownload(OutfitCatalog& catalog, const std::filesystem::path& package);

// The catalog's part or face overlay with this key, or null.
const CatalogPart* findPart(const OutfitCatalog& catalog, const scenegraph::Link& key);

// The game's other catalog query, which tests only the fields it is given. Species, age and gender
// need a bit in common. A part or query with no category fits any category. A part needs every
// required flag and none of the excluded ones, and exactly the family given (all zeros for none).
// A tone fits when either side has none.
struct PartFilter {
    std::uint32_t parts = 0;
    std::optional<std::uint32_t> species, age, gender, category, requiredFlags, excludedFlags;
    std::optional<std::string> family, skinTone, hairTone;
};

bool fitsFilter(const CatalogPart& part, const PartFilter& filter);

// The first `most` parts the filter fits, for each bit of its parts lowest first, in key order.
std::vector<const CatalogPart*> filterParts(const OutfitCatalog& catalog, const PartFilter& filter, std::size_t most);

// Whether the catalog has the skin tone `tone` (its family) for a Sim of this species, age and gender.
bool hasSkinTone(const OutfitCatalog& catalog, const std::string& tone, std::uint32_t species, std::uint32_t age, std::uint32_t gender);

std::string dashedGuid(const std::string& guid);

std::string hairToneProxy(const std::vector<CatalogPart>& hairTones, const std::string& tone);

// For grey an adult gets a random tone.
std::string adultHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, std::uint32_t gender, OutfitRandom& random);

std::string facialHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, std::uint32_t age);

// Always grey for an elder. A hidden tone counts as missing, so a Sim with dyed hair has the eyebrows of the
// first tone listed.
std::string savedFaceHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, const std::string& own, std::uint32_t age,
                              std::uint32_t gender);

bool isCustomHair(const std::vector<CatalogPart>& hairTones, const std::string& hairTone, std::uint32_t age);
bool isDyedHair(const std::string& hairTone);

// The family of the first eyebrows in catalog order, not hidden, that a human of `age` and `gender`
// can wear with facial hair tone `tone`. Empty when there are none.
std::string firstEyebrows(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& tone);

std::vector<std::filesystem::path> skinCatalogPackages(const std::vector<content::Product>& products);

// The product number of each of those packages, in the same order: 1 for the base game, then each
// pack's number in the game's list plus one.
std::vector<std::uint32_t> skinCatalogProducts(const std::vector<content::Product>& products);

// Reads the catalog from those packages. With their product numbers, each part also gets its
// product, else it is left at 0xFFFF. It can run on any thread. Setting `stop` ends it early.
OutfitCatalog readOutfitCatalog(const std::vector<std::filesystem::path>& packages,
                                const std::vector<std::uint32_t>& packageProducts = {}, const std::atomic<bool>* stop = nullptr);

// What the game asks the catalog for. Age, gender and species are flags, and a part needs a bit in
// common with each (species 0 asks for any). A part with no category fits every category, and so
// does a query with category 0. A tone given asks for parts of that tone or of none.
struct PartQuery {
    std::uint32_t age = 0, gender = 0, species = 0, part = 0, category = 0;
    std::optional<std::string> skinTone, hairTone;
};

// The parts a query matches, as the game lists them: for each bit of `part`, lowest first, every
// matching part with that bit in key order. A part with two of the bits is listed twice.
std::vector<const CatalogPart*> findParts(const OutfitCatalog& catalog, const PartQuery& query);

// A GUID as the catalog compares it: its hex digits only, lowercase.
std::string catalogGuid(const std::string& text);

bool tonesGoTogether(const std::string& own, const std::string& asked);

} // namespace ts2::scene
