#include "plan_outfit_dialog.hpp"

#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"
#include "game_scroll_bar.hpp"

#include <algorithm>
#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x8C159250;
constexpr std::uint32_t kOk = 0x6CC7318B, kCancel = 0x6CC73195;
constexpr std::uint32_t kTopsTab = 0xECC70000, kBottomsTab = 0xECC70001, kOutfitsTab = 0xECC70002;
constexpr std::uint32_t kSimView = 0x2CC7315A, kRack = 0x1006, kPrevious = 0x1004, kNext = 0x1005, kBar = 0x1008;
constexpr std::uint32_t kPlanTitle = 0xECC000AA, kSuggestTitle = 0xECC000AB;
constexpr std::uint32_t kConstantsTable = 0x0CC73D96;
// The item scripts, which the constants table can name instead: a square one for tops and bottoms,
// a tall one for outfits.
constexpr std::uint32_t kSquareItem = 0x8C159252, kTallItem = 0x8C159253;
// In an item: its picture window, and the button that shows the mark. The picture window's own
// picture, a blue rounded square (square or tall), shows behind the piece's picture.
constexpr std::uint32_t kItemPicture = 0x6, kItemButton = 0x5;
constexpr std::uint32_t kSquareShape = 0xA9B30285, kTallShape = 0xA9B30295;
constexpr std::uint32_t kImages = 0x499DB772, kBarTrack = 0xCF091020, kBarThumb = 0xCF091010;
// Capped so a broken script can't load an unbounded page of items.
constexpr int kMaxRows = 16, kMaxColumns = 16;

std::size_t indexOf(const std::vector<ts2::scenegraph::Link>& list, const std::optional<ts2::scenegraph::Link>& piece) {
    if (piece) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i] == *piece) {
                return i;
            }
        }
    }
    return 0;
}

// A window's place on the screen, in UI units.
std::array<int, 2> placeOf(const ts2::ui::Screen& screen, int window) {
    std::array<int, 2> at{0, 0};
    for (int w = window; w >= 0; w = screen.parent(w)) {
        at[0] += screen.x(w);
        at[1] += screen.y(w);
    }
    return at;
}

} // namespace

ts2::tga::Pixels framedClothingPicture(ts2::tga::Pixels picture, const ts2::tga::Pixels& shape) {
    if (shape.width == 0 || shape.height == 0 || picture.height == 0) {
        return picture;
    }
    const auto across = static_cast<std::uint32_t>(static_cast<std::uint64_t>(picture.height) * shape.width / shape.height);
    if (across > 0 && across < picture.width) {
        picture = ts2::content::placed(picture, across, picture.height, -static_cast<int>((picture.width - across) / 2), 0);
    }
    return ts2::content::masked(ts2::content::scaled(picture, shape.width, shape.height), shape);
}

bool PlanOutfitDialog::open(ts2::ui::Screen& screen, int width, int height, bool suggests) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    suggests_ = suggests;
    for (const auto& [title, shows] : {std::pair{kPlanTitle, !suggests}, std::pair{kSuggestTitle, suggests}}) {
        if (const int window = screen.find(root_, title); window >= 0) {
            screen.setVisible(window, shows);
        }
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    bar_.attach(screen, screen.find(root_, kBar), kImages, kBarTrack, kBarThumb, true);
    return true;
}

void PlanOutfitDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    rack_ = {};
    source_ = {};
    planned_.clear();
    tab_ = Tab::Outfits;
    topPick_ = bottomPick_ = bodyPick_ = 0;
    first_ = 0;
    items_.clear();
    pictures_.clear();
    turn_ = 0;
    turnFrom_.reset();
    turned_ = false;
}

