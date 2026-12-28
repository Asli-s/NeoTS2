#pragma once

#include "scene/catalog_bins.hpp"
#include "scene/outfit_catalog.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

// Ages and genders are catalog flags: 0x01 toddler, 0x02 child, 0x04 teen, 0x08 adult, 0x10 elder,
// 0x20 baby, and 1 female, 2 male.

// One record per family, in the order name list `list` ("modifiers_1brow") first names each.
std::vector<const FaceSlider*> partSliders(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view list, std::uint32_t age,
                                           std::uint32_t gender);

// The tooltips of a slider's two pictures. Record 1 of "validrange" belongs to the second picture, 2 to the
// first, 0 and 3 to both. Of several records for a side the first one added counts.
class SliderTips {
public:
    void add(int validRange, std::string name);
    std::array<std::string, 2> tips() const;

private:
    struct Side {
        std::string name;
        bool both = false;
    };
    std::optional<Side> first_, second_;
};

std::array<std::string, 2> partSliderTips(const CatalogBins& bins, std::string_view list, const FaceSlider& slider);

std::vector<const CatalogPart*> partPresets(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view list, std::uint32_t age,
                                            std::uint32_t gender);

// A slider's track runs from -100 to 100, each side spread over its side's limit.
inline constexpr int kSliderEnd = 100;
// A dragged position this close to the middle snaps to 0.
inline constexpr int kSliderSnap = 10;
inline constexpr float kPictureStep = 0.15f;

int sliderPosition(float value, float negativeLimit, float positiveLimit);
float sliderValue(int position, float negativeLimit, float positiveLimit);
int snappedPosition(int position);
// The value times its side's scale: how many times the slider's shape the face moves.
float sliderEffect(float value, const FaceSlider& slider);

// One change to a face. A preset lerps the face toward a face template's by `weight` within
// `regions` (region names joined by semicolons, the whole face when empty) and sets every slider back to 0.
// A slider step adds `weight` to its family's value. Every age is made from the same steps.
struct FaceStep {
    bool slider = false;
    std::string family, regions;
    float weight = 0;
};

// The sum of a family's slider steps after the last preset.
float sliderValueOf(std::span<const FaceStep> steps, const std::string& family);
// The last step's weight when it is this preset, else 0.
float presetWeightOf(std::span<const FaceStep> steps, const std::string& family);

// A change of the same slider as the last step joins it, so one drag is one undo step.
void addSliderStep(std::vector<FaceStep>& steps, const std::string& family, float delta);
// A change of the same preset and regions as the last step joins it, the weight held within 0..1.
void addPresetStep(std::vector<FaceStep>& steps, const std::string& family, const std::string& regions, float delta);

} // namespace ts2::scene
