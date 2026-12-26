#include "sim/pet_steps.hpp"

#include "sim/pet_look_edit.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <format>
#include <string_view>

namespace ts2::sim {

namespace {

using Kind = PetStep::Kind;

bool sameFamily(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string currentRegions(std::span<const PetStep> steps) {
    const auto last = std::find_if(steps.rbegin(), steps.rend(), [](const PetStep& s) { return s.kind == Kind::Regions; });
    return last != steps.rend() ? last->target : std::string();
}

// The game takes the regions with or without the last semicolon as the same.
bool inRegions(std::span<const PetStep> steps, const std::string& regions) {
    const std::string now = currentRegions(steps);
    return now == regions || now == regions + ";";
}

std::string regionText(const std::string& regions) {
    return regions.empty() ? std::string() : regions + ";";
}

bool isStep(const propset::Property& p) {
    return p.name == "numpsd" || isNumbered(p.name, "psd");
}

propset::Property* property(PetLook& look, std::string_view name) {
    const auto it = std::ranges::find(look.ageData, name, &propset::Property::name);
    return it != look.ageData.end() ? &*it : nullptr;
}

} // namespace

std::vector<PetStep> petSteps(const PetLook& look) {
    return scene::pet::readSculpt(propset::parse(propset::writeBinary(look.ageData))).steps;
}

void setPetSteps(PetLook& look, std::span<const PetStep> steps) {
    std::vector<propset::Property> made{{propset::kUintType, "numpsd", static_cast<std::uint32_t>(steps.size()), {}, {}}};
    for (std::size_t i = 0; i < steps.size(); ++i) {
        made.push_back({propset::kStringType, "psd" + std::to_string(i), 0,
                        std::format("{}:{}:{:f}", steps[i].target, static_cast<int>(steps[i].kind), steps[i].amount), {}});
    }
    auto at = std::ranges::find_if(look.ageData, isStep) - look.ageData.begin();
    std::erase_if(look.ageData, isStep);
    at = std::min(at, std::ssize(look.ageData));
    look.ageData.insert(look.ageData.begin() + at, std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
}

bool samePetSteps(const PetLook& a, const PetLook& b) {
    return std::ranges::equal(petSteps(a), petSteps(b),
                              [](const PetStep& x, const PetStep& y) { return x.kind == y.kind && x.target == y.target && x.amount == y.amount; });
}

float baseShapeWeight(std::span<const PetStep> steps, const std::string& family, const std::string& regions) {
    return !steps.empty() && steps.back().kind == Kind::BaseShape && sameFamily(steps.back().target, family) && inRegions(steps, regions)
               ? static_cast<float>(steps.back().amount)
               : 0.0f;
}

bool addBaseShape(std::vector<PetStep>& steps, const std::string& family, const std::string& regions, float amount) {
    const float weight = baseShapeWeight(steps, family, regions);
    if (weight >= 1 || amount <= 0) {
        return false;
    }
    if (!inRegions(steps, regions)) {
        steps.push_back({Kind::Regions, regionText(regions), 1});
    }
    const double reached = std::min(static_cast<double>(weight) + amount, 1.0);
    if (weight > 0) {
        steps.back().amount = reached;
    } else {
        steps.push_back({Kind::BaseShape, family, reached});
    }
    return true;
}

float petSliderValue(std::span<const PetStep> steps, const std::string& family) {
    double value = 0;
    for (auto step = steps.rbegin(); step != steps.rend() && step->kind != Kind::BaseShape; ++step) {
        if (step->kind != Kind::Regions && sameFamily(step->target, family)) {
            value += step->amount;
        }
    }
    return static_cast<float>(value);
}

void addPetSlider(std::vector<PetStep>& steps, const std::string& family, float delta) {
    if (!steps.empty() && steps.back().kind == Kind::Modifier && sameFamily(steps.back().target, family)) {
        steps.back().amount += delta;
    } else {
        steps.push_back({Kind::Modifier, family, delta});
    }
}

void endRegions(std::vector<PetStep>& steps) {
    if (!currentRegions(steps).empty()) {
        steps.push_back({Kind::Regions, {}, 1});
    }
}

std::vector<PetStep> savedPetSteps(std::span<const PetStep> steps) {
    std::vector<PetStep> out;
    std::string regions;
    for (const PetStep& step : steps) {
        if (step.kind == Kind::Regions) {
            if (step.target == regions) {
                continue;
            }
            regions = step.target;
        } else if (step.amount == 0) {
            continue;
        } else if (step.kind == Kind::BaseShape && step.amount >= 1 && regions.empty()) {
            out.clear();
        }
        out.push_back(step);
    }
    return out;
}

void cleanPetSteps(PetLook& look) {
    const auto steps = petSteps(look);
    if (const auto saved = savedPetSteps(steps); saved.size() != steps.size()) {
        setPetSteps(look, saved);
    }
}

CoatShape coatShape(const PetLook& look) {
    const auto sculpt = scene::pet::readSculpt(propset::parse(propset::writeBinary(look.ageData)));
    const bool none = sculpt.coatShape.find_first_not_of("0-") == std::string::npos;
    return none ? CoatShape{} : CoatShape{sculpt.coatShape, static_cast<float>(sculpt.coatAmount)};
}

void setCoatShape(PetLook& look, const CoatShape& shape) {
    if (auto* family = property(look, "coatshapemod")) {
        family->text = shape.family;
    } else {
        look.ageData.push_back({propset::kStringType, "coatshapemod", 0, shape.family, {}});
    }
    if (auto* amount = property(look, "coatshapemodamt")) {
        amount->word = std::bit_cast<std::uint32_t>(shape.amount);
    } else {
        look.ageData.push_back({propset::kFloatType, "coatshapemodamt", std::bit_cast<std::uint32_t>(shape.amount), {}, {}});
    }
}

} // namespace ts2::sim
