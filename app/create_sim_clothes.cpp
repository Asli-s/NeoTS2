#include "create_sim_clothes.hpp"

#include "overlay_rows.hpp"
#include "pack_marks.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x0BD73DA0, kPrevious = 0x121, kNext = 0x120, kBar = 0xEC8D06FF, kConstantsTable = 0x0BD726B1;
constexpr std::uint32_t kBarTrack = 0xCA200405, kBarThumb = 0xCA200400;
constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
constexpr std::uint32_t kTopsButton = 0x01000000, kBottomsButton = 0x01000001, kBodiesButton = 0x01000002;  // window ids, leakcheck: ok
constexpr std::uint32_t kFirstCategoryButton = 0x02000000, kFirstTitle = 0x0DE60000;
struct CategoryButton {
    std::uint32_t number, category;
};
constexpr std::array<CategoryButton, 7> kCategoryButtons{
    {{0, 0x01}, {3, 0x08}, {4, 0x10}, {5, 0x20}, {6, 0x40}, {8, 0x200}, {9, 0x1000}}};
constexpr std::uint32_t kEveryday = 0x01, kOuterwear = 0x1000;
constexpr std::uint32_t kUiText = 0x7F3A262A, kNeedsSeasons = 0xDD << 16 | 0x19;
constexpr std::uint32_t kItemPicture = 0x6, kItemButton = 0x5;
constexpr std::uint32_t kTopShape = 0xCA200706, kOtherShape = 0xCA200705;
constexpr std::uint32_t kTopItem = 0xCB980E62, kBottomItem = 0xCB980E63, kBodyItem = 0xCB980E64;

std::uint32_t partOfButton(std::uint32_t id) {
    switch (id) {
    case kTopsButton: return kTop;
    case kBottomsButton: return kBottom;
    case kBodiesButton: return kBody;
    default: return 0;
    }
}

std::uint32_t buttonOfPart(std::uint32_t part) {
    return part == kTop ? kTopsButton : part == kBottom ? kBottomsButton : kBodiesButton;
}

} // namespace

void CreateSimClothes::attach(ts2::ui::Screen& screen, int page) {
    detach();
    page_ = page;
    if (page_ >= 0) {
        bar_.attach(screen, screen.find(page_, kBar), kImages, kBarTrack, kBarThumb, true);
    }
}

void CreateSimClothes::detach() {
    page_ = -1;
    category_ = kEveryday;
    part_ = kTop;
    partsOffered_ = false;
    source_ = {};
    list_.clear();
    items_.clear();
    pictures_.clear();
    first_ = 0;
    bar_ = {};
}

bool CreateSimClothes::offers(std::uint32_t category, std::uint32_t parts) const {
    if (!source_.pieces) {
        return false;
    }
    for (const std::uint32_t part : {kTop, kBody, kBottom}) {
        if ((parts & part) && !source_.pieces(category, part).empty()) {
            return true;
        }
    }
    return false;
}

bool CreateSimClothes::offersEachPart(std::uint32_t category) const {
    return offers(category, kTop) && offers(category, kBottom) && offers(category, kBody);
}

void CreateSimClothes::setSim(ts2::ui::Screen& screen, Source source, bool listsChanged) {
    if (page_ < 0) {
        return;
    }
    if (listsChanged) {
        source_ = std::move(source);
        pictures_.clear();
        if (screen.visible(page_)) {
            open(screen);
        }
    } else if (screen.visible(page_)) {
        showPage(screen);
    }
}

void CreateSimClothes::open(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    // Leaving the page put the Sim back in everyday.
    category_ = kEveryday;
    partsOffered_ = offersEachPart(category_);
    part_ = offers(category_, kTop) ? kTop : kBody;
    fill(screen);
}

