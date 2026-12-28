#include "hair_component.hpp"

#include "content/ui_meters.hpp"
#include "overlay_rows.hpp"
#include "pack_marks.hpp"
#include "plan_outfit_dialog.hpp"
#include "scene/outfit_catalog.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <tuple>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kComponent = 0x2CED6A8D;
constexpr std::uint32_t kGrid = 0x8CB8C2B9, kNextPage = 0xACB8C2CF, kPreviousPage = 0x8CB8C2C3, kPageBar = 0xACB8C2E2;
constexpr std::uint32_t kGreySwatch = 0x8805;
constexpr std::pair<std::uint32_t, const char*> kSwatches[] = {{0x8800, "00000001-0000-0000-0000-000000000000"},
                                                             {0x8801, "00000002-0000-0000-0000-000000000000"},
                                                             {0x8802, "00000003-0000-0000-0000-000000000000"},
                                                             {0x8803, "00000004-0000-0000-0000-000000000000"},
                                                             {kGreySwatch, "00000005-0000-0000-0000-000000000000"}};
constexpr std::uint32_t kCustomSwatch = 0x8804;
constexpr std::uint32_t kOutfitButtons[] = {0x921BFDA1, 0x921BFDA2, 0x921BFDA3, 0x921BFDA4, 0x921BFDA5, 0x921BFDA6, 0x921BFDB0};
// The two share one place: the first shows while a hair goes to all outfits, the second otherwise.
constexpr std::uint32_t kPerOutfit = 0x921BFDB2, kForAllOutfits = 0x921BFDB1;
constexpr std::uint32_t kImages = 0x499DB772, kSwatchMask = 0xCA200870, kSwatchColour = 0x1;
constexpr std::pair<std::uint32_t, std::uint32_t> kSwatchColours[] = {
    {0x8800, 0xCA2A0015}, {0x8801, 0xCA2A0010}, {0x8802, 0xCA2A0000}, {0x8803, 0xCA2A0005}, {kGreySwatch, 0xCA2A0017}};
constexpr std::uint32_t kMirrorItem = 0x8C159283, kItemPicture = 0x6, kItemButton = 0x5;
constexpr std::uint32_t kItemShape = 0xCF090965, kCasItem = 0xCB980E53, kCasShape = 0xCA200705;

bool sameHair(const ts2::scenegraph::Link& a, const ts2::scenegraph::Link& b) {
    return a.type == b.type && a.group == b.group && a.instance == b.instance && a.instanceHigh == b.instanceHigh;
}

} // namespace

void HairComponent::attach(ts2::ui::Screen& screen, int root, std::optional<std::array<std::uint32_t, 2>> bar) {
    clear();
    component_ = root >= 0 ? screen.find(root, kComponent) : -1;
    if (component_ < 0) {
        return;
    }
    showOutfits(screen);
    const auto constants = screen.childTexts(component_);
    std::tie(columns_, perPage_) = scriptGridSize(constants, "kHairGridNumColumns", "kHairGridNumPerPage", 2, 8);
    if (bar) {
        bar_.attach(screen, screen.find(component_, kPageBar), kImages, (*bar)[0], (*bar)[1], true);
    }
    itemScript_ = tableNumber(constants, "kHairTemplateScript", kMirrorItem);
    greyShown_ = std::ranges::find(constants, "kShowGrayHairTab=true") != constants.end() && screen.find(component_, kGreySwatch) >= 0;
    dyedShown_ = std::ranges::find(constants, "kShowDyedHairStyles=true") != constants.end();
    const auto mask = screen.data().image(kImages, kSwatchMask);
    if (!mask) {
        return;
    }
    for (const auto& [swatch, image] : kSwatchColours) {
        const int button = screen.find(component_, swatch);
        const int colour = button >= 0 ? screen.find(screen.parent(button), kSwatchColour) : -1;
        if (auto picture = colour >= 0 ? screen.data().image(kImages, image) : std::nullopt) {
            screen.setImage(colour, ts2::content::masked(*picture, *mask));
        }
    }
}

