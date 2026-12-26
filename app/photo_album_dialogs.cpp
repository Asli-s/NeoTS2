#include "photo_album_dialogs.hpp"

#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace app {

namespace {

using ts2::content::AlbumPhoto;

constexpr std::uint32_t kScripts = 0xA99D8A11, kOrganizer = 0xACDC4000, kViewer = 0xACDC4001, kCell = 0x0C7D4615, kImages = 0x499DB772;
constexpr std::uint32_t kPhotoList = 0x6C855807, kAlbumList = 0x4DEBC7E1, kClose = 0xCC800571, kLargePhoto = 0x6DED4CB5;
constexpr std::uint32_t kHelp = 0xCD869748, kOrderPrint = 0x71, kOrderAlbum = 0x72, kAdd = 0x2C8006BF, kRemove = 0xECBCE67F;
constexpr std::uint32_t kEntryDown = 0x4C8006D8, kEntryUp = 0x4C8006DB, kScrollBar = 0x1008;
constexpr std::uint32_t kFlatTrack = 0xAC990545, kFlatThumb = 0xAC990540, kUprightTrack = 0xAC990555, kUprightThumb = 0xAC990550;
constexpr std::uint32_t kCellPhoto = 1, kCellMask = 2, kCellButton = 3, kCellShape = 0xAC990560, kLargeShape = 0xAC990745;
// The signs a cell can show, by the photo's place.
constexpr std::array<std::pair<std::uint32_t, char>, 3> kPlaceSigns{{{4, 't'}, {5, 'm'}, {6, 'f'}}};
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kNoPhotosText = 0x00B70074;  // string ids, leakcheck: ok
constexpr CellList::Grid kSnapshotGrid{4, 4, 2, 0}, kAlbumGrid{0, 4, 5, 1}, kViewerGrid{4, 4, 4, 0};
// The game stops adding photos at a number that isn't known yet. The album's own window shows this
// many and has no buttons to turn a page.
constexpr std::size_t kMostPhotos = 24;

void centre(ts2::ui::Screen& screen, int root, int width, int height) {
    screen.move(root, (width - screen.width(root)) / 2, (height - screen.height(root)) / 2);
    screen.raise(root);
    screen.setModal(root);
}

} // namespace

void PhotoCells::open(ts2::ui::Screen& screen, std::filesystem::path storytelling) {
    close();
    storytelling_ = std::move(storytelling);
    shape_ = screen.data().image(kImages, kCellShape).value_or(ts2::tga::Pixels{});
}

void PhotoCells::close() {
    storytelling_.clear();
    thumbnails_.clear();
}

const ts2::tga::Pixels& PhotoCells::thumbnail(ts2::ui::Screen& screen, const AlbumPhoto& photo) {
    constexpr std::size_t kMostKept = 256;
    const auto file = ts2::content::photoThumbnail(storytelling_, photo);
    if (const auto known = thumbnails_.find(file); known != thumbnails_.end()) {
        return known->second;
    }
    if (thumbnails_.size() >= kMostKept) {
        thumbnails_.clear();
    }
    ts2::tga::Pixels cut;
    if (shape_.width > 0) {
        auto picture = ts2::content::readPhoto(file);
        if (!picture) {
            picture = ts2::content::readPhoto(ts2::content::photoPicture(storytelling_, photo));
        }
        if (picture) {
            cut = ts2::ui::cutToShape(*picture, shape_, screen.uiSize());
        }
    }
    return thumbnails_.emplace(file, std::move(cut)).first->second;
}

void PhotoCells::show(ts2::ui::Screen& screen, int cell, const AlbumPhoto& photo, bool picked, const std::string& tip) {
    const int picture = screen.find(cell, kCellPhoto), button = screen.find(cell, kCellButton);
    const ts2::tga::Pixels& small = thumbnail(screen, photo);
    const bool readable = small.width > 0;
    screen.setVisible(picture, readable);
    if (readable) {
        screen.setImage(picture, small);
    }
    screen.setVisible(screen.find(cell, kCellMask), false);
    for (const auto& [sign, place] : kPlaceSigns) {
        screen.setVisible(screen.find(cell, sign), photo.place == place);
    }
    screen.setChecked(button, picked);
    screen.setTip(button, tip);
}

void PhotoCells::showLarge(ts2::ui::Screen& screen, int root, const AlbumPhoto& photo) {
    const int frame = screen.find(root, kLargePhoto);
    const auto picture = ts2::content::readPhoto(ts2::content::photoPicture(storytelling_, photo));
    const auto shape = screen.data().image(kImages, kLargeShape);
    if (frame >= 0 && picture && shape) {
        screen.setImage(frame, ts2::ui::cutToShape(*picture, *shape, screen.uiSize()));
    }
}

