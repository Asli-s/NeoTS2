#include "create_sim_head_bin.hpp"

#include "overlay_rows.hpp"
#include "pack_marks.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x4011, kPrevious = 0x4008, kNext = 0x4009, kBar = 0xEC8D06FF;
constexpr std::uint32_t kBarTrack = 0xCA200405, kBarThumb = 0xCA200400;
constexpr std::uint32_t kItemPicture = 0x6, kItemButton = 0x5;

} // namespace

void CreateSimHeadBin::attach(ts2::ui::Screen& screen, int page, Defaults defaults) {
    detach();
    page_ = page;
    if (page_ >= 0) {
        bar_.attach(screen, screen.find(page_, kBar), kImages, kBarTrack, kBarThumb, true);
        auto constants = screen.childTexts(page_);
        for (const int child : screen.children(page_)) {
            const auto table = screen.childTexts(child);
            constants.insert(constants.end(), table.begin(), table.end());
        }
        std::tie(columns_, perPage_) =
            scriptGridSize(constants, "kCASBinGridNumColumns", "kCASBinGridNumPerPage", defaults.columns, defaults.perPage);
        options_ = defaults;
        options_.itemScript = tableNumber(constants, "kCASBinThumbnailScriptId", defaults.itemScript);
    }
}

void CreateSimHeadBin::detach() {
    page_ = -1;
    source_ = {};
    items_.clear();
    itemNames_.clear();
    renamed_.clear();
    pictures_.clear();
    first_ = 0;
    bar_ = {};
}

void CreateSimHeadBin::setSim(ts2::ui::Screen& screen, Source source, bool listsChanged) {
    if (page_ < 0) {
        return;
    }
    if (listsChanged) {
        leaveNames(screen);
        itemNames_.clear();
        source_ = std::move(source);
        pictures_.clear();
        if (screen.visible(page_)) {
            open(screen);
        }
    } else if (screen.visible(page_)) {
        showPage(screen);
    }
}

void CreateSimHeadBin::setHeads(ts2::ui::Screen& screen, std::vector<std::string> heads, std::vector<bool> downloaded,
                                std::vector<std::uint32_t> products) {
    source_.heads = std::move(heads);
    source_.downloaded = std::move(downloaded);
    source_.products = std::move(products);
    if (page_ >= 0 && screen.visible(page_)) {
        open(screen);
    }
}

void CreateSimHeadBin::open(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    first_ = 0;
    showPage(screen);
}

void CreateSimHeadBin::showPage(ts2::ui::Screen& screen) {
    leaveNames(screen);
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    itemNames_.clear();
    const std::string worn = source_.worn ? source_.worn() : std::string();
    const auto& heads = source_.heads;
    if (const int grid = screen.find(page_, kGrid); grid >= 0) {
        const std::size_t last = std::min(heads.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, options_.itemScript, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * screen.width(item), static_cast<int>(at / columns_) * screen.height(item));
            items_.push_back(item);
            if (!options_.drawsLater) {
                drawPicture(screen, i);
            }
            showPicture(screen, i);
            if (const int button = screen.find(item, kItemButton); button >= 0) {
                screen.setChecked(button, heads[i] == worn);
                if (i < source_.names.size()) {
                    if (options_.itemName != 0) {
                        ItemName& name = itemNames_.emplace_back();
                        name.head = heads[i];
                        name.box.attach(screen, item, screen.find(item, options_.itemName), options_.nameLetters);
                        name.box.endOnReturn();
                        name.box.setName(screen, source_.names[i]);
                        name.shown = name.box.name();
                    } else {
                        screen.setTip(button, source_.names[i]);
                    }
                }
            }
            if (i < source_.products.size()) {
                showPackMarks(screen, item, source_.products[i]);
            }
            if (options_.marksDownloaded) {
                constexpr std::uint32_t kCustomContentMark = 0x100, kStandInPicture = 0x3;
                screen.setVisible(screen.find(item, kCustomContentMark), i < source_.downloaded.size() && source_.downloaded[i]);
                const auto kept = pictures_.find(heads[i]);
                screen.setVisible(screen.find(item, kStandInPicture), kept == pictures_.end() || !kept->second);
            }
        }
    }
    // The delete button shows only while the Sim has a head from Downloads.
    const auto wornAt = std::find(heads.begin(), heads.end(), worn);
    const auto at = static_cast<std::size_t>(wornAt - heads.begin());
    screen.setVisible(screen.find(page_, kDeleteCustomButton), wornAt != heads.end() && at < source_.downloaded.size() && source_.downloaded[at]);
    screen.setVisible(screen.find(page_, kNext), heads.size() > first_ + perPage_);
    screen.setVisible(screen.find(page_, kPrevious), first_ != 0);
    bar_.set(screen, static_cast<int>((heads.size() + perPage_ - 1) / perPage_), 1, static_cast<int>(first_ / perPage_));
}

void CreateSimHeadBin::drawPicture(ts2::ui::Screen& screen, std::size_t head) {
    auto [kept, isNew] = pictures_.try_emplace(source_.heads[head]);
    if (!isNew || !source_.pictureOf) {
        return;
    }
    if (auto picture = source_.pictureOf(head)) {
        const auto shape = screen.data().image(kImages, options_.itemShape);
        kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
    }
}