void PlanOutfitDialog::setRack(ts2::ui::Screen& screen, ts2::scene::OutfitRack rack, const std::optional<ts2::scenegraph::Link>& top,
                               const std::optional<ts2::scenegraph::Link>& bottom, const std::optional<ts2::scenegraph::Link>& body,
                               Source source) {
    if (root_ < 0) {
        return;
    }
    rack_ = std::move(rack);
    source_ = std::move(source);
    planned_ = source_.worn;
    topPick_ = indexOf(rack_.tops, top);
    bottomPick_ = indexOf(rack_.bottoms, bottom);
    bodyPick_ = indexOf(rack_.bodies, body);
    const bool separates = !rack_.tops.empty() && !rack_.bottoms.empty();
    for (const std::uint32_t tab : {kTopsTab, kBottomsTab}) {
        if (const int button = screen.find(root_, tab); button >= 0) {
            screen.setEnabled(button, separates);
        }
    }
    if (const int button = screen.find(root_, kOutfitsTab); button >= 0) {
        screen.setEnabled(button, !rack_.bodies.empty());
    }
    if (suggests_) {
        tab_ = Tab::Outfits;
        planned_ = source_.planned ? source_.planned(pick()) : planned_;
        showTab(screen, tab_);
        return;
    }
    showTab(screen, body ? Tab::Outfits : top ? Tab::Tops : Tab::Outfits);
}

const std::vector<ts2::scenegraph::Link>& PlanOutfitDialog::shown() const {
    return tab_ == Tab::Tops ? rack_.tops : tab_ == Tab::Bottoms ? rack_.bottoms : rack_.bodies;
}

std::size_t& PlanOutfitDialog::pickOf(Tab tab) {
    return tab == Tab::Tops ? topPick_ : tab == Tab::Bottoms ? bottomPick_ : bodyPick_;
}

// The open tab decides: a top and bottom on Tops and Bottoms, a body on Outfits. A list with no
// pieces gives none.
ts2::scene::OutfitPick PlanOutfitDialog::pick() const {
    const auto at = [](const std::vector<ts2::scenegraph::Link>& list, std::size_t i) {
        return i < list.size() ? std::optional<ts2::scenegraph::Link>(list[i]) : std::nullopt;
    };
    ts2::scene::OutfitPick p;
    if (tab_ == Tab::Outfits) {
        p.body = at(rack_.bodies, bodyPick_);
    } else {
        p.top = at(rack_.tops, topPick_);
        p.bottom = at(rack_.bottoms, bottomPick_);
    }
    return p;
}

std::vector<ts2::scenegraph::Link> PlanOutfitDialog::picked() const {
    std::vector<ts2::scenegraph::Link> pieces;
    const auto now = pick();
    for (const auto& piece : {now.top, now.body, now.bottom}) {
        if (piece) {
            pieces.push_back(*piece);
        }
    }
    return pieces;
}

void PlanOutfitDialog::markTab(ts2::ui::Screen& screen, Tab tab) {
    for (const auto& [button, t] : {std::pair{kTopsTab, Tab::Tops}, std::pair{kBottomsTab, Tab::Bottoms}, std::pair{kOutfitsTab, Tab::Outfits}}) {
        if (const int w = screen.find(root_, button); w >= 0) {
            screen.setChecked(w, t == tab);
        }
    }
}

// The tab's button shows pressed, and its rack opens on its first page, whichever page its pick is on.
void PlanOutfitDialog::showTab(ts2::ui::Screen& screen, Tab tab) {
    tab_ = tab;
    markTab(screen, tab);
    const auto constants = screen.childTexts(screen.find(root_, kConstantsTable));
    const char* rowsName = tab == Tab::Tops ? "kClothingBinNumTopRows" : tab == Tab::Bottoms ? "kClothingBinNumBottomRows" : "kClothingBinNumBodyRows";
    const char* columnsName =
        tab == Tab::Tops ? "kClothingBinNumTopColumns" : tab == Tab::Bottoms ? "kClothingBinNumBottomColumns" : "kClothingBinNumBodyColumns";
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, rowsName, 3), 1, kMaxRows));
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, columnsName, 2), 1, kMaxColumns));
    first_ = 0;
    showPage(screen);
    showSimView(screen);
}

