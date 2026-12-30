#include "buy_clothes_dialog.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x8C159251, kSewScript = 0x0BB40009, kTryOnScript = 0x8C159255;
constexpr std::uint32_t kTops = 0xECC70000, kBottoms = 0xECC70001, kBodies = 0xECC70002;
// A college's window has its own toddler, child and teen buttons of the same ids, further left, as it
// shows young adults too.
constexpr std::uint32_t kToddlerButton = 0x200, kFirstAlikeButton = 0x203, kYoungAdultButton = 0x205;
constexpr std::uint32_t kBottomItem = 0x8C159253, kBodyItem = 0x8C159254;
constexpr std::uint32_t kUiText = 0x7FA7DC7C;                                                          // string ids, leakcheck: ok
constexpr std::uint32_t kNothingToWearText = 0x00CA0007, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2;

bool holds(const std::vector<ts2::scenegraph::Link>& list, const ts2::scenegraph::Link& piece) {
    // A search for the key itself doesn't build with Clang on Microsoft's newest library.
    return std::ranges::any_of(list, [&](const auto& k) { return k == piece; });
}

} // namespace

bool BuyClothesDialog::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    if (!openWindow(screen, width, height, source.sewing ? kSewScript : source.tryOn ? kTryOnScript : kScript, std::move(source.goods))) {
        return false;
    }
    source_ = std::move(source);
    part_ = source_.everyday ? Part::Top : Part::Body;
    fillRack();
    tryOn(part_);
    picked();
    startList(screen);
    showAll(screen);
    return true;
}

const std::vector<BuyClothesDialog::Piece>& BuyClothesDialog::offered(Part part) const {
    const auto& clothes = rack_.clothes;
    return part == Part::Top ? clothes.tops : part == Part::Bottom ? clothes.bottoms : clothes.bodies;
}

ShopDialog::Layout BuyClothesDialog::rackLayout() const {
    switch (part_) {
    case Part::Top: return {"kClothingBinNumTopRows", "kClothingBinNumTopColumns", kSquareItem, kSquareShape};
    case Part::Bottom: return {"kClothingBinNumBottomRows", "kClothingBinNumBottomColumns", kBottomItem, kTallShape};
    case Part::Body: break;
    }
    return {"kClothingBinNumBodyRows", "kClothingBinNumBodyColumns", kBodyItem, kTallShape};
}

ShopDialog::Layout BuyClothesDialog::cartLayout() const {
    return {"kShoppingCartNumRows", "kShoppingCartNumColumns", kSquareItem, kSquareShape};
}

void BuyClothesDialog::fillRack() {
    rack_ = source_.rack ? source_.rack(age_, gender_) : Rack{};
    // Outside everyday a lone top or bottom has nothing to go with, and no button to leave it.
    const bool alone = !source_.everyday && (offered(Part::Top).empty() || offered(Part::Bottom).empty());
    if (part_ != Part::Body && (alone || offered(part_).empty())) {
        part_ = Part::Body;
    }
}

bool BuyClothesDialog::sells(std::uint32_t age) {
    constexpr std::uint32_t kFemale = 1, kMale = 2;
    const auto has = [&](std::uint32_t gender) {
        auto [known, fresh] = hasClothes_.try_emplace({age, gender}, false);
        if (fresh && source_.rack) {
            const auto clothes = source_.rack(age, gender).clothes;
            known->second = !clothes.tops.empty() || !clothes.bottoms.empty() || !clothes.bodies.empty();
        }
        return known->second;
    };
    return has(kFemale) || has(kMale);
}

// The rack marks what the figure has on, when its first page shows it. Sewing takes the marked outfit,
// so there it is marked on any page, and so does trying on.
void BuyClothesDialog::pickStart() {
    const auto& list = offered(part_);
    if (const auto worn = worn_.find(part_); worn != worn_.end()) {
        const std::size_t marked = source_.sewing || source_.tryOn ? list.size() : std::min(list.size(), rows_ * columns_);
        const auto end = list.begin() + static_cast<std::ptrdiff_t>(marked);
        if (std::any_of(list.begin(), end, [&](const auto& k) { return k == worn->second; })) {
            rackPick_ = worn->second;
        }
    }
}