void CreateSimHeadBin::showPicture(ts2::ui::Screen& screen, std::size_t head) {
    const auto kept = pictures_.find(source_.heads[head]);
    const int window = screen.find(items_[head - first_], kItemPicture);
    if (window >= 0 && kept != pictures_.end() && kept->second) {
        screen.setImage(window, *kept->second);
    }
}

void CreateSimHeadBin::showBarPage(ts2::ui::Screen& screen) {
    first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
    showPage(screen);
}

bool CreateSimHeadBin::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (page_ < 0 || !screen.visible(page_)) {
        return false;
    }
    const bool on = e.type == ts2::platform::Event::Type::MouseDown && bar_.hit(screen, x, y) != GameScrollBar::Part::None;
    if (bar_.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        showBarPage(screen);
    }
    return on || bar_.holdsMouse();
}

void CreateSimHeadBin::tick(ts2::ui::Screen& screen) {
    if (page_ < 0 || !screen.visible(page_)) {
        return;
    }
    if (bar_.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        showBarPage(screen);
    }
    if (!options_.drawsLater) {
        return;
    }
    for (std::size_t i = first_; i < first_ + items_.size() && i < source_.heads.size(); ++i) {
        if (!pictures_.contains(source_.heads[i])) {
            drawPicture(screen, i);
            showPicture(screen, i);
            return;
        }
    }
}

std::optional<std::size_t> CreateSimHeadBin::toDelete(const ts2::ui::Screen& screen, int window) const {
    if (page_ < 0 || !screen.visible(page_) || screen.find(page_, kDeleteCustomButton) != window) {
        return std::nullopt;
    }
    return picked();
}

std::optional<std::size_t> CreateSimHeadBin::picked() const {
    if (!source_.worn) {
        return std::nullopt;
    }
    const auto at = std::find(source_.heads.begin(), source_.heads.end(), source_.worn());
    return at != source_.heads.end() ? std::optional(static_cast<std::size_t>(at - source_.heads.begin())) : std::nullopt;
}

void CreateSimHeadBin::remove(ts2::ui::Screen& screen, std::size_t head) {
    if (head >= source_.heads.size()) {
        return;
    }
    const auto place = static_cast<std::ptrdiff_t>(head);
    source_.heads.erase(source_.heads.begin() + place);
    if (head < source_.downloaded.size()) {
        source_.downloaded.erase(source_.downloaded.begin() + place);
    }
    if (head < source_.products.size()) {
        source_.products.erase(source_.products.begin() + place);
    }
    if (head < source_.names.size()) {
        source_.names.erase(source_.names.begin() + place);
    }
    if (first_ >= source_.heads.size()) {
        first_ = first_ > perPage_ ? first_ - perPage_ : 0;
    }
    if (page_ >= 0 && screen.visible(page_)) {
        showPage(screen);
    }
}

std::vector<NameBox*> CreateSimHeadBin::nameBoxes() {
    std::vector<NameBox*> boxes;
    for (ItemName& name : itemNames_) {
        boxes.push_back(&name.box);
    }
    return boxes;
}

void CreateSimHeadBin::keepNames(bool typing) {
    for (ItemName& name : itemNames_) {
        if ((!typing && name.box.focused()) || name.box.name() == name.shown) {
            continue;
        }
        name.shown = name.box.name();
        const auto at = static_cast<std::size_t>(std::ranges::find(source_.heads, name.head) - source_.heads.begin());
        if (at < source_.names.size()) {
            source_.names[at] = name.shown;
        }
        renamed_.emplace_back(name.head, name.shown);
    }
}

void CreateSimHeadBin::leaveNames(ts2::ui::Screen& screen) {
    for (ItemName& name : itemNames_) {
        name.box.unfocus(screen);
    }
    keepNames(true);
}

std::optional<std::pair<std::string, std::string>> CreateSimHeadBin::takeRenamed(bool typing) {
    keepNames(typing);
    if (renamed_.empty()) {
        return std::nullopt;
    }
    auto first = std::move(renamed_.front());
    renamed_.erase(renamed_.begin());
    return first;
}

void CreateSimHeadBin::setItemName(ts2::ui::Screen& screen, const std::string& head, const std::string& name) {
    const auto at = static_cast<std::size_t>(std::ranges::find(source_.heads, head) - source_.heads.begin());
    if (at < source_.names.size()) {
        source_.names[at] = name;
    }
    if (const auto item = std::ranges::find(itemNames_, head, &ItemName::head); item != itemNames_.end()) {
        item->box.setName(screen, name);
        item->shown = item->box.name();
    }
}

std::optional<std::size_t> CreateSimHeadBin::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0 || !screen.visible(page_)) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kItemButton) {
        const auto at = std::find(items_.begin(), items_.end(), screen.parent(window));
        const std::size_t i = first_ + static_cast<std::size_t>(at - items_.begin());
        if (at == items_.end() || i >= source_.heads.size()) {
            return std::nullopt;
        }
        if (!options_.takesAgain && source_.worn && source_.heads[i] == source_.worn()) {
            showPage(screen);
            return std::nullopt;
        }
        return i;
    }
    if (screen.find(page_, id) != window) {
        return std::nullopt;
    }
    if (id == kNext && source_.heads.size() > first_ + perPage_) {
        first_ += perPage_;
        showPage(screen);
    } else if (id == kPrevious) {
        first_ = first_ > perPage_ ? first_ - perPage_ : 0;
        showPage(screen);
    }
    return std::nullopt;
}

} // namespace app
