#include "shop_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <tuple>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kRackTab = 0x8CCD0000, kCartTab = 0x8CCD0001;
constexpr std::uint32_t kAdd = 0xECCDF663, kRemove = 0x6CCDF7D7;
constexpr std::uint32_t kItemsText = 0xCCCDF42D, kTotalText = 0xACCDF819;
constexpr std::uint32_t kStock = 0x507F4B5F, kStockText = 0x507F4B5E, kStockBar = 0x3;
constexpr std::uint32_t kList = 0x1006, kPrevious = 0x1004, kNext = 0x1005, kBar = 0x1008;
// The age buttons with their age flags, and the gender buttons.
constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 6> kAges{{{0x200, 1}, {0x201, 2}, {0x202, 4}, {0x203, 8}, {0x204, 0x10}, {0x205, 0x40}}};
constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 2> kGenders{{{0x400, 1}, {0x401, 2}}};
constexpr std::uint32_t kInCartMark = 0x7, kOwnedMark = 0x8, kDownloadedMark = 0x100, kPackLogo = 0x102;
constexpr std::uint32_t kImages = 0x499DB772, kBarTrack = 0xCF091020, kBarThumb = 0xCF091010, kPackLogos = 0xABBB0000;
constexpr std::uint32_t kStockFill = 0x8E900040, kStockGradient = 0x8E900055;
// Capped so a broken script can't load an unbounded page of items.
constexpr int kMaxRows = 16, kMaxColumns = 16, kMaxGap = 256;

auto keyOf(const ts2::scenegraph::Link& k) {
    return std::tie(k.type, k.group, k.instance, k.instanceHigh);
}

bool holds(const std::vector<ts2::scenegraph::Link>& list, const ts2::scenegraph::Link& piece) {
    // A search for the key itself doesn't build with Clang on Microsoft's newest library.
    return std::ranges::any_of(list, [&](const auto& k) { return k == piece; });
}

std::vector<ts2::scenegraph::Link> inKeyOrder(std::vector<ts2::scenegraph::Link> list) {
    std::ranges::sort(list, [](const auto& a, const auto& b) { return keyOf(a) < keyOf(b); });
    return list;
}

} // namespace

const ShopDialog::Controls& ShopDialog::controls() const {
    static constexpr Controls kControls{};
    return kControls;
}

int ShopDialog::listWindow(const ts2::ui::Screen& screen, bool cart) const {
    return screen.find(root_, cart ? controls().cartList : rackList());
}

std::optional<ShopDialog::Piece> ShopDialog::firstMarked() const {
    if (!cartTab_) {
        return rackPick_;
    }
    const auto it = std::ranges::find_if(cart_, [&](const Piece& piece) { return holds(cartPicks_, piece); });
    return it != cart_.end() ? std::optional(*it) : std::nullopt;
}

// Leaves the lists and the figure to the window itself, which fills its rack first.
bool ShopDialog::openWindow(ts2::ui::Screen& screen, int width, int height, std::uint32_t script, Goods goods) {
    close(screen);
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    script_ = script;
    goods_ = std::move(goods);
    width_ = width;
    height_ = height;
    age_ = goods_.age;
    gender_ = goods_.gender;
    cart_ = goods_.cart;
    for (const auto& [text, window] : {std::pair{&itemsText_, kItemsText}, std::pair{&totalText_, kTotalText}}) {
        if (const int w = screen.find(root_, window); w >= 0) {
            *text = screen.text(w);
        }
    }
    stockFill_ = screen.data().image(kImages, kStockFill).value_or(ts2::tga::Pixels{});
    stockGradient_ = screen.data().image(kImages, kStockGradient).value_or(ts2::tga::Pixels{});
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, script_);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    for (std::size_t i = 0; i < bars_.size(); ++i) {
        bars_[i].attach(screen, screen.find(listWindow(screen, i == 1), kBar), kImages, kBarTrack, kBarThumb, true);
    }
    return true;
}

void ShopDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    closeQuestion(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    forget();
}

bool ShopDialog::inCart(const Piece& piece) const {
    return holds(cart_, piece);
}