void HairComponent::clear() {
    component_ = -1;
    source_ = {};
    hairs_.clear();
    tone_.clear();
    customHairs_.clear();
    first_ = 0;
    bar_ = {};
    items_.clear();
    workingTone_.clear();
    slots_ = {};
    allOutfits_ = true;
    outfit_ = JewelryPage::kOutfits[0];
    customShown_ = greyShown_ = dyedShown_ = false;
    pictures_.clear();
}

std::uint32_t HairComponent::swatchOf(const ts2::ui::Screen& screen, const std::string& tone) const {
    const auto own = ts2::scene::catalogGuid(tone);
    const auto swatch = std::ranges::find_if(kSwatches, [&](const auto& s) { return ts2::scene::catalogGuid(s.second) == own; });
    return swatch != std::end(kSwatches) && component_ >= 0 && screen.find(component_, swatch->first) >= 0 ? swatch->first : 0;
}

void HairComponent::showOutfits(ts2::ui::Screen& screen) {
    screen.setVisible(screen.find(component_, kPerOutfit), allOutfits_);
    screen.setVisible(screen.find(component_, kForAllOutfits), !allOutfits_);
    for (std::size_t i = 0; i < std::size(kOutfitButtons); ++i) {
        const int button = screen.find(component_, kOutfitButtons[i]);
        screen.setChecked(button, JewelryPage::kOutfits[i] == outfit_);
        screen.setEnabled(button, !allOutfits_ && source_.hasOutfit && (*source_.hasOutfit)[i]);
    }
}

std::optional<ts2::scenegraph::Link>& HairComponent::openSlot() {
    return slots_[static_cast<std::size_t>(std::countr_zero(outfit_))];
}

const std::optional<ts2::scenegraph::Link>& HairComponent::openSlot() const {
    return slots_[static_cast<std::size_t>(std::countr_zero(outfit_))];
}

std::vector<ts2::scenegraph::Link> HairComponent::customHairs() const {
    auto hairs = source_.hairsOf ? source_.hairsOf({}, true, outfit_) : std::vector<ts2::scenegraph::Link>{};
    if (!dyedShown_ && source_.toneOf) {
        std::erase_if(hairs, [&](const auto& hair) { return ts2::scene::isDyedHair(source_.toneOf(hair)); });
    }
    return hairs;
}

void HairComponent::listHairs() {
    customHairs_ = customHairs();
    hairs_ = customShown_ ? customHairs_ : source_.hairsOf ? source_.hairsOf(tone_, false, outfit_) : std::vector<ts2::scenegraph::Link>{};
}

// The page stays when the outfit has as many hairs as the one before.
void HairComponent::openOutfit(ts2::ui::Screen& screen, std::uint32_t category) {
    const bool other = outfit_ != category;
    outfit_ = category;
    if (component_ < 0) {
        return;
    }
    showOutfits(screen);
    if (other) {
        const std::size_t before = hairs_.size();
        listHairs();
        first_ = hairs_.size() == before ? first_ : 0;
        showSwatches(screen);
        showPage(screen);
    }
}

void HairComponent::openEveryday(ts2::ui::Screen& screen) {
    openOutfit(screen, JewelryPage::kOutfits[0]);
}

// The Sim's colour picks its swatch, else the custom one.
void HairComponent::setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, Source source) {
    source_ = std::move(source);
    workingTone_ = tone;
    slots_ = slots;
    pictures_.clear();
    customHairs_ = customHairs();
    if (component_ >= 0) {
        if (const int custom = screen.find(component_, kCustomSwatch); custom >= 0) {
            screen.setEnabled(custom, !customHairs_.empty());
        }
        showOutfits(screen);
        showSwatches(screen);
    }
    pickColour(screen, tone);
    const bool swatches = component_ >= 0 && std::ranges::any_of(kSwatches, [&](const auto& s) { return screen.find(component_, s.first) >= 0; });
    if (swatches && swatchOf(screen, tone) == 0 && !customHairs_.empty()) {
        pickCustom(screen);
    }
}