bool PhotoOrganizerDialog::open(ts2::ui::Screen& screen, int width, int height, Setup setup, std::int32_t funds) {
    close(screen);
    root_ = screen.load(kScripts, kOrganizer, 0, 0);
    if (root_ < 0) {
        return false;
    }
    setup_ = std::move(setup);
    funds_ = funds;
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kOrganizer);
    photos_.open(screen, setup_.storytelling);
    const int snapshots = screen.find(root_, kPhotoList), album = screen.find(root_, kAlbumList);
    snapshotCells_.attach(screen, snapshots, kCell, kSnapshotGrid);
    albumCells_.attach(screen, album, kCell, kAlbumGrid);
    snapshotBar_ = albumBar_ = GameScrollBar();
    snapshotBar_.attach(screen, screen.find(snapshots, kScrollBar), kImages, kFlatTrack, kFlatThumb, true);
    albumBar_.attach(screen, screen.find(album, kScrollBar), kImages, kUprightTrack, kUprightThumb);
    const auto addPrice = [&](std::uint32_t id, std::int32_t price) {
        const int button = screen.find(root_, id);
        if (button >= 0) {
            screen.setTip(button, screen.tip(button) + " " + ts2::content::moneyText(price));
        }
    };
    addPrice(kOrderAlbum, setup_.albumPrice);
    addPrice(kOrderPrint, setup_.printPrice);
    showSnapshots(screen);
    showAlbum(screen);
    showButtons(screen);
    centre(screen, root_, width, height);
    return true;
}

void PhotoOrganizerDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    if (!keepsAlbum_) {
        for (const AlbumPhoto& photo : chosen_) {
            ts2::content::removePhoto(setup_.storytelling, photo);
        }
    }
    keepsAlbum_ = false;
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    photos_.close();
    snapshots_.clear();
    chosen_.clear();
    snapshot_.reset();
    entry_.reset();
}

std::optional<AlbumPhoto> PhotoOrganizerDialog::picked() const {
    return snapshot_ && *snapshot_ < snapshots_.size() ? std::optional(snapshots_[*snapshot_]) : std::nullopt;
}

void PhotoOrganizerDialog::showSnapshots(ts2::ui::Screen& screen) {
    const auto before = picked();
    snapshots_ = ts2::content::cameraPhotos(setup_.storytelling, setup_.album);
    std::erase_if(snapshots_, [&](const AlbumPhoto& photo) {
        return std::ranges::any_of(chosen_, [&](const AlbumPhoto& entry) { return entry.number == photo.number; });
    });
    snapshot_.reset();
    if (before) {
        const auto same = std::ranges::find(snapshots_, before->number, &AlbumPhoto::number);
        if (same != snapshots_.end()) {
            snapshot_ = static_cast<std::size_t>(same - snapshots_.begin());
        }
    }
    snapshotCells_.show(snapshots_.size(), [&](int cell, std::size_t index) {
        photos_.show(screen, cell, snapshots_[index], index == snapshot_, setup_.owner);
    });
    snapshotBar_.set(screen, static_cast<int>(snapshotCells_.pages()), 1, static_cast<int>(snapshotCells_.page()));
    const int help = screen.find(root_, kHelp);
    screen.setVisible(help, snapshots_.empty());
    if (snapshots_.empty()) {
        screen.setText(help, screen.data().text(kUiText, kNoPhotosText));
    }
}

void PhotoOrganizerDialog::showAlbum(ts2::ui::Screen& screen) {
    if (chosen_.empty()) {
        entry_.reset();
    } else if (!entry_ || *entry_ >= chosen_.size()) {
        entry_ = 0;
    }
    showAlbumCells(screen);
}

void PhotoOrganizerDialog::showAlbumCells(ts2::ui::Screen& screen) {
    albumCells_.show(chosen_.size(), [&](int cell, std::size_t index) { photos_.show(screen, cell, chosen_[index], index == entry_, {}); });
    albumBar_.set(screen, static_cast<int>(albumCells_.pages()), 1, static_cast<int>(albumCells_.page()));
}

void PhotoOrganizerDialog::showButtons(ts2::ui::Screen& screen) {
    const auto enable = [&](std::uint32_t id, bool enabled) { screen.setEnabled(screen.find(root_, id), enabled); };
    enable(kAdd, snapshot_ && chosen_.size() < kMostPhotos);
    enable(kRemove, entry_.has_value());
    enable(kEntryUp, entry_ && *entry_ > 0);
    enable(kEntryDown, entry_ && *entry_ + 1 < chosen_.size());
    enable(kOrderAlbum, !chosen_.empty() && funds_ >= setup_.albumPrice);
    enable(kOrderPrint, snapshot_ && funds_ >= setup_.printPrice);
}

