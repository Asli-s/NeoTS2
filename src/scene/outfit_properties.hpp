#pragma once

#include "scene/assets.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

// `name` is "resource", "shape" or "override<k>resource". The key is a place in the set's reference list, or
// fields of the set's own.
std::optional<scenegraph::Link> partKey(Assets& assets, const scenegraph::Link& set, const std::map<std::string, std::string>& properties,
                                        const std::vector<scenegraph::Link>& links, const std::string& name);

// The material of a face part's "face" mesh group, empty when the part or its model can't be read.
std::string facePartMaterial(Assets& assets, const scenegraph::Link& facePart);

// The overlay families (GUIDs as written, lower case) a face part's material lays over the skin, in
// order: its makeup, eyebrows, eyes and facial hair. Empty when the part or its material can't be read.
std::vector<std::string> faceOverlayFamilies(Assets& assets, const scenegraph::Link& facePart);

// The hair tone a face part's material colours its eyebrows and facial hair in (its "cafHairTone", a
// hair tone GUID as written). Empty when the part or its material can't be read or names none.
std::string faceHairTone(Assets& assets, const scenegraph::Link& facePart);

// What the game works out about a Sim's looks for scripts (CachedNeighbor:getOutfitProperty) from its
// character file: whether its face wears kinds of makeup or facial hair (properties 3-6, 9, 11) and
// whether its hair of an outfit category is flagged (7). Each answer is kept per Sim once asked, as
// the game keeps it, so a later question can get an answer an earlier one already settled.
class OutfitProperties {
public:
    explicit OutfitProperties(Assets& assets) : assets_(&assets) {}

    // Reads from `assets` from now on, keeping the answers given so far. Answers come from the
    // install's files alone, so any assets of the same install give the same ones.
    void useAssets(Assets& assets) { assets_ = &assets; }

    // Property `property` (3-7, 9-11) for outfit category `category`, 0 for the others. The Sim's looks
    // are in its character file, or for a Sim without one in its object's group.
    std::int16_t get(const std::filesystem::path& characterFile, std::uint16_t category, std::uint16_t property);
    std::int16_t get(std::uint32_t objectGroup, std::uint16_t category, std::uint16_t property);

    // Whether the Sim has a whole outfit in outfit category `category` (a flag: everyday 1, formal 8,
    // ...): a full-body part, or both a top and a bottom.
    bool hasOutfit(const std::filesystem::path& characterFile, std::uint32_t category);
    bool hasOutfit(std::uint32_t objectGroup, std::uint32_t category);

    // A catalog skin tone or makeup (XTOL or XMOL) that a face material's overlay names by family.
    struct Overlay {
        std::uint32_t subtype = 0;
        std::uint32_t bin = 0;
        std::uint32_t category = 0;
    };

private:
    Assets* assets_;
    std::map<std::string, std::vector<Overlay>> overlaysByFamily_;
    bool catalogRead_ = false;
    std::map<std::string, std::map<std::uint32_t, std::int16_t>> answers_;  // by Sim, then (category << 16) | property

    const std::vector<Overlay>* overlays(const std::string& family);
    std::int16_t answerFor(const std::string& sim, std::uint16_t category, std::uint16_t property);
    bool hasOutfitInUse(std::uint32_t category);
};

} // namespace ts2::scene