// Everyday is offered when anything fits, the other categories when a full outfit does.
void CreateSimClothes::showButtons(ts2::ui::Screen& screen) {
    for (const auto& button : kCategoryButtons) {
        const int window = screen.find(page_, kFirstCategoryButton + button.number);
        const bool noSeasons = button.category == kOuterwear && !source_.seasons;
        screen.setEnabled(window, !noSeasons && offers(button.category, button.category == kEveryday ? kTop | kBody | kBottom : kBody));
        if (noSeasons) {
            screen.setTip(window, screen.data().text(kUiText, kNeedsSeasons));
        }
        screen.setChecked(window, button.category == category_);
        screen.setVisible(screen.find(page_, kFirstTitle + button.number), button.category == category_);
    }
    for (const std::uint32_t id : {kTopsButton, kBottomsButton, kBodiesButton}) {
        const int window = screen.find(page_, id);
        screen.setEnabled(window, partsOffered_);
        screen.setChecked(window, id == buttonOfPart(part_));
    }
}

void CreateSimClothes::fill(ts2::ui::Screen& screen) {
    const auto& listed = source_.listed ? source_.listed : source_.pieces;
    list_ = listed ? listed(category_, part_) : std::vector<ts2::scenegraph::Link>{};
    first_ = 0;
    const auto constants = screen.childTexts(screen.find(page_, kConstantsTable));
    const char* columns = part_ == kTop ? "kClothingBinNumTopColumns" : part_ == kBottom ? "kClothingBinNumBottomColumns" : "kClothingBinNumBodyColumns";
    const char* perPage = part_ == kTop ? "kClothingBinNumTopPerPage" : part_ == kBottom ? "kClothingBinNumBottomPerPage" : "kClothingBinNumBodyPerPage";
    std::tie(columns_, perPage_) = scriptGridSize(constants, columns, perPage, 3, 9);
    itemScript_ = part_ == kTop      ? tableNumber(constants, "kClothingBinTopsThumbnail", kTopItem)
                  : part_ == kBottom ? tableNumber(constants, "kClothingBinBottomsThumbnail", kBottomItem)
                                     : tableNumber(constants, "kClothingBinBodyThumbnail", kBodyItem);
    showButtons(screen);
    showPage(screen);
}

void CreateSimClothes::showPage(ts2::ui::Screen& screen) {
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    const auto worn = source_.worn ? source_.worn(category_, part_) : std::vector<ts2::scenegraph::Link>{};
    if (const int grid = screen.find(page_, kGrid); grid >= 0) {
        const auto shape = screen.data().image(kImages, part_ == kTop ? kTopShape : kOtherShape);
        const std::size_t last = std::min(list_.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, itemScript_, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * screen.width(item), static_cast<int>(at / columns_) * screen.height(item));
            items_.push_back(item);
            const auto& piece = list_[i];
            auto [kept, drawn] = pictures_.try_emplace({piece.type, piece.group, piece.instance, piece.instanceHigh});
            if (drawn && source_.pictureOf) {
                if (auto picture = source_.pictureOf(piece)) {
                    kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
                }
            }
            if (const int window = screen.find(item, kItemPicture); window >= 0 && kept->second) {
                screen.setImage(window, *kept->second);
            }
            showPackMarks(screen, item, source_.product ? source_.product(piece) : kNoPackMark);
            if (const int button = screen.find(item, kItemButton); button >= 0) {
                screen.setChecked(button, std::ranges::any_of(worn, [&](const auto& k) { return k == piece; }));
            }
        }
    }
    // The delete button shows only while the Sim wears a piece from Downloads.
    const bool deletable = source_.deletable && std::any_of(worn.begin(), worn.end(), source_.deletable);
    screen.setVisible(screen.find(page_, kDeleteCustomButton), deletable);
    screen.setVisible(screen.find(page_, kNext), list_.size() > first_ + perPage_);
    screen.setVisible(screen.find(page_, kPrevious), first_ != 0);
    bar_.set(screen, static_cast<int>((list_.size() + perPage_ - 1) / perPage_), 1, static_cast<int>(first_ / perPage_));
}