// As the game lays out its racks: the items touch, the page's columns centred across the rack and its
// rows down it, each slot past the end of the list left empty. The arrows turn a page and hide when
// there is none that way, and the bar shows which page is shown.
void PlanOutfitDialog::showPage(ts2::ui::Screen& screen) {
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    const int rack = screen.find(root_, kRack);
    const auto& list = shown();
    const std::size_t page = rows_ * columns_;
    const bool tall = tab_ == Tab::Outfits;
    if (rack >= 0) {
        const std::size_t last = std::min(list.size(), first_ + page);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, tall ? kTallItem : kSquareItem, 0, 0, rack);
            if (item < 0) {
                continue;
            }
            const int w = screen.width(item), h = screen.height(item);
            const int left = (screen.width(rack) - static_cast<int>(columns_) * w) / 2;
            const int top = (screen.height(rack) - static_cast<int>(rows_) * h) / 2;
            const std::size_t at = i - first_;
            screen.move(item, left + static_cast<int>(at % columns_) * w, top + static_cast<int>(at / columns_) * h);
            items_.push_back(item);
            const auto& piece = list[i];
            auto [kept, drawn] = pictures_.try_emplace({piece.type, piece.group, piece.instance, piece.instanceHigh, tall});
            if (drawn && source_.pictureOf) {
                if (auto picture = source_.pictureOf(piece, tall)) {
                    const auto shape = screen.data().image(kImages, tall ? kTallShape : kSquareShape);
                    kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
                }
            }
            if (kept->second) {
                if (const int window = screen.find(item, kItemPicture); window >= 0) {
                    screen.setImage(window, *kept->second);
                }
            }
            if (const int button = screen.find(item, kItemButton); button >= 0) {
                screen.setChecked(button, i == pickOf(tab_));
            }
        }
    }
    if (const int next = screen.find(root_, kNext); next >= 0) {
        screen.setVisible(next, list.size() > first_ + page);
    }
    if (const int previous = screen.find(root_, kPrevious); previous >= 0) {
        screen.setVisible(previous, first_ != 0);
    }
    const std::size_t pages = (list.size() + page - 1) / page;
    bar_.set(screen, static_cast<int>(pages), 1, static_cast<int>(first_ / page));
}

void PlanOutfitDialog::showSimView(ts2::ui::Screen& screen) {
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !source_.simView || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    turned_ = false;
    if (auto picture = source_.simView(planned_, static_cast<unsigned>(screen.width(view)), static_cast<unsigned>(screen.height(view)), turn_)) {
        screen.setImage(view, std::move(*picture));
    }
}

std::optional<bool> PlanOutfitDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        return true;
    }
    if (id == kCancel) {
        return false;
    }
    const std::size_t page = rows_ * columns_;
    if (id == kTopsTab || id == kBottomsTab || id == kOutfitsTab) {
        // The tab already open keeps its page and what the Sim has on.
        if (const Tab tab = id == kTopsTab ? Tab::Tops : id == kBottomsTab ? Tab::Bottoms : Tab::Outfits; tab == tab_) {
            markTab(screen, tab);
        } else {
            tab_ = tab;
            planned_ = source_.planned ? source_.planned(pick()) : planned_;
            showTab(screen, tab);
        }
    } else if (id == kNext && shown().size() > first_ + page) {
        first_ += page;
        showPage(screen);
    } else if (id == kPrevious) {
        first_ = first_ > page ? first_ - page : 0;
        showPage(screen);
    } else if (id == kItemButton) {
        const auto at = std::find(items_.begin(), items_.end(), screen.parent(window));
        const std::size_t i = first_ + static_cast<std::size_t>(at - items_.begin());
        if (at != items_.end() && i < shown().size()) {
            pickOf(tab_) = i;
            planned_ = source_.planned ? source_.planned(pick()) : planned_;
            showPage(screen);
            showSimView(screen);
        }
    }
    return std::nullopt;
}

bool PlanOutfitDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !screen.visible(view)) {
        return false;
    }
    const auto [vx, vy] = placeOf(screen, view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void PlanOutfitDialog::startTurn(int x) {
    turnFrom_ = x;
}

// The game turns the Sim kUpAxisRotationSpeed (0.01) radians for every unit the pointer moves across.
void PlanOutfitDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        turned_ = true;
    }
}

std::array<int, 2> PlanOutfitDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = placeOf(screen, view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

void PlanOutfitDialog::update(ts2::ui::Screen& screen, bool swings) {
    if (turned_ || swings) {
        showSimView(screen);
    }
}

} // namespace app
