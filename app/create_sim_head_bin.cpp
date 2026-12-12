#include "create_sim_head_bin.hpp"

#include "overlay_rows.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x4011, kPrevious = 0x4008, kNext = 0x4009, kBar = 0xEC8D06FF;
constexpr std::uint32_t kBarTrack = 0xCF091020, kBarThumb = 0xCF091010;
constexpr std::uint32_t kItemPicture = 0x6, kItemButton = 0x5, kItemShape = 0xCA200705;
constexpr std::uint32_t kHeadItem = 0xCB980E53;

} // namespace

void CreateSimHeadBin::attach(ts2::ui::Screen& screen, int page) {
    detach();
    page_ = page;
    if (page_ >= 0) {
        bar_.attach(screen, screen.find(page_, kBar), kImages, kBarTrack, kBarThumb, true);
        const auto constants = screen.childTexts(page_);
        std::tie(columns_, perPage_) = scriptGridSize(constants, "kCASBinGridNumColumns", "kCASBinGridNumPerPage", 3, 9);
        itemScript_ = tableNumber(constants, "kCASBinThumbnailScriptId", kHeadItem);
    }
}

void CreateSimHeadBin::detach() {
    page_ = -1;
    source_ = {};
    items_.clear();
    pictures_.clear();
    first_ = 0;
    bar_ = {};
}

void CreateSimHeadBin::setSim(ts2::ui::Screen& screen, Source source, bool listsChanged) {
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

void CreateSimHeadBin::open(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    first_ = 0;
    showPage(screen);
}

void CreateSimHeadBin::showPage(ts2::ui::Screen& screen) {
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    const std::string worn = source_.worn ? source_.worn() : std::string();
    const auto& heads = source_.heads;
    if (const int grid = screen.find(page_, kGrid); grid >= 0) {
        const auto shape = screen.data().image(kImages, kItemShape);
        const std::size_t last = std::min(heads.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, itemScript_, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * screen.width(item), static_cast<int>(at / columns_) * screen.height(item));
            items_.push_back(item);
            auto [kept, drawn] = pictures_.try_emplace(heads[i]);
            if (drawn && source_.pictureOf) {
                if (auto picture = source_.pictureOf(i)) {
                    kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
                }
            }
            if (const int window = screen.find(item, kItemPicture); window >= 0 && kept->second) {
                screen.setImage(window, *kept->second);
            }
            if (const int button = screen.find(item, kItemButton); button >= 0) {
                screen.setChecked(button, heads[i] == worn);
            }
        }
    }
    // The delete button shows only while the Sim has a head from Downloads.
    constexpr std::uint32_t kDeleteButton = 0x2CFD6FDC;
    const auto wornAt = std::find(heads.begin(), heads.end(), worn);
    const auto at = static_cast<std::size_t>(wornAt - heads.begin());
    screen.setVisible(screen.find(page_, kDeleteButton), wornAt != heads.end() && at < source_.downloaded.size() && source_.downloaded[at]);
    screen.setVisible(screen.find(page_, kNext), heads.size() > first_ + perPage_);
    screen.setVisible(screen.find(page_, kPrevious), first_ != 0);
    bar_.set(screen, static_cast<int>((heads.size() + perPage_ - 1) / perPage_), 1, static_cast<int>(first_ / perPage_));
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
        if (source_.worn && source_.heads[i] == source_.worn()) {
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