void HairComponent::showPage(ts2::ui::Screen& screen) {
    if (component_ < 0) {
        return;
    }
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    if (const int grid = screen.find(component_, kGrid); grid >= 0) {
        const auto shape = screen.data().image(kImages, itemScript_ == kCasItem ? kCasShape : kItemShape);
        const std::size_t last = std::min(hairs_.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, itemScript_, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * screen.width(item), static_cast<int>(at / columns_) * screen.height(item));
            items_.push_back(item);
            const auto& hair = hairs_[i];
            auto [kept, drawn] = pictures_.try_emplace({hair.type, hair.group, hair.instance, hair.instanceHigh});
            if (drawn) {
                if (auto picture = source_.pictureOf ? source_.pictureOf(hair) : std::nullopt) {
                    if (!shape) {
                        kept->second = std::move(*picture);
                    } else if (itemScript_ == kCasItem) {
                        kept->second = framedClothingPicture(std::move(*picture), *shape);
                    } else {
                        kept->second = ts2::content::masked(ts2::content::scaled(*picture, shape->width, shape->height), *shape);
                    }
                }
            }
            if (const int window = screen.find(item, kItemPicture); window >= 0 && kept->second) {
                screen.setImage(window, *kept->second);
            }
            showPackMarks(screen, item, source_.product ? source_.product(hair) : kNoPackMark);
        }
    }
    markChosen(screen);
    if (const int next = screen.find(component_, kNextPage); next >= 0) {
        screen.setVisible(next, hairs_.size() > first_ + perPage_);
    }
    if (const int previous = screen.find(component_, kPreviousPage); previous >= 0) {
        screen.setVisible(previous, first_ != 0);
    }
    bar_.set(screen, static_cast<int>((hairs_.size() + perPage_ - 1) / perPage_), 1, static_cast<int>(first_ / perPage_));
}

bool HairComponent::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (component_ < 0) {
        return false;
    }
    const bool on = e.type == ts2::platform::Event::Type::MouseDown && bar_.hit(screen, x, y) != GameScrollBar::Part::None;
    if (bar_.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(screen);
    }
    return on || bar_.holdsMouse();
}

void HairComponent::tick(ts2::ui::Screen& screen) {
    if (component_ >= 0 && bar_.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(screen);
    }
}

void HairComponent::markChosen(ts2::ui::Screen& screen) {
    const auto& chosen = openSlot();
    for (std::size_t at = 0; at < items_.size(); ++at) {
        if (const int button = screen.find(items_[at], kItemButton); button >= 0) {
            const std::size_t i = first_ + at;
            screen.setChecked(button, chosen && i < hairs_.size() && sameHair(hairs_[i], *chosen));
        }
    }
    if (const int remove = component_ >= 0 ? screen.find(component_, kDeleteCustomButton) : -1; remove >= 0) {
        screen.setVisible(remove, chosen && source_.deletable && source_.deletable(*chosen));
    }
}

std::optional<ts2::scenegraph::Link> HairComponent::toDelete(const ts2::ui::Screen& screen, int window) const {
    return component_ >= 0 && screen.find(component_, kDeleteCustomButton) == window ? openSlot() : std::nullopt;
}

// Only the game's own colours are kept. The everyday hair's version in the new colour goes to the
// swimwear slot (bit 1), not the everyday one, when the Sim has both.
void HairComponent::setWorkingTone(const std::string& tone) {
    if (!ts2::scene::isStockHairTone(tone)) {
        return;
    }
    workingTone_ = tone;
    constexpr std::uint32_t kEveryday = 0x1;
    if (slots_[0] && slots_[1] && source_.outfitHair) {
        if (const auto hair = source_.outfitHair(*slots_[0], kEveryday, workingTone_, false)) {
            slots_[1] = *hair;
        }
    }
}

