#include "collection_windows.hpp"

#include "diag/log.hpp"
#include "scene/buy_collections.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <iterator>
#include <utility>

namespace app {

namespace {

namespace pf = ts2::platform;
using ts2::scene::CollectionMove;

constexpr std::uint32_t kScripts = 0xA99D8A11, kMakeScript = 0xFEED3000, kMakeCreateSimScript = 0x8CABEAEF, kOrganizeScript = 0xFEED3001, kChooseScript = 0x8CABEAEC;
constexpr std::uint32_t kPage = 0xA3, kCancel = 0xA1, kAccept = 0xA2;

constexpr std::uint32_t kNameEdit = 1, kHomes = 0xB1, kCommunity = 0xB2;
constexpr std::size_t kNameCharacters = 36;

constexpr std::uint32_t kItemsHeader = 0x10000001, kCollectionsHeader = 0x10000002, kOrganizePage = 0x100000A3, kOrganizeAccept = 0x100000A2;
struct MoveButton {
    std::uint32_t button;
    CollectionMove move;
    pf::Key key;
};
constexpr MoveButton kMoves[] = {{0x100000C1, CollectionMove::Earlier, pf::Key::Left},
                                 {0x100000C2, CollectionMove::Later, pf::Key::Right},
                                 {0x100000C3, CollectionMove::ToFront, pf::Key::Up},
                                 {0x100000C4, CollectionMove::ToBack, pf::Key::Down}};

constexpr std::uint32_t kNew = 0xF001, kDelete = 0xF002;

std::uint64_t now() {
    return pf::ticksNs() / 1'000'000;
}

void pageMouse(CollectionPage& page, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (e.type == Type::MouseMotion) {
        page.mouseAt(x, y);
    } else if ((e.type == Type::MouseDown || e.type == Type::MouseUp) && e.button == pf::MouseButton::Left) {
        page.mouseButton(x, y, e.type == Type::MouseDown);
    }
}

} // namespace

std::uint64_t collectionId(const ts2::scene::BuyCollection& collection) {
    const auto& key = collection.collection.key;
    return static_cast<std::uint64_t>(key.group) << 32 | key.instance;
}

CollectionPage::Entry collectionEntry(const ts2::scene::BuyCollection& c) {
    return {collectionId(c), c.collection.kind, c.name, c.icon, true};
}

bool changeCollections(const char* what, const std::function<void()>& change) {
    try {
        change();
        return true;
    } catch (const std::exception& e) {
        ts2::diag::warning(std::format("collections: {}: {}", what, e.what()));
        return false;
    }
}

std::vector<ts2::tga::Pixels> collectionIcons(ts2::ui::Screen& screen, const std::filesystem::path& folder) {
    constexpr std::uint32_t kIcons = 0x0DBE5391;
    auto icons = screen.data().sharedImages(kIcons);
    std::ranges::move(ts2::scene::playerCollectionIcons(folder / "Icons"), std::back_inserter(icons));
    return icons;
}

bool CollectionWindow::openScript(ts2::ui::Screen& screen, std::uint32_t script) {
    closeScript();
    const int root = screen.load(kScripts, script, 0, 0);
    if (root < 0) {
        return false;
    }
    screen_ = &screen;
    root_ = root;
    modalBefore_ = screen.modal();
    const auto [width, height] = screen.size();
    screen.move(root, (width - screen.width(root)) / 2, (height - screen.height(root)) / 2);
    screen.raise(root);
    screen.setModal(root);
    return true;
}

void CollectionWindow::closeScript() {
    if (root_ >= 0) {
        screen_->remove(root_);
        screen_->setModal(modalBefore_);
        root_ = modalBefore_ = -1;
    }
}

int CollectionWindow::own(std::uint32_t id) const {
    for (const int child : screen_->children(root_)) {
        if (screen_->id(child) == id) {
            return child;
        }
    }
    return -1;
}

std::uint32_t CollectionWindow::ownId(int window) const {
    return screen_->parent(window) == root_ ? screen_->id(window) : 0;
}

bool MakeCollectionWindow::open(ts2::ui::Screen& screen, const std::string& name, std::uint32_t kind, const std::vector<ts2::tga::Pixels>& icons) {
    close();
    const bool buyMode = (kind & (ts2::scene::kHomeCollection | ts2::scene::kCommunityCollection)) != 0;
    if (!openScript(screen, buyMode ? kMakeScript : kMakeCreateSimScript)) {
        ts2::diag::warnOnce("collections: the window that makes one is missing");
        return false;
    }
    hasIcon_ = !name.empty();
    kind_ = kind;
    icons_.attach(screen, root_, {.columns = 5, .rows = 2});
    std::vector<CollectionPage::Entry> entries;
    for (const auto& icon : icons) {
        entries.push_back({.id = entries.size(), .icon = icon});
    }
    icons_.setEntries(std::move(entries));
    const int frame = own(kPage);
    name_.attach(screen, frame, screen.find(frame, kNameEdit), kNameCharacters);
    if (name.empty()) {
        name_.focus(screen);
        pf::startTextInput();
    } else {
        name_.setName(screen, name);
    }
    showKind();
    showAccept();
    return true;
}

void MakeCollectionWindow::close() {
    if (isOpen()) {
        name_.unfocus(*screen_);
        pf::stopTextInput();
        name_ = {};
        icons_ = {};
        closeScript();
    }
}

void MakeCollectionWindow::showKind() {
    screen_->setChecked(own(kHomes), (kind_ & ts2::scene::kHomeCollection) != 0);
    screen_->setChecked(own(kCommunity), (kind_ & ts2::scene::kCommunityCollection) != 0);
}

void MakeCollectionWindow::showAccept() {
    const bool named = name_.name().find_first_not_of(' ') != std::string::npos;
    screen_->setEnabled(own(kAccept), named && (hasIcon_ || icons_.chosen()));
}

bool MakeCollectionWindow::clicked(int window, std::optional<Answer>& answer) {
    const std::uint32_t id = ownId(window);
    if (id == kAccept || id == kCancel) {
        answer = id == kAccept ? std::optional(Answer{name_.name(), icons_.chosen(), kind_}) : std::nullopt;
        return true;
    }
    if (id == kHomes || id == kCommunity) {
        const std::uint32_t mine = id == kHomes ? ts2::scene::kHomeCollection : ts2::scene::kCommunityCollection;
        const std::uint32_t other = id == kHomes ? ts2::scene::kCommunityCollection : ts2::scene::kHomeCollection;
        // Unticking the only one ticks the other, so that some lot always shows the collection.
        kind_ ^= mine;
        if ((kind_ & (mine | other)) == 0) {
            kind_ |= other;
        }
        showKind();
    } else {
        icons_.clicked(window);
    }
    showAccept();
    return false;
}

void MakeCollectionWindow::event(const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (!isOpen()) {
        return;
    }
    auto& s = *screen_;
    pageMouse(icons_, e, x, y);
    if (e.type == Type::MouseDown && e.button == pf::MouseButton::Left) {
        if (name_.under(s, x, y)) {
            name_.mouseDown(s, x, y, now(), e.shift);
            pf::startTextInput();
        } else {
            name_.unfocus(s);
        }
    } else if (e.type == Type::MouseUp && e.button == pf::MouseButton::Left) {
        name_.mouseUp(s, x, y);
    } else if (e.type == Type::MouseMotion) {
        name_.mouseMove(s, x, y);
    } else if (e.type == Type::Text) {
        name_.type(s, e.text);
    } else if (e.type == Type::KeyDown) {
        name_.key(s, e.key, e.shift, e.ctrl);
    } else {
        return;
    }
    showAccept();
}

void MakeCollectionWindow::tick() {
    if (isOpen()) {
        name_.tick(*screen_, now());
        icons_.tick();
    }
}

bool OrganizeWindow::open(ts2::ui::Screen& screen, bool collections) {
    close();
    if (!openScript(screen, kOrganizeScript)) {
        return false;
    }
    screen.setVisible(screen.find(root_, kItemsHeader), !collections);
    screen.setVisible(screen.find(root_, kCollectionsHeader), collections);
    page_.attach(screen, screen.find(root_, kOrganizePage), {.columns = 5, .rows = 3, .goods = !collections});
    showButtons();
    return true;
}

void OrganizeWindow::close() {
    if (isOpen()) {
        page_ = {};
        move_.reset();
        closeScript();
    }
}

void OrganizeWindow::setEntries(std::vector<CollectionPage::Entry> entries, std::optional<std::size_t> chosen) {
    if (isOpen()) {
        page_.setEntries(std::move(entries));
        page_.choose(chosen);
        showButtons();
    }
}

bool OrganizeWindow::canMove(CollectionMove move) const {
    const auto at = page_.chosen();
    const bool forward = move == CollectionMove::Earlier || move == CollectionMove::ToFront;
    return at && (forward ? *at != 0 : *at + 1 < page_.entries().size());
}

void OrganizeWindow::showButtons() {
    for (const auto& m : kMoves) {
        screen_->setEnabled(screen_->find(root_, m.button), canMove(m.move));
    }
}

bool OrganizeWindow::clicked(int window) {
    const std::uint32_t id = ownId(window);
    if (id == kOrganizeAccept) {
        return true;
    }
    for (const auto& m : kMoves) {
        if (id == m.button && canMove(m.move)) {
            move_ = m.move;
            return false;
        }
    }
    page_.clicked(window);
    showButtons();
    return false;
}

void OrganizeWindow::event(const pf::Event& e, int x, int y) {
    if (!isOpen()) {
        return;
    }
    pageMouse(page_, e, x, y);
    if (e.type == pf::Event::Type::KeyDown) {
        for (const auto& m : kMoves) {
            if (e.key == m.key && canMove(m.move)) {
                move_ = m.move;
            }
        }
    }
}

bool ChooseCollectionWindow::open(ts2::ui::Screen& screen) {
    close();
    if (!openScript(screen, kChooseScript)) {
        ts2::diag::warnOnce("collections: the window that chooses one is missing");
        return false;
    }
    page_.attach(screen, own(kPage), {.columns = 5, .rows = 3});
    showButtons();
    return true;
}

void ChooseCollectionWindow::close() {
    if (isOpen()) {
        page_ = {};
        closeScript();
    }
}

void ChooseCollectionWindow::setEntries(std::vector<CollectionPage::Entry> entries, std::optional<std::size_t> chosen) {
    if (isOpen()) {
        page_.setEntries(std::move(entries));
        page_.choose(chosen);
        showButtons();
    }
}

void ChooseCollectionWindow::showButtons() {
    const bool any = page_.chosen().has_value();
    screen_->setEnabled(own(kAccept), any);
    screen_->setEnabled(screen_->find(own(kPage), kDelete), any);
}

std::optional<std::uint64_t> ChooseCollectionWindow::chosenId() const {
    const auto place = page_.chosen();
    return place ? std::optional(page_.entries()[*place].id) : std::nullopt;
}

ChooseCollectionWindow::Click ChooseCollectionWindow::clicked(int window) {
    if (const std::uint32_t id = ownId(window); id == kAccept || id == kCancel) {
        return id == kAccept ? Click::Accept : Click::Cancel;
    }
    if (screen_->parent(window) == own(kPage) && (screen_->id(window) == kNew || screen_->id(window) == kDelete)) {
        return screen_->id(window) == kNew ? Click::New : Click::Delete;
    }
    page_.clicked(window);
    showButtons();
    return Click::None;
}

void ChooseCollectionWindow::event(const pf::Event& e, int x, int y) {
    if (isOpen()) {
        pageMouse(page_, e, x, y);
    }
}

} // namespace app