void PhotoOrganizerDialog::add(ts2::ui::Screen& screen) {
    const auto photo = picked();
    const auto copy = photo && chosen_.size() < kMostPhotos ? ts2::content::copyPhoto(setup_.storytelling, *photo, setup_.newAlbum) : std::nullopt;
    if (!copy) {
        return;
    }
    const std::size_t at = entry_ ? std::min(*entry_ + 1, chosen_.size()) : chosen_.size();
    chosen_.insert(chosen_.begin() + static_cast<std::ptrdiff_t>(at), *copy);
    snapshot_.reset();
    showSnapshots(screen);
    showAlbum(screen);
}

void PhotoOrganizerDialog::removePicked(ts2::ui::Screen& screen) {
    if (!entry_ || *entry_ >= chosen_.size()) {
        return;
    }
    ts2::content::removePhoto(setup_.storytelling, chosen_[*entry_]);
    chosen_.erase(chosen_.begin() + static_cast<std::ptrdiff_t>(*entry_));
    entry_ = *entry_ > 0 ? *entry_ - 1 : 0;
    showSnapshots(screen);
    showAlbum(screen);
}

void PhotoOrganizerDialog::movePicked(ts2::ui::Screen& screen, bool down) {
    if (!entry_ || (down ? *entry_ + 1 >= chosen_.size() : *entry_ == 0)) {
        return;
    }
    const std::size_t to = down ? *entry_ + 1 : *entry_ - 1;
    std::swap(chosen_[*entry_], chosen_[to]);
    entry_ = to;
    showAlbum(screen);
}

PhotoOrganizerDialog::Answer PhotoOrganizerDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Answer::None;
    }
    switch (screen.id(window)) {
    case kClose: return Answer::Closed;
    case kOrderAlbum: return Answer::Album;
    case kOrderPrint: return Answer::Print;
    case kAdd: add(screen); break;
    case kRemove: removePicked(screen); break;
    case kEntryDown: movePicked(screen, true); break;
    case kEntryUp: movePicked(screen, false); break;
    case kCellButton:
        if (const auto item = snapshotCells_.itemAt(window)) {
            snapshot_ = *item;
            showSnapshots(screen);
            // Without a pick in the album the photo is added at its end.
            entry_.reset();
            showAlbumCells(screen);
            if (const auto photo = picked()) {
                photos_.showLarge(screen, root_, *photo);
            }
        } else if (const auto entry = albumCells_.itemAt(window)) {
            entry_ = *entry;
            showAlbum(screen);
        }
        break;
    default:
        if (snapshotCells_.clicked(window)) {
            showSnapshots(screen);
        } else if (albumCells_.clicked(window)) {
            showAlbumCells(screen);
        }
        break;
    }
    showButtons(screen);
    return Answer::None;
}

bool PhotoOrganizerDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
    return snapshotBar_.mouseEvent(screen, e, x, y, ms) || albumBar_.mouseEvent(screen, e, x, y, ms);
}

void PhotoOrganizerDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms, std::int32_t funds) {
    if (root_ < 0) {
        return;
    }
    const auto follow = [&](GameScrollBar& bar, CellList& cells) {
        bar.tick(screen, ms);
        const auto page = static_cast<std::size_t>(std::max(0, bar.value()));
        if (page == cells.page() || page >= cells.pages()) {
            return false;
        }
        cells.toPage(page);
        return true;
    };
    if (follow(snapshotBar_, snapshotCells_)) {
        showSnapshots(screen);
    }
    if (follow(albumBar_, albumCells_)) {
        showAlbumCells(screen);
    }
    if (funds != funds_) {
        funds_ = funds;
        showButtons(screen);
    }
}

bool PhotoAlbumDialog::open(ts2::ui::Screen& screen, int width, int height, const std::filesystem::path& storytelling,
                            std::vector<AlbumPhoto> album) {
    close(screen);
    root_ = screen.load(kScripts, kViewer, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kViewer);
    photos_.open(screen, storytelling);
    cells_.attach(screen, screen.find(root_, kPhotoList), kCell, kViewerGrid);
    album_ = std::move(album);
    pick(screen, 0);
    centre(screen, root_, width, height);
    return true;
}

void PhotoAlbumDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    photos_.close();
    album_.clear();
}

void PhotoAlbumDialog::pick(ts2::ui::Screen& screen, std::size_t photo) {
    cells_.show(album_.size(), [&](int cell, std::size_t index) { photos_.show(screen, cell, album_[index], index == photo, {}); });
    if (photo < album_.size()) {
        photos_.showLarge(screen, root_, album_[photo]);
    }
}

bool PhotoAlbumDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    if (const auto item = cells_.itemAt(window)) {
        pick(screen, *item);
    }
    return screen.id(window) == kClose;
}

} // namespace app
