#include "decoration_bin.hpp"

#include "content/downloads.hpp"
#include "content/install.hpp"
#include "content/nhood_catalog.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/hash.hpp"
#include "formats/image.hpp"
#include "paths/any_case.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <set>
#include <string>

namespace app {

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kScripts = 0xA99D8A11, kBin = 0x4D517180;
constexpr std::uint32_t kHandTool = 0x000000a5, kEyedropper = 0x000000a4, kUndo = 0x000000a1, kRedo = 0x000000a2;
// The catalog strip, the art it continues, and the end cap that closes the bin when no sort is
// chosen and the strip is hidden.
constexpr std::uint32_t kCatalog = 0x2d51756d, kTileArt = 0x000000b4, kEndCap = 0x000000b5;
// The sort buttons, Flora to Misc, in the catalog's sort order.
constexpr std::uint32_t kSortFrame = 0x0000a000, kFirstSort = 0x0000a100, kSortStep = 0x100;
constexpr int kSorts = 5;
// A decoration with no description of its own shows the neighborhood's default help line.
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kDefaultHelp = 0x00860030;  // a string id, leakcheck: ok
// The thumbnail cache of decorations, filed by guid.
constexpr std::uint32_t kThumbnail = 0x4D533EDD;
constexpr std::uint32_t kPictureSide = 128;
// The Effects sort, whose pictures are their entries' own UI images.
constexpr int kEffects = 3;

// BUGFIX: Apartment Life ships a picture of another office building under the round tower's guid
// (neighborhoodBuildingRes1), and the game copies it into the user folder's cache and shows it. It
// is passed over, by its CRC-32, so the tower takes Nightlife's own picture of it.
constexpr std::uint32_t kTowerGuid = 0xEFB47823, kWrongTowerPicture = 0xE171C177;

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Every cached decoration picture's resource by guid: the user folder's cache first, then each
// product's shipped one, newest first, for the guids still missing.
std::vector<fs::path> thumbnailFiles(const fs::path& user, const std::vector<ts2::content::Product>& products) {
    std::vector<fs::path> files{user / "Thumbnails" / "CANHObjectsThumbnails.package"};
    auto ordered = ts2::content::inGameOrder(products);
    std::reverse(ordered.begin(), ordered.end());
    std::set<fs::path> seen;
    for (const auto& product : ordered) {
        for (const auto& objects : product.objectPackages) {
            fs::path res = objects.parent_path();
            while (res.has_relative_path() && lowered(res.filename().string()) != "res") {
                res = res.parent_path();
            }
            const fs::path file = ts2::paths::anyCase(res / "UserData" / "Thumbnails" / "CANHObjectsThumbnails.package");
            std::error_code ec;
            if (seen.insert(file).second && fs::is_regular_file(file, ec)) {
                files.push_back(file);
            }
        }
    }
    return files;
}

} // namespace

std::vector<DecorationBin::Item> DecorationBin::read(const fs::path& user, const fs::path& install) {
    const auto products = ts2::content::findProducts(install);
    std::vector<Item> items;
    std::map<std::uint32_t, std::size_t> wanted;
    for (auto& entry : ts2::content::decorationCatalog(products)) {
        if (entry.sort != kEffects) {
            wanted.emplace(entry.guid, items.size());
        }
        items.push_back({entry.guid, entry.sort, std::move(entry.name), std::move(entry.description), std::move(entry.model), {},
                         entry.pictureGroup, entry.picture, false, std::move(entry.custom)});
    }
    for (const auto& file : thumbnailFiles(user, products)) {
        std::error_code ec;
        if (wanted.empty() || !fs::is_regular_file(file, ec)) {
            continue;
        }
        try {
            ts2::dbpf::Package package{file};
            for (const auto& e : package.entries()) {
                const auto found = e.key.type == kThumbnail ? wanted.find(e.key.instance) : wanted.end();
                if (found == wanted.end()) {
                    continue;
                }
                const auto bytes = package.read(e);
                if (e.key.instance == kTowerGuid &&
                    ts2::hash::crc32({reinterpret_cast<const char*>(bytes.data()), bytes.size()}) == kWrongTowerPicture) {
                    continue;
                }
                if (auto picture = ts2::image::decode(bytes, kPictureSide)) {
                    items[found->second].picture = std::move(*picture);
                    wanted.erase(found);
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("decorations bin: a thumbnail cache can't be read: ") + ex.what());
        }
    }
    return items;
}

int DecorationBin::load(ts2::ui::Screen& screen, ts2::content::UiData& data, std::vector<Item> items) {
    screen_ = &screen;
    data_ = &data;
    items_ = std::move(items);
    // The list may have been read before one of its packages was deleted.
    std::erase_if(items_, [](const Item& item) { return !item.custom.empty() && ts2::content::downloadDeleted(item.custom); });
    indexItems();
    for (Item& item : items_) {
        if (item.sort == kEffects && item.pictureInstance != 0) {
            if (auto picture = data.image(item.pictureGroup, item.pictureInstance)) {
                item.picture = std::move(*picture);
            }
        }
    }
    root_ = screen.load(kScripts, kBin, 0, 0);
    if (root_ < 0) {
        return -1;
    }
    const int catalog = screen.find(root_, kCatalog);
    grid_.attach(screen, catalog);
    // A decoration can be deleted whether or not one stands in the neighborhood.
    grid_.setDeletable([this](std::uint32_t guid) {
        const auto found = byGuid_.find(guid);
        return found != byGuid_.end() && !items_[found->second].custom.empty();
    });
    sort_ = -1;
    chooseSort(-1);
    screen.setVisible(root_, false);
    return root_;
}

void DecorationBin::relist() {
    if (screen_ != nullptr && root_ >= 0) {
        grid_.closeDescription();
        chooseSort(sort_);
    }
}

void DecorationBin::indexItems() {
    byGuid_.clear();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        byGuid_.emplace(items_[i].guid, i);
    }
}