// Dresses the figure in the pieces picked for `part`: a top goes with a bottom, a whole outfit alone.
// A part with nothing picked yet takes the first starting piece on the rack. Only the game's everyday
// tops and bottoms have starting pieces, so the other categories fall back to the rack's first one.
// Sewing and trying on fall back for whole outfits too.
void BuyClothesDialog::tryOn(Part part) {
    worn_.clear();
    const auto wear = [&](Part kind) {
        if (const auto picked = picks_.find(kind); picked != picks_.end()) {
            worn_[kind] = picked->second;
            return;
        }
        const auto& list = offered(kind);
        auto first = std::ranges::find_if(list, [&](const Piece& p) { return holds(rack_.starting, p); });
        if (first == list.end() && (source_.tryOn || (!source_.everyday && (kind != Part::Body || source_.sewing)))) {
            first = list.begin();
        }
        if (first != list.end()) {
            worn_[kind] = *first;
            if (kind == part) {
                rackPick_ = *first;
            }
        }
    };
    if (part == Part::Body) {
        wear(Part::Body);
    } else {
        wear(Part::Top);
        wear(Part::Bottom);
    }
}

void BuyClothesDialog::picked() {
    if (rackPick_) {
        picks_[part_] = *rackPick_;
    } else {
        picks_.erase(part_);
    }
    tryOn(part_);
}

void BuyClothesDialog::shopFor(ts2::ui::Screen& screen, std::uint32_t age, std::uint32_t gender) {
    age_ = age;
    gender_ = gender;
    fillRack();
    startList(screen);
    picks_.clear();
    picked();
    showAll(screen);
}

void BuyClothesDialog::showRackButtons(ts2::ui::Screen& screen) {
    const bool mixes = !source_.sewing && !offered(Part::Top).empty() && !offered(Part::Bottom).empty();
    for (const auto& [id, part] : {std::pair{kTops, Part::Top}, std::pair{kBottoms, Part::Bottom}, std::pair{kBodies, Part::Body}}) {
        if (const int window = screen.find(root_, id); window >= 0) {
            screen.setEnabled(window, !offered(part).empty());
            screen.setVisible(window, mixes);
            screen.setChecked(window, part == part_);
        }
    }
    const int page = screen.find(root_, kRackPage);
    const auto children = page >= 0 ? screen.children(page) : std::vector<int>{};
    std::map<std::uint32_t, int> seen;
    for (const int window : children) {
        const std::uint32_t id = screen.id(window);
        if (id == kYoungAdultButton || (id >= kToddlerButton && id < kFirstAlikeButton)) {
            const bool collegeVersion = id == kYoungAdultButton || seen[id]++ > 0;
            screen.setVisible(window, collegeVersion == source_.college);
        }
    }
}

bool BuyClothesDialog::rackButton(ts2::ui::Screen& screen, std::uint32_t id) {
    if (id != kTops && id != kBottoms && id != kBodies) {
        return false;
    }
    part_ = id == kTops ? Part::Top : id == kBottoms ? Part::Bottom : Part::Body;
    openList(screen);
    return true;
}

std::optional<ts2::tga::Pixels> BuyClothesDialog::figure(unsigned width, unsigned height, float turn) {
    std::vector<Piece> worn;
    for (const auto& [part, piece] : worn_) {
        worn.push_back(piece);
    }
    return source_.simView ? source_.simView(age_, gender_, worn, width, height, turn) : std::nullopt;
}

// BUGFIX: the game also lights OK when an age has no outfit to sew, and its script then makes clothes of
// whatever numbers were left in the temps.
// BUGFIX: trying on, the game leaves OK dark for the whole outfit it picks at first until the player
// clicks it.
bool BuyClothesDialog::canAccept() const {
    if (source_.tryOn) {
        return worn_.contains(part_);
    }
    return source_.sewing ? goods_.funds > 0 && rackPick_ : ShopDialog::canAccept();
}

// Paying at once, the buyer is asked first when a top or bottom has nothing to go with. No closes the
// window with nothing bought, as Cancel does.
// BUGFIX: the game closes it as if OK was pressed, so its script still sends the Sim to the register with
// a shopping bag, and fulfills the want for new clothes.
bool BuyClothesDialog::accept(ts2::ui::Screen& screen) {
    if (source_.sewing) {
        if (rackPick_) {
            answer_ = std::vector{*rackPick_};
        }
        return true;
    }
    if (source_.tryOn) {
        std::vector<Piece> worn;
        for (const auto& [part, piece] : worn_) {
            worn.push_back(piece);
        }
        answer_ = std::move(worn);
        return true;
    }
    if (source_.makesOutfits && !source_.makesOutfits(cart_)) {
        auto& data = screen.data();
        ask_.open(screen, screen.size()[0], screen.size()[1], "", data.text(kUiText, kNothingToWearText),
                  {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}});
        return false;
    }
    return ShopDialog::accept(screen);
}

std::optional<bool> BuyClothesDialog::questionClicked(ts2::ui::Screen& screen, int window) {
    const auto button = ask_.clicked(screen, window);
    if (!button) {
        return std::nullopt;
    }
    ask_.close(screen);
    answer_ = *button == kYes ? Answer(sortedCart()) : std::nullopt;
    return true;
}

} // namespace app