// A rack's stock counts only what was taken since the window opened.
bool ShopDialog::canAdd() const {
    const auto taken = static_cast<std::int64_t>(cart_.size()) - static_cast<std::int64_t>(goods_.cart.size());
    return rackPick_ && !inCart(*rackPick_) && !(goods_.owned && goods_.owned(*rackPick_)) && (goods_.mostStock <= 0 || taken < goods_.stock);
}

bool ShopDialog::changed() const {
    return sortedCart() != inKeyOrder(goods_.cart);
}

std::int64_t ShopDialog::total() const {
    return std::int64_t{goods_.price} * static_cast<std::int64_t>(cart_.size());
}

std::vector<ShopDialog::Piece> ShopDialog::sortedCart() const {
    return inKeyOrder(cart_);
}

// A list opens on its first page.
void ShopDialog::startList(ts2::ui::Screen& screen) {
    setPageSize(screen);
    first() = 0;
    if (cartTab_) {
        cartPicks_.clear();
        return;
    }
    rackPick_.reset();
    pickStart();
}

// How many pieces a page of the open list holds.
void ShopDialog::setPageSize(const ts2::ui::Screen& screen) {
    const auto constants = screen.childTexts(screen.find(controls().ownConstants ? listWindow(screen, cartTab_) : root_, controls().constants));
    const Layout layout = cartTab_ ? cartLayout() : rackLayout();
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, layout.rows, 2), 1, kMaxRows));
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, layout.columns, 3), 1, kMaxColumns));
    gapX_ = std::clamp(ts2::ui::Screen::constantOf(constants, layout.gapX, 0), 0, kMaxGap);
    gapY_ = std::clamp(ts2::ui::Screen::constantOf(constants, layout.gapY, 0), 0, kMaxGap);
}

void ShopDialog::openList(ts2::ui::Screen& screen) {
    startList(screen);
    showList(screen);
    showButtons(screen);
}

void ShopDialog::showAll(ts2::ui::Screen& screen) {
    showAges(screen);
    showList(screen);
    showButtons(screen);
    showSimView(screen);
}

// The page's columns are centred across the list and its rows down it. The arrows hide when there is no
// page that way.
void ShopDialog::showList(ts2::ui::Screen& screen) {
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    setPageSize(screen);
    const Layout layout = cartTab_ ? cartLayout() : rackLayout();
    const int pageWindow = listWindow(screen, cartTab_);
    const int window = screen.find(pageWindow, kList);
    const auto& list = shown();
    const std::size_t page = rows_ * columns_;
    while (first() != 0 && first() >= list.size()) {
        first() -= page;
    }
    const std::size_t begin = first(), end = std::min(list.size(), begin + page);
    for (std::size_t i = begin; window >= 0 && i < end; ++i) {
        const int item = screen.load(kScripts, layout.item, 0, 0, window);
        if (item < 0) {
            break;
        }
        const int w = screen.width(item), h = screen.height(item);
        const auto at = static_cast<int>(i - begin), columns = static_cast<int>(columns_), rows = static_cast<int>(rows_);
        const int left = (screen.width(window) - columns * (w + gapX_) + gapX_) / 2, top = (screen.height(window) - rows * (h + gapY_) + gapY_) / 2;
        screen.move(item, left + at % columns * (w + gapX_), top + at / columns * (h + gapY_));
        items_.push_back(item);
        showItem(screen, item, list[i], layout.shape);
    }
    screen.setVisible(screen.find(pageWindow, kNext), list.size() > begin + page);
    screen.setVisible(screen.find(pageWindow, kPrevious), begin != 0);
    bars_[cartTab_ ? 1 : 0].set(screen, static_cast<int>((list.size() + page - 1) / page), 1, static_cast<int>(begin / page));
}