std::filesystem::path DecorationBin::takeDelete() {
    if (const auto guid = grid_.takeDelete()) {
        deleting_ = *guid;
        if (const auto found = byGuid_.find(*guid); found != byGuid_.end()) {
            return items_[found->second].custom;
        }
    }
    return {};
}

void DecorationBin::removeCustom(const std::filesystem::path& package) {
    const std::size_t place = grid_.placeOf(deleting_);
    const int page = grid_.page();
    std::erase_if(items_, [&](const Item& item) { return item.custom == package; });
    indexItems();
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    chooseSort(sort_);
    if (sort_ >= 0) {
        grid_.showPlace(place, page);
    }
    const auto next = grid_.takeFirstPicked();
    pickTool(next ? 0 : kHandTool);
    choice_ = next ? Choice{Choice::Kind::Place, *next} : Choice{};
}

void DecorationBin::remove() {
    if (screen_ != nullptr && root_ >= 0) {
        grid_.closeDescription();
        screen_->remove(root_);
    }
    root_ = -1;
    grid_.remove();
    items_.clear();
    byGuid_.clear();
    toDraw_.clear();
    sort_ = -1;
}

void DecorationBin::show(bool show) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    if (!show) {
        grid_.closeDescription();
    } else {
        pickTool(kHandTool);
    }
    screen_->setVisible(root_, show);
}

bool DecorationBin::shown() const {
    return screen_ != nullptr && root_ >= 0 && screen_->visible(root_);
}

void DecorationBin::pickTool(std::uint32_t button) {
    for (const std::uint32_t tool : {kHandTool, kEyedropper}) {
        screen_->setChecked(screen_->find(root_, tool), tool == button);
    }
}

void DecorationBin::chooseSort(int sort) {
    auto& s = *screen_;
    sort_ = sort;
    const int frame = s.find(root_, kSortFrame);
    for (int k = 0; k < kSorts; ++k) {
        s.setChecked(s.find(frame, kFirstSort + kSortStep * static_cast<std::uint32_t>(k)), k == sort);
    }
    // As in the Buy panel, the tiled art runs to the sorts' right edge, and the strip or, with no
    // sort chosen, the end cap follows it there.
    const bool catalogShown = sort >= 0;
    const int catalog = grid_.window(), art = s.find(root_, kTileArt), endCap = s.find(root_, kEndCap);
    if (art >= 0 && endCap >= 0 && catalog >= 0 && frame >= 0) {
        const int right = s.x(frame) + s.width(frame);
        s.setTiled(art, true);
        s.resize(art, right - s.x(art), s.height(art));
        s.move(catalog, right, s.y(catalog));
        s.move(endCap, right, s.y(endCap));
    }
    s.setVisible(catalog, catalogShown);
    s.setVisible(endCap, !catalogShown);
    std::vector<std::uint32_t> listed;
    for (const Item& item : items_) {
        if (item.sort == sort) {
            listed.push_back(item.guid);
        }
    }
    grid_.setItems(std::move(listed), static_cast<std::uint64_t>(sort + 1));
    if (catalogShown) {
        grid_.fit();
        grid_.showPictures([this](std::uint32_t guid) { return picture(guid); });
    }
    const int last = catalogShown ? catalog : endCap;
    if (last >= 0) {
        s.resize(root_, s.x(last) + s.width(last), s.height(root_));
    }
}

