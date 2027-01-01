#pragma once

#include "content/install.hpp"
#include "formats/scenegraph.hpp"
#include "scene/outfit_catalog.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

// The catalog bins (TSData/Res/Catalog/Bins): collections (0x6C4F359D) and binary indexes
// (0x0C560F39) that file each part under a collection. The game's Sim builder offers only the parts a
// binary index files under a collection of the kind it asks for, so a part property set no bin lists
// is never offered, in Create-A-Sim or at a mirror.

// A collection's kinds by its "type" text: clothing 0x80 and specialoutfit 0x20000 hold outfit parts,
// and cosmetics 0x10 holds face overlays (makeup, glasses, eyebrows and facial hair).
inline constexpr std::uint32_t kCosmeticsKind = 0x10, kClothingKind = 0x80, kSpecialOutfitKind = 0x20000;

struct CatalogCollection {
    scenegraph::Link key;
    std::uint32_t kind = 0;   // the bit for its "type" text, 0 for a type the game doesn't know
    std::uint32_t flags = 0;  // its "flags" field
    std::int32_t sortIndex = 0;
    std::string name{};  // the first US English text of its name list, such as "EP6 - Tropical"
};

// A binary index: `object` filed under the collection `bin`, ordered in it by `sortIndex`.
struct CatalogBinEntry {
    scenegraph::Link object, bin;
    std::int32_t sortIndex = 0;
    // The picture the catalog shows for the object, such as a makeup's swatch (a UI image), when it
    // names one.
    std::optional<scenegraph::Link> icon;
    // Its name: a string table, and the place in it counted from 1. Place 0 for none.
    scenegraph::Link names{};
    std::uint32_t nameAt = 0;
};

struct SimTemplate {
    scenegraph::Link ageData;
    std::uint32_t age = 0, gender = 0, species = 0;
    std::string skinTone;
    std::filesystem::path package;
    bool downloaded = false;
    std::uint32_t product = 0xFFFF;
};

std::optional<std::uint32_t> ageDataProduct(const std::map<std::string, std::string>& ageData);

// A player's own package that names no product counts as custom content (0).
std::uint32_t markedProduct(const SimTemplate& sim);

// The bins as read, each package's binary indexes in that package's own order.
struct CatalogBins {
    std::vector<CatalogCollection> collections;
    std::vector<std::vector<CatalogBinEntry>> packages;
    std::vector<SimTemplate> templates;
    // The bins' name lists (string tables) by their first US English text, such as "modifiers_1brow",
    // with the rest of their US English texts. A name in several packages keeps the first read.
    std::map<std::string, std::vector<std::string>, std::less<>> nameLists;
    // Each name list's group, which is the group of the collection it names.
    std::map<std::string, std::uint32_t, std::less<>> nameListGroups;
    // Every string table of the bins by group and instance, in the language the game is shown in.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::string>> texts;
};

std::string entryName(const CatalogBins& bins, const CatalogBinEntry& entry);

// "gamesim". NPC templates are "gamenpcsim".
inline constexpr std::uint32_t kGameSimKind = 0x1;
inline constexpr std::uint32_t kBreedCollectionKind = 0x10000;

struct CatalogPlace {
    std::uint32_t product = 0xFFFF;
    std::size_t collection = 0;
    std::int32_t sortIndex = 0;
};
bool comesBefore(const CatalogPlace& a, const CatalogPlace& b);

std::uint32_t collectionKind(std::string_view type);

// A collection's or binary index's "sortindex", which may be negative. Unsigned and hex text wraps
// around, as the game keeps the field in 32 bits.
std::int32_t sortIndexOf(const std::map<std::string, std::string>& properties);

// Every product's Catalog/Bins packages, in the game's product order, then those of the game's language.
std::vector<std::filesystem::path> catalogBinPackages(const std::vector<content::Product>& products);

// A binary index's entry from its fields and reference list, or nullopt when they don't name its
// object and bin. Group 0xFFFFFFFF in fields of its own becomes `packageGroup`.
std::optional<CatalogBinEntry> binaryIndexEntry(const std::map<std::string, std::string>& properties,
                                                const std::vector<scenegraph::Link>& links,
                                                std::uint32_t packageGroup = 0xFFFFFFFF);

// Reads the bins from those packages, then from the save folder's Downloads (addDownloads), where
// custom content keeps the binary indexes that file its parts. Entries whose reference list can't
// name their object or bin are left out. It can run on any thread. Setting `stop` ends it early,
// with only a part read.
CatalogBins readCatalogBins(const std::vector<std::filesystem::path>& packages, const std::atomic<bool>* stop = nullptr);