std::optional<ts2::scenegraph::Link> CreateSimClothes::toDelete(const ts2::ui::Screen& screen, int window) const {
    if (page_ < 0 || !screen.visible(page_) || screen.find(page_, kDeleteCustomButton) != window || !source_.worn || !source_.deletable) {
        return std::nullopt;
    }
    const auto worn = source_.worn(category_, part_);
    const auto piece = std::find_if(worn.begin(), worn.end(), source_.deletable);
    return piece != worn.end() ? std::optional(*piece) : std::nullopt;
}

std::optional<ts2::scenegraph::Link> CreateSimClothes::picked() const {
    const auto worn = source_.worn ? source_.worn(category_, part_) : std::vector<ts2::scenegraph::Link>{};
    const auto piece = std::ranges::find_if(list_, [&](const auto& key) { return std::ranges::any_of(worn, [&](const auto& other) { return other == key; }); });
    return piece != list_.end() ? std::optional(*piece) : std::nullopt;
}

void CreateSimClothes::refill(ts2::ui::Screen& screen) {
    if (page_ >= 0 && screen.visible(page_)) {
        fill(screen);
    }
}

void CreateSimClothes::relist(ts2::ui::Screen& screen) {
    if (page_ < 0 || !screen.visible(page_)) {
        return;
    }
    const std::size_t first = first_;
    partsOffered_ = offersEachPart(category_);
    fill(screen);
    if (first > 0 && !list_.empty()) {
        first_ = std::min(first, (list_.size() - 1) / perPage_ * perPage_);
        showPage(screen);
    }
}

bool CreateSimClothes::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (page_ < 0 || !screen.visible(page_)) {
        return false;
    }
    const bool on = e.type == ts2::platform::Event::Type::MouseDown && bar_.hit(screen, x, y) != GameScrollBar::Part::None;
    if (bar_.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(screen);
    }
    return on || bar_.holdsMouse();
}

void CreateSimClothes::tick(ts2::ui::Screen& screen) {
    if (page_ >= 0 && bar_.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(screen);
    }
}

CreateSimClothes::Click CreateSimClothes::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0 || !screen.visible(page_)) {
        return {};
    }
    const std::uint32_t id = screen.id(window);
    if (id == kItemButton) {
        const auto at = std::find(items_.begin(), items_.end(), screen.parent(window));
        const std::size_t i = first_ + static_cast<std::size_t>(at - items_.begin());
        if (at == items_.end() || i >= list_.size()) {
            return {};
        }
        const auto worn = source_.worn ? source_.worn(category_, part_) : std::vector<ts2::scenegraph::Link>{};
        if (std::ranges::any_of(worn, [&](const auto& k) { return k == list_[i]; })) {
            showPage(screen);
            return {};
        }
        return {Click::Kind::Wear, list_[i], category_, part_};
    }
    if (screen.find(page_, id) != window) {
        return {};
    }
    if (id == kNext && list_.size() > first_ + perPage_) {
        first_ += perPage_;
        showPage(screen);
    } else if (id == kPrevious) {
        first_ = first_ > perPage_ ? first_ - perPage_ : 0;
        showPage(screen);
    } else if (const std::uint32_t part = partOfButton(id); part != 0) {
        if (part != part_) {
            part_ = part;
            fill(screen);
        }
    } else {
        // Everyday keeps the open part, the other categories open on full outfits. The original offers
        // tops and bottoms for everyday alone. NeoTS2 offers them wherever custom content has both.
        for (const auto& button : kCategoryButtons) {
            if (id != kFirstCategoryButton + button.number) {
                continue;
            }
            const bool changed = button.category != category_;
            category_ = button.category;
            partsOffered_ = offersEachPart(category_);
            if (category_ != kEveryday) {
                part_ = kBody;
            }
            fill(screen);
            return changed ? Click{Click::Kind::Category, {}, category_, part_} : Click{};
        }
    }
    return {};
}

} // namespace app