// A hair of another colour of its own changes the Sim's colour first. An outfit with no hair gets
// none.
void HairComponent::pickHair(ts2::ui::Screen& screen, const ts2::scenegraph::Link& hair) {
    const std::string tone = source_.toneOf ? source_.toneOf(hair) : std::string();
    const std::string own = ts2::scene::catalogGuid(tone);
    if (own.find_first_not_of('0') != std::string::npos && own != ts2::scene::catalogGuid(workingTone_)) {
        setWorkingTone(tone);
    }
    showSwatches(screen);
    const std::uint32_t swatch = swatchOf(screen, workingTone_);
    checkSwatch(screen, swatch != 0 ? swatch : kCustomSwatch);
    if (openSlot() && sameHair(*openSlot(), hair)) {
        markChosen(screen);
        return;
    }
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        // An everyday hair is also the hair of the categories with no button of their own.
        constexpr std::uint32_t kWithEveryday = 0x506;
        const std::uint32_t category = 1u << i;
        const bool wears = allOutfits_ || (outfit_ == JewelryPage::kOutfits[0] && (category & kWithEveryday) != 0);
        if (category == outfit_ ? !allOutfits_ || slots_[i] : wears && slots_[i]) {
            slots_[i] = hair;
        }
    }
    markChosen(screen);
}

void HairComponent::pickColour(ts2::ui::Screen& screen, const std::string& tone) {
    tone_ = tone;
    customShown_ = false;
    listHairs();
    first_ = 0;
    checkSwatch(screen, swatchOf(screen, tone));
    showPage(screen);
}

void HairComponent::pickCustom(ts2::ui::Screen& screen) {
    customShown_ = true;
    hairs_ = customHairs_;
    first_ = 0;
    checkSwatch(screen, kCustomSwatch);
    showPage(screen);
}

void HairComponent::showSwatches(ts2::ui::Screen& screen) {
    if (component_ < 0 || !greyShown_) {
        return;
    }
    const std::uint32_t own = swatchOf(screen, workingTone_);
    for (const auto& [id, tone] : kSwatches) {
        const int frame = screen.parent(screen.find(component_, id));
        if (id == own) {
            screen.setVisible(frame, true);
        } else if (source_.elder) {
            screen.setVisible(frame, id == kGreySwatch);
        }
    }
}

void HairComponent::checkSwatch(ts2::ui::Screen& screen, std::uint32_t swatch) {
    if (component_ < 0) {
        return;
    }
    for (const auto& [id, tone] : kSwatches) {
        if (const int w = screen.find(component_, id); w >= 0) {
            screen.setChecked(w, id == swatch);
        }
    }
    if (const int w = screen.find(component_, kCustomSwatch); w >= 0) {
        screen.setChecked(w, swatch == kCustomSwatch);
    }
}

std::optional<bool> HairComponent::clicked(ts2::ui::Screen& screen, int window) {
    if (component_ < 0 || window < 0 || !screen.within(window, component_)) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    const auto before = std::make_tuple(workingTone_, slots_, outfit_);
    if (id == kNextPage && hairs_.size() > first_ + perPage_) {
        first_ += perPage_;
        showPage(screen);
    } else if (id == kPreviousPage) {
        first_ = first_ > perPage_ ? first_ - perPage_ : 0;
        showPage(screen);
    } else if (id == kItemButton) {
        const auto at = std::find(items_.begin(), items_.end(), screen.parent(window));
        const std::size_t i = first_ + static_cast<std::size_t>(at - items_.begin());
        if (at != items_.end() && i < hairs_.size()) {
            pickHair(screen, hairs_[i]);
        }
    } else if (id == kCustomSwatch && !customHairs_.empty()) {
        pickCustom(screen);
    } else if ((id == kPerOutfit || id == kForAllOutfits) && source_.hasOutfit) {
        allOutfits_ = !allOutfits_;
        openOutfit(screen, allOutfits_ ? JewelryPage::kOutfits[0] : outfit_);
    } else if (const auto button = std::ranges::find(kOutfitButtons, id); button != std::end(kOutfitButtons)) {
        openOutfit(screen, JewelryPage::kOutfits[static_cast<std::size_t>(button - std::begin(kOutfitButtons))]);
    } else {
        for (const auto& [swatch, tone] : kSwatches) {
            if (id == swatch && (ts2::scene::catalogGuid(tone) != ts2::scene::catalogGuid(tone_) || !screen.checked(window))) {
                if (ts2::scene::catalogGuid(tone) != ts2::scene::catalogGuid(workingTone_)) {
                    setWorkingTone(tone);
                }
                pickColour(screen, tone);
            }
        }
    }
    return std::make_tuple(workingTone_, slots_, outfit_) != before;
}

} // namespace app