// The collections in the game's order: its eight built-in ones (0x0FFEFEFE:0x0FFE0001..0x0FFE0080,
// one per kind from 1 to 0x80) with the bins' own, gathered by group then instance and sorted by sort
// index with the game's sort. Which copy the game keeps of a key in two of its own packages is not known
// yet, and the first one read is kept.
std::vector<CatalogCollection> rankedCollections(const CatalogBins& bins);

// The catalog's parts that collections of `kind` list (face overlays for cosmetics, part property
// sets for the other kinds), as the game's Sim builder orders them: by
// product, newest first (0 first, 0xFFFF last), then by the place of their collection, then by sort
// index (largest first for product 0). A part listed twice keeps the first collection's entry. Parts
// that tie on all three keep the bins' order, as the game's order for them is not known yet.
std::vector<const CatalogPart*> binnedParts(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind);

// The same parts, each with the icon of the binary index that lists it.
struct BinnedPart {
    const CatalogPart* part = nullptr;
    std::optional<scenegraph::Link> icon;
    std::string name;  // in the language the game is shown in
};
std::vector<BinnedPart> binnedEntries(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind);

// The face overlays the collection named `name` files, in the same order. Letter case doesn't matter in
// a name, and of two collections that share one only the first in the game's order is looked at, so the
// "ep6 - non vacation" of Free Time and later never hides Bon Voyage's "EP6 - Non Vacation".
std::vector<const CatalogPart*> namedCollectionOverlays(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view name);

// The same for its part property sets (clothing).
std::vector<const CatalogPart*> namedCollectionParts(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view name);

// The face overlays the collection `key` files, in the same order.
std::vector<const CatalogPart*> collectionOverlays(const CatalogBins& bins, const OutfitCatalog& catalog, const scenegraph::Link& key);

// What the Sim builder's part search asks of a binned part. Age, gender, species and parts are
// flags and a part needs a bit in common with each (a part's species 0 is human). A part with no
// parts flags passes the parts test. A tone given asks
// for parts of that tone or of none. A part with no category fits any. A part with one of
// `leftOutFlags` is left out: 1 a hidden one, such as a career's uniform.
struct BuilderQuery {
    std::uint32_t age = 0, gender = 0, species = 1, parts = 0, category = 0;
    std::optional<std::string> hairTone;
    std::uint32_t leftOutFlags = 1;
};

std::vector<const CatalogPart*> builderParts(const std::vector<const CatalogPart*>& binned, const BuilderQuery& query);

// The piece of clothing a human gets when nothing was picked, such as the bottom that goes with a first
// top: the first of the clothing bins' parts (`binned`) with no flag but 4. Null when there is none.
const CatalogPart* firstClothing(const std::vector<const CatalogPart*>& binned, std::uint32_t age, std::uint32_t gender,
                                 std::uint32_t part, std::uint32_t category);

// What the Sim builder's face overlay search asks of a cosmetics part. Age and gender need a bit in
// common. A part with flag 0x1 is left out. A skin or hair tone given asks for overlays of that tone or
// of none, so eyebrows and beards follow the Sim's hair colour.
struct OverlayQuery {
    std::uint32_t age = 0, gender = 0, species = 1;
    std::optional<std::string> skinTone, hairTone;
};

std::vector<const CatalogPart*> builderOverlays(const std::vector<const CatalogPart*>& binned, const OverlayQuery& query);

// The Sim a special outfit collection is matched to: its age, gender and species flags, the parts
// its age data allows ("allowedparts", 0 for any), and its skin and hair tones.
struct SpecialOutfitSim {
    std::uint32_t age = 0, gender = 0, species = 1, allowedParts = 0;
    std::string skinTone, hairTone;
};

// The parts and face overlays a special outfit collection gives `sim`, as the game finds them when a
// script puts such a look on or off (Seasons' frost and sunburn). Each is filed by a binary index
// under `collection` whose age, gender and species share a bit with the Sim's, whose parts share a
// bit with the allowed parts when both name some, and whose skin and hair tones, if named, are the
// Sim's. Hidden parts count. None when `collection` isn't a special outfit collection.
std::vector<const CatalogPart*> specialOutfitParts(const CatalogBins& bins, const OutfitCatalog& catalog, const scenegraph::Link& collection,
                                                   const SpecialOutfitSim& sim);

constexpr std::string_view kVampireFamily = "13ae91e7-b825-4559-82a3-0ead8e8dd7fd";
// The body and the scalp of `family` for `sim`, each the first that fits its age, gender and species.
std::vector<const CatalogPart*> creatureParts(const OutfitCatalog& catalog, std::string_view family, const SpecialOutfitSim& sim);

} // namespace ts2::scene