void ShopDialog::showItem(ts2::ui::Screen& screen, int item, const Piece& piece, std::uint32_t shape) {
    auto [kept, fresh] = pictures_.try_emplace({piece.type, piece.group, piece.instance, piece.instanceHigh});
    if (fresh && goods_.pictureOf) {
        kept->second = goods_.pictureOf(piece);
    }
    if (kept->second) {
        const auto cut = screen.data().image(kImages, shape);
        if (const int picture = screen.find(item, controls().itemPicture); picture >= 0) {
            screen.setImage(picture, cut ? framedClothingPicture(*kept->second, *cut) : *kept->second);
        }
    }
    const auto mark = [&](std::uint32_t id, bool shows) {
        if (const int window = screen.find(item, id); window >= 0) {
            screen.setVisible(window, shows);
        }
    };
    mark(kInCartMark, inCart(piece));
    mark(kOwnedMark, goods_.owned && goods_.owned(piece));
    mark(kDownloadedMark, goods_.downloaded && goods_.downloaded(piece));
    constexpr std::uint32_t kBaseGame = 1, kNoPack = 0xFFFF;
    const std::uint32_t product = goods_.product ? goods_.product(piece) : kNoPack;
    const int logo = screen.find(item, kPackLogo);
    mark(kPackLogo, logo >= 0 && product > kBaseGame && product != kNoPack && screen.setImage(logo, kImages, kPackLogos + product - 1));
    if (const int button = screen.find(item, controls().itemButton); button >= 0) {
        screen.setChecked(button, cartTab_ ? holds(cartPicks_, piece) : rackPick_ == piece);
    }
}

void ShopDialog::showAges(ts2::ui::Screen& screen) {
    const int page = screen.find(root_, kRackPage);
    const auto children = page >= 0 ? screen.children(page) : std::vector<int>{};
    for (const int window : children) {
        const std::uint32_t id = screen.id(window);
        if (const auto age = std::ranges::find(kAges, id, &std::pair<std::uint32_t, std::uint32_t>::first); age != kAges.end()) {
            screen.setEnabled(window, sells(age->second));
            screen.setChecked(window, age->second == age_);
        } else if (const auto gender = std::ranges::find(kGenders, id, &std::pair<std::uint32_t, std::uint32_t>::first); gender != kGenders.end()) {
            screen.setChecked(window, gender->second == gender_);
        }
    }
}

void ShopDialog::showButtons(ts2::ui::Screen& screen) {
    const auto enable = [&](std::uint32_t id, bool on) {
        if (const int window = screen.find(root_, id); window >= 0) {
            screen.setEnabled(window, on);
        }
    };
    showRackButtons(screen);
    for (const auto& [tab, page, cart] : {std::tuple{kRackTab, controls().rackPage, false}, std::tuple{kCartTab, controls().cartPage, true}}) {
        screen.setChecked(screen.find(root_, tab), cart == cartTab_);
        screen.setVisible(screen.find(root_, page), cart == cartTab_);
    }
    enable(controls().ok, canAccept());
    enable(kAdd, canAdd());
    enable(kRemove, !cartPicks_.empty());
    const auto write = [&](std::uint32_t id, const std::string& pattern, const std::string& value) {
        if (const int window = screen.find(root_, id); window >= 0) {
            screen.setText(window, ts2::content::formatted(pattern, {value}));
        }
    };
    write(kItemsText, itemsText_, ts2::content::groupedNumber(static_cast<std::int64_t>(cart_.size())));
    write(kTotalText, totalText_, ts2::content::moneyText(total()));
    showStock(screen);
}

void ShopDialog::showStock(ts2::ui::Screen& screen) {
    const int stock = screen.find(root_, kStock);
    if (stock < 0) {
        return;
    }
    screen.setVisible(stock, goods_.mostStock > 0);
    if (goods_.mostStock <= 0) {
        return;
    }
    const int left = goods_.stock - static_cast<int>(cart_.size()) + static_cast<int>(goods_.cart.size());
    screen.setText(screen.find(stock, kStockText), ts2::content::groupedNumber(left));
    if (const int bar = screen.find(stock, kStockBar); bar >= 0 && stockGradient_.width > 0) {
        const int column = ts2::content::meterRow(left, 0, goods_.mostStock, static_cast<int>(stockGradient_.width));
        screen.setImage(bar, ts2::content::paintColumns(stockFill_, stockGradient_, column));
    }
}

