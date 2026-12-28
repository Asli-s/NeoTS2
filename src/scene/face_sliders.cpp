#include "scene/face_sliders.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <utility>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kHuman = 1;

const std::vector<std::string>* nameList(const CatalogBins& bins, std::string_view list) {
    const auto it = bins.nameLists.find(list);
    return it != bins.nameLists.end() ? &it->second : nullptr;
}

} // namespace

std::vector<const FaceSlider*> partSliders(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view list, std::uint32_t age,
                                           std::uint32_t gender) {
    std::vector<const FaceSlider*> out;
    const auto* names = nameList(bins, list);
    if (names == nullptr) {
        return out;
    }
    std::set<std::string> families;
    for (const auto& name : *names) {
        const auto named = std::find_if(catalog.faceSliders.begin(), catalog.faceSliders.end(),
                                        [&](const FaceSlider& s) { return s.name == name && (s.species & kHuman); });
        if (named == catalog.faceSliders.end() || !families.insert(named->family).second) {
            continue;
        }
        const auto fits = std::find_if(catalog.faceSliders.begin(), catalog.faceSliders.end(), [&](const FaceSlider& s) {
            return s.family == named->family && (s.species & kHuman) && (s.age & age) && (s.gender & gender);
        });
        if (fits != catalog.faceSliders.end()) {
            out.push_back(&*fits);
        }
    }
    return out;
}

void SliderTips::add(int validRange, std::string name) {
    const bool both = validRange == 0 || validRange == 3;
    if (both) {
        first_.reset();
    }
    if (auto& side = validRange == 2 ? first_ : second_; !side) {
        side = Side{std::move(name), both};
    }
}

std::array<std::string, 2> SliderTips::tips() const {
    const std::string second = second_ ? second_->name : std::string();
    return {second_ && second_->both ? second : first_ ? first_->name : std::string(), second};
}

std::array<std::string, 2> partSliderTips(const CatalogBins& bins, std::string_view list, const FaceSlider& slider) {
    SliderTips tips;
    if (const auto group = bins.nameListGroups.find(list); group != bins.nameListGroups.end()) {
        for (const auto& package : bins.packages) {
            for (const auto& entry : package) {
                if (entry.bin.group == group->second && entry.object == slider.key) {
                    tips.add(slider.validRange, entryName(bins, entry));
                    return tips.tips();
                }
            }
        }
    }
    return tips.tips();
}

// The presets are the entries filed in the collection the list names, by sort index. The game's own
// order is not known for certain.
std::vector<const CatalogPart*> partPresets(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view list, std::uint32_t age,
                                            std::uint32_t gender) {
    std::vector<const CatalogPart*> out;
    const auto group = bins.nameListGroups.find(list);
    if (group == bins.nameListGroups.end()) {
        return out;
    }
    const auto collection = std::find_if(bins.collections.begin(), bins.collections.end(), [&](const CatalogCollection& c) {
        return c.key.group == group->second && c.kind == collectionKind("archetype");
    });
    if (collection == bins.collections.end()) {
        return out;
    }
    std::vector<const CatalogBinEntry*> entries;
    for (const auto& package : bins.packages) {
        for (const auto& e : package) {
            if (e.bin.group == collection->key.group && e.bin.instance == collection->key.instance) {
                entries.push_back(&e);
            }
        }
    }
    std::stable_sort(entries.begin(), entries.end(), [](const CatalogBinEntry* a, const CatalogBinEntry* b) { return a->sortIndex < b->sortIndex; });
    std::set<std::string> families;
    for (const auto* e : entries) {
        const auto fits = std::find_if(catalog.faceTemplates.begin(), catalog.faceTemplates.end(), [&](const CatalogPart& p) {
            return p.key.group == e->object.group && p.key.instance == e->object.instance && (p.species & kHuman) && (p.age & age) &&
                   (p.gender & gender);
        });
        if (fits != catalog.faceTemplates.end() && families.insert(fits->family).second) {
            out.push_back(&*fits);
        }
    }
    return out;
}

int sliderPosition(float value, float negativeLimit, float positiveLimit) {
    float position = 0;
    if (value > 0 && positiveLimit != 0) {
        position = std::min(value / positiveLimit * kSliderEnd, static_cast<float>(kSliderEnd));
    } else if (value < 0 && negativeLimit != 0) {
        position = std::max(value / negativeLimit * -kSliderEnd, static_cast<float>(-kSliderEnd));
    }
    return static_cast<int>(std::lround(position));
}

float sliderValue(int position, float negativeLimit, float positiveLimit) {
    const float share = static_cast<float>(position) / kSliderEnd;
    if (position > 0) {
        return std::min(share * positiveLimit, positiveLimit);
    }
    if (position < 0) {
        return std::max(-share * negativeLimit, negativeLimit);
    }
    return 0;
}

int snappedPosition(int position) {
    return std::abs(position) < kSliderSnap ? 0 : position;
}

float sliderEffect(float value, const FaceSlider& slider) {
    return value * (value >= 0 ? slider.positiveScale : slider.negativeScale);
}

float sliderValueOf(std::span<const FaceStep> steps, const std::string& family) {
    float value = 0;
    for (const auto& step : steps) {
        if (!step.slider) {
            value = 0;
        } else if (step.family == family) {
            value += step.weight;
        }
    }
    return value;
}

float presetWeightOf(std::span<const FaceStep> steps, const std::string& family) {
    if (steps.empty() || steps.back().slider || steps.back().family != family) {
        return 0;
    }
    return steps.back().weight;
}

void addSliderStep(std::vector<FaceStep>& steps, const std::string& family, float delta) {
    if (!steps.empty() && steps.back().slider && steps.back().family == family) {
        steps.back().weight += delta;
        return;
    }
    steps.push_back({true, family, {}, delta});
}

void addPresetStep(std::vector<FaceStep>& steps, const std::string& family, const std::string& regions, float delta) {
    if (!steps.empty() && !steps.back().slider && steps.back().family == family && steps.back().regions == regions) {
        steps.back().weight = std::clamp(steps.back().weight + delta, 0.0f, 1.0f);
        return;
    }
    steps.push_back({false, family, regions, std::clamp(delta, 0.0f, 1.0f)});
}

} // namespace ts2::scene