const ts2::tga::Pixels* DecorationBin::picture(std::uint32_t guid) {
    const auto found = byGuid_.find(guid);
    if (found == byGuid_.end()) {
        return nullptr;
    }
    Item& item = items_[found->second];
    if (item.picture.width != 0) {
        return &item.picture;
    }
    if (item.sort != kEffects && !item.asked && !item.model.empty()) {
        item.asked = true;
        toDraw_.push_back(guid);
    }
    return nullptr;
}

std::optional<std::pair<std::uint32_t, std::string>> DecorationBin::pictureToDraw() {
    while (!toDraw_.empty()) {
        const std::uint32_t guid = toDraw_.front();
        toDraw_.erase(toDraw_.begin());
        if (const auto found = byGuid_.find(guid); found != byGuid_.end()) {
            return std::pair{guid, items_[found->second].model};
        }
    }
    return std::nullopt;
}

void DecorationBin::setDrawnPicture(std::uint32_t guid, std::optional<ts2::tga::Pixels> picture) {
    const auto found = byGuid_.find(guid);
    if (found == byGuid_.end() || !picture) {
        return;
    }
    items_[found->second].picture = std::move(*picture);
    grid_.pictureChanged(guid);
}

void DecorationBin::showDescription(std::uint32_t guid) {
    const auto found = byGuid_.find(guid);
    if (found == byGuid_.end()) {
        return;
    }
    const Item& item = items_[found->second];
    CatalogGrid::Description d;
    d.name = item.name;
    d.text = item.description.empty() ? data_->text(kNeighborhoodText, kDefaultHelp) : item.description;
    d.picture = item.picture.width != 0 ? &item.picture : nullptr;
    grid_.showDescription(d);
}

bool DecorationBin::clicked(int window) {
    if (screen_ == nullptr || root_ < 0 || !screen_->visible(root_)) {
        return false;
    }
    if (grid_.clicked(window)) {
        if (const auto chosen = grid_.takeChosen()) {
            showDescription(*chosen);
            // A tile lets go of both tool buttons.
            pickTool(0);
            choice_ = Choice{Choice::Kind::Place, *chosen};
        }
        return true;
    }
    auto& s = *screen_;
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = s.parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    if (s.parent(window) == s.find(root_, kSortFrame) && id >= kFirstSort && id < kFirstSort + kSortStep * kSorts && (id - kFirstSort) % kSortStep == 0) {
        grid_.closeDescription();
        chooseSort(static_cast<int>((id - kFirstSort) / kSortStep));
    } else if (id == kHandTool || id == kEyedropper) {
        pickTool(id);
        choice_ = Choice{id == kHandTool ? Choice::Kind::Hand : Choice::Kind::Eyedropper};
    } else if (id == kUndo || id == kRedo) {
        choice_ = Choice{id == kUndo ? Choice::Kind::Undo : Choice::Kind::Redo};
    }
    return true;
}

bool DecorationBin::toolKey(bool eyedropper) {
    if (!shown()) {
        return false;
    }
    pickTool(eyedropper ? kEyedropper : kHandTool);
    choice_ = Choice{eyedropper ? Choice::Kind::Eyedropper : Choice::Kind::Hand};
    return true;
}

std::string DecorationBin::name(std::uint32_t guid) const {
    const auto found = byGuid_.find(guid);
    return found == byGuid_.end() ? std::string{} : items_[found->second].name;
}

void DecorationBin::setHistory(bool undo, bool redo) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    screen_->setEnabled(screen_->find(root_, kUndo), undo);
    screen_->setEnabled(screen_->find(root_, kRedo), redo);
}

void DecorationBin::mouseAt(int x, int y) {
    if (shown()) {
        grid_.mouseAt(x, y);
    }
}

void DecorationBin::mouseButton(int x, int y, bool down) {
    if (shown()) {
        grid_.mouseButton(x, y, down);
    }
}

void DecorationBin::tick() {
    if (shown()) {
        grid_.tick();
        // Pictures go on cells as pages turn.
        grid_.showPictures([this](std::uint32_t guid) { return picture(guid); });
    }
}

} // namespace app