void ShopDialog::showSimView(ts2::ui::Screen& screen) {
    const int view = root_ >= 0 && controls().simView ? screen.find(root_, *controls().simView) : -1;
    if (view < 0 || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    turned_ = false;
    if (auto picture = figure(static_cast<unsigned>(screen.width(view)), static_cast<unsigned>(screen.height(view)), turn_)) {
        screen.setImage(view, std::move(*picture), true);
    }
}

// A rack item is marked alone and tried on. A cart item's mark is put on and taken off by itself.
bool ShopDialog::itemClicked(ts2::ui::Screen& screen, int window) {
    const auto at = std::ranges::find(items_, screen.parent(window));
    const std::size_t i = first() + static_cast<std::size_t>(at - items_.begin());
    if (at == items_.end() || i >= shown().size()) {
        return false;
    }
    const Piece piece = shown()[i];
    if (!cartTab_) {
        rackPick_ = piece;
        picked();
        showSimView(screen);
    } else if (std::erase_if(cartPicks_, [&](const auto& k) { return k == piece; }) == 0) {
        cartPicks_.push_back(piece);
    }
    return true;
}

void ShopDialog::addToCart(ts2::ui::Screen& screen) {
    if (canAdd()) {
        cart_.push_back(*rackPick_);
        added();
        showList(screen);
        showButtons(screen);
    }
}

bool ShopDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0 || asking()) {
        return false;
    }
    auto& bar = bars_[cartTab_ ? 1 : 0];
    const bool hit = e.type == ts2::platform::Event::Type::MouseDown && bar.hit(screen, x, y) != GameScrollBar::Part::None;
    if (bar.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        turnPage(screen);
    }
    return hit || bar.holdsMouse();
}

void ShopDialog::turnPage(ts2::ui::Screen& screen) {
    first() = static_cast<std::size_t>(std::max(bars_[cartTab_ ? 1 : 0].value(), 0)) * rows_ * columns_;
    showList(screen);
}

void ShopDialog::removeFromCart(ts2::ui::Screen& screen) {
    std::erase_if(cart_, [&](const Piece& piece) { return holds(cartPicks_, piece); });
    openList(screen);
}

// The game lets nobody spend their last simoleon here.
bool ShopDialog::canAccept() const {
    return total() < goods_.funds && changed();
}

bool ShopDialog::accept(ts2::ui::Screen&) {
    answer_ = sortedCart();
    return true;
}

std::optional<bool> ShopDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    if (asking()) {
        return questionClicked(screen, window);
    }
    const std::uint32_t id = screen.id(window);
    const std::size_t page = rows_ * columns_;
    if (id == controls().ok) {
        return accept(screen) ? std::optional(true) : std::nullopt;
    }
    if (id == controls().cancel) {
        return true;
    }
    if (id == controls().itemButton) {
        if (itemClicked(screen, window)) {
            showList(screen);
            showButtons(screen);
        }
        return std::nullopt;
    }
    switch (id) {
    case kAdd: addToCart(screen); return std::nullopt;
    case kRemove: removeFromCart(screen); return std::nullopt;
    case kRackTab:
    case kCartTab:
        cartTab_ = id == kCartTab;
        openList(screen);
        return std::nullopt;
    case kNext:
        if (shown().size() > first() + page) {
            first() += page;
            showList(screen);
        }
        return std::nullopt;
    case kPrevious:
        first() = first() > page ? first() - page : 0;
        showList(screen);
        return std::nullopt;
    default: break;
    }
    if (rackButton(screen, id)) {
        return std::nullopt;
    }
    if (const auto age = std::ranges::find(kAges, id, &std::pair<std::uint32_t, std::uint32_t>::first); age != kAges.end()) {
        shopFor(screen, age->second, gender_);
    } else if (const auto gender = std::ranges::find(kGenders, id, &std::pair<std::uint32_t, std::uint32_t>::first); gender != kGenders.end()) {
        shopFor(screen, age_, gender->second);
    }
    return std::nullopt;
}

bool ShopDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 && !asking() && controls().simView ? screen.find(root_, *controls().simView) : -1;
    if (view < 0) {
        return false;
    }
    const auto [vx, vy] = screen.position(view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void ShopDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        turned_ = true;
    }
}

std::array<int, 2> ShopDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 && controls().simView ? screen.find(root_, *controls().simView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = screen.position(view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

void ShopDialog::update(ts2::ui::Screen& screen, bool swings) {
    if (root_ >= 0 && bars_[cartTab_ ? 1 : 0].tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        turnPage(screen);
    }
    if (root_ >= 0 && (turned_ || swings)) {
        showSimView(screen);
    }
}

} // namespace app
