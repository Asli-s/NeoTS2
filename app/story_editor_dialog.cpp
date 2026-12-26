#include "story_editor_dialog.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"
#include "game_shared.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace app {

namespace {

namespace pf = ts2::platform;
using ts2::content::AlbumPhoto;
using ts2::content::StoryEntry;

constexpr std::uint32_t kScripts = 0xA99D8A11, kEditor = 0x0C7FE4BF, kCell = 0x0C7D4615, kBlogCell = 0x0C7D4613, kPictureList = 0x499DB772;
constexpr std::uint32_t kOrganizePage = 0xACB252C1, kAlbumPage = 0x8CB2529E, kBlogPage = 0x4CB2526C;
constexpr std::uint32_t kOrganize = 0x0CB23B3C, kEditStory = 0x6D4898DD, kEditAlbum = 0x2C8006B9, kEditBlog = 0x2C8006BC, kClose = 0xCC800571;
constexpr std::uint32_t kTitle = 0x2C8006C4;
constexpr std::uint32_t kSnapshotList = 0x6C855807, kEntryList = 0x4DEBC7E1, kHouseholdBin = 0x4C86A43C, kNeighborhoodBin = 0x4C86A436;
constexpr std::uint32_t kSimsBin = 0x2D6BE6D2, kMoreBin = 0x2D6BE6D1, kNoSnapshots = 0xCD869748, kDeleteSnapshot = 0xEC80057A;
constexpr std::uint32_t kPlaces[] = {0xACDC2000, 0xACDC2001, 0xACDC2002, 0xACDC2003};
constexpr std::uint32_t kAdd = 0x2C8006BF, kRemove = 0xECBCE67F, kEntryUp = 0x4C8006DB, kEntryDown = 0x4C8006D8;
constexpr std::uint32_t kDeleteAlbumEntry = 0x6CD88190, kNoAlbumEntries = 0x0D49F038, kPreviousPage = 0xACB79625, kNextPage = 0x6CB795EC;
constexpr std::uint32_t kCaption = 0x2C8006CA, kCaptionBack = 0xEDED3F5C;
constexpr std::uint32_t kBlogList = 0x0DED8B21, kDeleteBlogEntry = 0x4DED8B79, kNoBlogEntries = 0x4DED8C66;
constexpr std::uint32_t kBlogPicture = 0x2DEE4991, kBlogButton = 0x4DEE49B3, kBlogCaption = 0x4DEE49BE, kBlogShape = 0xAC990582;

constexpr std::uint32_t kCellButton = 3, kScrollBar = 0x1008;
constexpr std::uint32_t kFlatTrack = 0xAC990545, kFlatThumb = 0xAC990540, kUprightTrack = 0xAC990555, kUprightThumb = 0xAC990550;
constexpr CellList::Grid kSnapshotGrid{4, 4, 4, 0}, kEntryGrid{0, 4, 5, 1}, kBlogGrid{0, 2, 4, 1};

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kHintText = 0x00A90022, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr std::uint32_t kDeleteSnapshotTitle = 0x00A90025, kDeleteSnapshotText = 0x00A90026;                       // string ids, leakcheck: ok
constexpr std::uint32_t kDeleteEntryTitle = 0x00A90027, kDeleteEntryText = 0x00A90028;                             // string ids, leakcheck: ok

constexpr std::size_t kTitleCharacters = 48, kCaptionCharacters = 2000;

constexpr std::array<StoryFrame, 3> kPreviewFrames{
    {{0x4D10E455, 0x8DED2C0D, 0xAC990603}, {0x2D10E441, 0x6DEC0A62, 0xAC990610}, {0x0D10E420, 0x8DEC0A98, 0xAC990613}}};
constexpr std::array<StoryFrame, 3> kAlbumFrames{
    {{0x6DED4BD4, 0x2DED4C85, 0xAC990740}, {0x4DED4CA8, 0x6DED4CB5, 0xAC990745}, {0x6DED4CD2, 0x8DED4CDB, 0xAC990750}}};

} // namespace

bool StoryEditorDialog::open(ts2::ui::Screen& screen, int width, int height, Setup setup) {
    close(screen);
    root_ = screen.load(kScripts, kEditor, 0, 0);
    if (root_ < 0) {
        return false;
    }
    setup_ = std::move(setup);
    width_ = width;
    height_ = height;
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kEditor);
    photos_.open(screen, setup_.storytelling);
    const int snapshots = screen.find(root_, kSnapshotList), entries = screen.find(root_, kEntryList), blog = screen.find(root_, kBlogList);
    snapshotCells_.attach(screen, snapshots, kCell, kSnapshotGrid);
    entryCells_.attach(screen, entries, kCell, kEntryGrid);
    blogCells_.attach(screen, blog, kBlogCell, kBlogGrid);
    snapshotBar_ = entryBar_ = blogBar_ = GameScrollBar();
    snapshotBar_.attach(screen, screen.find(snapshots, kScrollBar), kPictureList, kFlatTrack, kFlatThumb, true);
    entryBar_.attach(screen, screen.find(entries, kScrollBar), kPictureList, kUprightTrack, kUprightThumb);
    blogBar_.attach(screen, screen.find(blog, kScrollBar), kPictureList, kUprightTrack, kUprightThumb);

    title_ = DescriptionBox();
    title_.attach(screen, screen.find(root_, kTitle), kTitleCharacters, true);
    title_.setText(screen, setup_.album.title.empty() ? setup_.defaultTitle : setup_.album.title);
    caption_ = Caption();
    caption_.box = screen.find(root_, kCaption);
    caption_.text.attach(screen, caption_.box, kCaptionCharacters);
    caption_.text.takeLineBreaks(true);
    blogCaptions_.clear();

    setVisible(screen, kHouseholdBin, setup_.household);
    setVisible(screen, kNeighborhoodBin, !setup_.household);
    const int bin = screen.find(root_, setup_.household ? kHouseholdBin : kNeighborhoodBin);
    screen.setChecked(bin, true);
    screen.setTip(bin, setup_.owner);
    setEnabled(screen, kSimsBin, false);
    setEnabled(screen, kMoreBin, false);
    for (const std::uint32_t place : kPlaces) {
        setVisible(screen, place, false);
    }
    snapshot_.reset();
    entry_.reset();
    asked_ = Asked::Nothing;
    closeAsked_ = losesChanges_ = false;
    saved_ = setup_.album;
    showPage(screen, Page::Organize);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

// A damaged album is written with only the entries that could be read, so its file is kept.
bool StoryEditorDialog::writeChanges() {
    const auto& album = setup_.album;
    if (losesChanges_ || (album == saved_ && ts2::content::hasAlbum(setup_.storytelling, album.number))) {
        return true;
    }
    if ((!album.whole && !ts2::content::keepAlbumCopy(setup_.storytelling, album.number)) || !ts2::content::writeAlbum(setup_.storytelling, album)) {
        return false;
    }
    setup_.album.whole = true;
    saved_ = setup_.album;
    return true;
}

bool StoryEditorDialog::save(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return true;
    }
    leaveTexts(screen);
    if (writeChanges()) {
        return true;
    }
    asked_ = Asked::LoseChanges;
    message_.open(screen, width_, height_, setup_.album.title, "The story could not be saved. Close it anyway and lose the changes?",
                  {{kYesButton, screen.data().text(kUiText, kYesText)}, {kNoButton, screen.data().text(kUiText, kNoText)}});
    return false;
}

void StoryEditorDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    message_.close(screen);
    leaveTexts(screen);
    writeChanges();
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    photos_.close();
    snapshots_.clear();
    blogCaptions_.clear();
    blogPictures_.clear();
    setup_ = Setup();
}

void StoryEditorDialog::setVisible(ts2::ui::Screen& screen, std::uint32_t id, bool visible) {
    screen.setVisible(screen.find(root_, id), visible);
}

void StoryEditorDialog::setEnabled(ts2::ui::Screen& screen, std::uint32_t id, bool enabled) {
    screen.setEnabled(screen.find(root_, id), enabled);
}

void StoryEditorDialog::showPage(ts2::ui::Screen& screen, Page page) {
    page_ = page;
    caption_.entry.reset();
    for (Caption& caption : blogCaptions_) {
        caption.entry.reset();
    }
    const bool organize = page == Page::Organize;
    setVisible(screen, kOrganizePage, organize);
    setVisible(screen, kAlbumPage, page == Page::Album);
    setVisible(screen, kBlogPage, page == Page::Blog);
    screen.setChecked(screen.find(root_, kOrganize), organize);
    screen.setChecked(screen.find(root_, kEditStory), !organize);
    setVisible(screen, kEditAlbum, !organize);
    setVisible(screen, kEditBlog, !organize);
    screen.setChecked(screen.find(root_, kEditAlbum), page == Page::Album);
    screen.setChecked(screen.find(root_, kEditBlog), page == Page::Blog);
    if (organize) {
        showSnapshots(screen);
        showEntryCells(screen);
        showPreview(screen);
        showOrganizeButtons(screen);
    } else if (page == Page::Album) {
        showAlbumEntry(screen);
    } else {
        blogCells_.showItem(entry_.value_or(0));
        showBlog(screen);
    }
}

void StoryEditorDialog::showSnapshots(ts2::ui::Screen& screen) {
    const std::optional<std::uint32_t> before = snapshot_ && *snapshot_ < snapshots_.size() ? std::optional(snapshots_[*snapshot_].number) : std::nullopt;
    snapshots_ = ts2::content::playerSnapshots(setup_.storytelling, setup_.album.number);
    std::vector<std::uint32_t> used;
    used.reserve(setup_.album.entries.size());
    for (const StoryEntry& entry : setup_.album.entries) {
        if (const auto photo = ts2::content::photoOf(entry)) {
            used.push_back(photo->number);
        }
    }
    std::ranges::sort(used);
    std::erase_if(snapshots_, [&](const AlbumPhoto& photo) { return std::ranges::binary_search(used, photo.number); });
    const auto same = before ? std::ranges::find(snapshots_, *before, &AlbumPhoto::number) : snapshots_.end();
    snapshot_ = same != snapshots_.end() ? std::optional(static_cast<std::size_t>(same - snapshots_.begin())) : std::nullopt;
    snapshotCells_.show(snapshots_.size(), [&](int cell, std::size_t index) {
        photos_.show(screen, cell, snapshots_[index], index == snapshot_, setup_.owner);
    });
    snapshotBar_.set(screen, static_cast<int>(snapshotCells_.pages()), 1, static_cast<int>(snapshotCells_.page()));
    setVisible(screen, kNoSnapshots, snapshots_.empty());
    if (snapshots_.empty()) {
        screen.setText(screen.find(root_, kNoSnapshots), screen.data().text(kUiText, setup_.noSnapshotsText));
    }
}

void StoryEditorDialog::showEntryCells(ts2::ui::Screen& screen) {
    const auto& entries = setup_.album.entries;
    if (entries.empty()) {
        entry_.reset();
    } else if (!entry_) {
        entry_ = 0;
    } else if (*entry_ >= entries.size()) {
        entry_ = entries.size() - 1;
    }
    entryCells_.show(entries.size(), [&](int cell, std::size_t index) {
        photos_.show(screen, cell, ts2::content::photoOf(entries[index]).value_or(AlbumPhoto{}), index == entry_, {});
    });
    entryBar_.set(screen, static_cast<int>(entryCells_.pages()), 1, static_cast<int>(entryCells_.page()));
}

void StoryEditorDialog::showInFrame(ts2::ui::Screen& screen, const std::array<StoryFrame, 3>& frames, const std::optional<ts2::tga::Pixels>& picture) {
    const std::size_t used = !picture ? frames.size() : picture->width < 400 ? 0 : picture->width < 600 ? 1 : 2;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto shape = i == used ? screen.data().image(kPictureList, frames[i].shape) : std::nullopt;
        setVisible(screen, frames[i].frame, shape.has_value());
        if (shape) {
            screen.setImage(screen.find(root_, frames[i].picture), ts2::ui::cutToShape(*picture, *shape, screen.uiSize()));
        }
    }
}

void StoryEditorDialog::showPreview(ts2::ui::Screen& screen) {
    const bool picked = snapshot_ && *snapshot_ < snapshots_.size();
    showInFrame(screen, kPreviewFrames, picked ? ts2::content::readPhoto(ts2::content::photoPicture(setup_.storytelling, snapshots_[*snapshot_])) : std::nullopt);
}

void StoryEditorDialog::showOrganizeButtons(ts2::ui::Screen& screen) {
    const std::size_t count = setup_.album.entries.size();
    const int list = screen.find(root_, kSnapshotList), remove = screen.find(list, kDeleteSnapshot);
    screen.setVisible(remove, !snapshots_.empty());
    screen.setEnabled(remove, snapshot_.has_value());
    setEnabled(screen, kAdd, snapshot_ && count < ts2::content::kMostAlbumEntries);
    setEnabled(screen, kRemove, entry_.has_value());
    setEnabled(screen, kEntryUp, entry_ && *entry_ > 0);
    setEnabled(screen, kEntryDown, entry_ && *entry_ + 1 < count);
}

std::string StoryEditorDialog::entryText(ts2::ui::Screen& screen, const StoryEntry& entry) const {
    return entry.textResource != 0 ? screen.data().text(kUiText, entry.textResource) : entry.text;
}

std::optional<ts2::tga::Pixels> StoryEditorDialog::entryPicture(const StoryEntry& entry) const {
    const auto photo = ts2::content::photoOf(entry);
    return photo ? ts2::content::readPhoto(ts2::content::photoPicture(setup_.storytelling, *photo)) : std::nullopt;
}

const ts2::tga::Pixels& StoryEditorDialog::blogPicture(ts2::ui::Screen& screen, const StoryEntry& entry, const ts2::tga::Pixels& shape) {
    constexpr std::size_t kMostKept = 64;
    if (const auto known = blogPictures_.find(entry.snapshot); known != blogPictures_.end()) {
        return known->second;
    }
    if (blogPictures_.size() >= kMostKept) {
        blogPictures_.clear();
    }
    const auto picture = entryPicture(entry);
    return blogPictures_.emplace(entry.snapshot, picture ? ts2::ui::cutToShape(*picture, shape, screen.uiSize()) : ts2::tga::Pixels{}).first->second;
}

void StoryEditorDialog::showAlbumEntry(ts2::ui::Screen& screen) {
    const auto& entries = setup_.album.entries;
    if (entries.empty()) {
        entry_.reset();
    } else {
        entry_ = std::min(entry_.value_or(0), entries.size() - 1);
    }
    setVisible(screen, kNoAlbumEntries, !entry_);
    setVisible(screen, kDeleteAlbumEntry, entry_.has_value());
    setVisible(screen, kCaption, entry_.has_value());
    setVisible(screen, kCaptionBack, entry_.has_value());
    setVisible(screen, kPreviousPage, entry_ && *entry_ > 0);
    setVisible(screen, kNextPage, entry_ && *entry_ + 1 < entries.size());
    showInFrame(screen, kAlbumFrames, entry_ ? entryPicture(entries[*entry_]) : std::nullopt);
    showCaption(screen, caption_, entry_);
}

void StoryEditorDialog::showBlog(ts2::ui::Screen& screen) {
    const auto& entries = setup_.album.entries;
    if (entries.empty()) {
        entry_.reset();
    } else {
        entry_ = std::min(entry_.value_or(0), entries.size() - 1);
    }
    setVisible(screen, kNoBlogEntries, entries.empty());
    setVisible(screen, kDeleteBlogEntry, !entries.empty());
    for (Caption& caption : blogCaptions_) {
        showCaption(screen, caption, std::nullopt);
    }
    const auto shape = screen.data().image(kPictureList, kBlogShape);
    blogCells_.show(entries.size(), [&](int cell, std::size_t index) {
        const int box = screen.find(cell, kBlogCaption), picture = screen.find(cell, kBlogPicture);
        auto caption = std::ranges::find(blogCaptions_, box, &Caption::box);
        if (caption == blogCaptions_.end()) {
            blogCaptions_.emplace_back();
            caption = std::prev(blogCaptions_.end());
            caption->box = box;
            caption->text.attach(screen, box, kCaptionCharacters);
            caption->text.takeLineBreaks(true);
        }
        showCaption(screen, *caption, index);
        const ts2::tga::Pixels* const image = shape ? &blogPicture(screen, entries[index], *shape) : nullptr;
        const bool readable = image != nullptr && image->width > 0;
        screen.setVisible(picture, readable);
        if (readable) {
            screen.setImage(picture, *image);
        }
        screen.setChecked(screen.find(cell, kBlogButton), index == entry_);
    });
    blogBar_.set(screen, static_cast<int>(blogCells_.pages()), 1, static_cast<int>(blogCells_.page()));
}

void StoryEditorDialog::showCaption(ts2::ui::Screen& screen, Caption& caption, std::optional<std::size_t> entry) {
    followCaption(screen, caption);
    caption.entry = entry;
    const std::string text = entry ? entryText(screen, setup_.album.entries[*entry]) : std::string();
    caption.hint = entry && text.empty();
    caption.text.setText(screen, caption.hint ? screen.data().text(kUiText, kHintText) : text);
}

void StoryEditorDialog::followCaption(ts2::ui::Screen& screen, Caption& caption) {
    if (!caption.entry || *caption.entry >= setup_.album.entries.size()) {
        return;
    }
    StoryEntry& entry = setup_.album.entries[*caption.entry];
    if (caption.hint) {
        if (caption.text.focused()) {
            caption.hint = false;
            caption.text.replaceText(screen, {});
        }
        return;
    }
    if (caption.text.text() != entryText(screen, entry)) {
        entry.text = caption.text.text();
        // BUGFIX: the game keeps the shipped text's number, which wins over the player's text when the
        // album is read again, so changes to a shipped story were lost.
        entry.textResource = 0;
    }
    if (!caption.text.focused() && caption.text.text().empty()) {
        caption.hint = true;
        caption.text.setText(screen, screen.data().text(kUiText, kHintText));
    }
}

void StoryEditorDialog::followTexts(ts2::ui::Screen& screen) {
    if (page_ == Page::Album) {
        followCaption(screen, caption_);
    } else if (page_ == Page::Blog) {
        for (Caption& caption : blogCaptions_) {
            followCaption(screen, caption);
        }
    }
    const std::string& title = title_.text();
    const std::string shown = setup_.album.title.empty() ? setup_.defaultTitle : setup_.album.title;
    if (!title.empty() && title != shown) {
        setup_.album.title = title;
    } else if (title.empty() && !title_.focused()) {
        setup_.album.title = setup_.defaultTitle;
        title_.setText(screen, setup_.defaultTitle);
    }
}

void StoryEditorDialog::leaveTexts(ts2::ui::Screen& screen) {
    for (DescriptionBox* box : shownBoxes()) {
        if (box->focused()) {
            box->unfocus(screen);
        }
    }
    followTexts(screen);
}

std::vector<DescriptionBox*> StoryEditorDialog::shownBoxes() {
    std::vector<DescriptionBox*> boxes{&title_};
    if (page_ == Page::Album && caption_.entry) {
        boxes.push_back(&caption_.text);
    } else if (page_ == Page::Blog) {
        for (Caption& caption : blogCaptions_) {
            if (caption.entry) {
                boxes.push_back(&caption.text);
            }
        }
    }
    return boxes;
}

void StoryEditorDialog::add(ts2::ui::Screen& screen) {
    auto& entries = setup_.album.entries;
    if (!snapshot_ || *snapshot_ >= snapshots_.size() || entries.size() >= ts2::content::kMostAlbumEntries) {
        return;
    }
    const std::size_t at = entry_ ? std::min(*entry_ + 1, entries.size()) : entries.size();
    entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(at), ts2::content::entryFor(snapshots_[*snapshot_]));
    snapshot_.reset();
    showPage(screen, Page::Organize);
}

void StoryEditorDialog::moveEntry(ts2::ui::Screen& screen, bool down) {
    auto& entries = setup_.album.entries;
    if (!entry_ || (down ? *entry_ + 1 >= entries.size() : *entry_ == 0)) {
        return;
    }
    const std::size_t to = down ? *entry_ + 1 : *entry_ - 1;
    std::swap(entries[*entry_], entries[to]);
    entry_ = to;
    entryCells_.showItem(to);
    showEntryCells(screen);
    showOrganizeButtons(screen);
}

void StoryEditorDialog::ask(ts2::ui::Screen& screen, Asked what) {
    const bool snapshot = what == Asked::DeleteSnapshot;
    if (snapshot ? !snapshot_ : !entry_) {
        return;
    }
    leaveTexts(screen);
    asked_ = what;
    const auto text = [&](std::uint32_t id) { return screen.data().text(kUiText, id); };
    message_.open(screen, width_, height_, text(snapshot ? kDeleteSnapshotTitle : kDeleteEntryTitle), text(snapshot ? kDeleteSnapshotText : kDeleteEntryText),
                  {{kYesButton, text(kYesText)}, {kNoButton, text(kNoText)}});
}

void StoryEditorDialog::answer(ts2::ui::Screen& screen, bool yes) {
    message_.close(screen);
    const Asked asked = std::exchange(asked_, Asked::Nothing);
    if (yes && asked == Asked::DeleteSnapshot) {
        deleteSnapshot(screen);
    } else if (yes && asked == Asked::DeleteEntry) {
        deleteEntry(screen);
    } else if (yes && asked == Asked::LoseChanges) {
        losesChanges_ = closeAsked_ = true;
    }
}

void StoryEditorDialog::deleteSnapshot(ts2::ui::Screen& screen) {
    if (!snapshot_ || *snapshot_ >= snapshots_.size()) {
        return;
    }
    ts2::content::removePhoto(setup_.storytelling, snapshots_[*snapshot_]);
    snapshot_.reset();
    showPage(screen, Page::Organize);
}

void StoryEditorDialog::deleteEntry(ts2::ui::Screen& screen) {
    auto& entries = setup_.album.entries;
    if (!entry_ || *entry_ >= entries.size()) {
        return;
    }
    const auto photo = ts2::content::photoOf(entries[*entry_]);
    caption_.entry.reset();
    for (Caption& caption : blogCaptions_) {
        caption.entry.reset();
    }
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(*entry_));
    const bool copy = photo && ts2::content::isPhotoCopy(setup_.storytelling, *photo);
    if (copy) {
        ts2::content::removePhoto(setup_.storytelling, *photo);
    }
    if (entries.empty()) {
        entry_.reset();
    } else if (*entry_ >= entries.size()) {
        entry_ = *entry_ - 1;
    }
    showPage(screen, page_);
    if (page_ == Page::Organize && photo && !copy) {
        const auto back = std::ranges::find(snapshots_, photo->number, &AlbumPhoto::number);
        if (back != snapshots_.end()) {
            pickSnapshot(screen, static_cast<std::size_t>(back - snapshots_.begin()));
        }
    }
}

void StoryEditorDialog::pickSnapshot(ts2::ui::Screen& screen, std::size_t index) {
    snapshot_ = index;
    snapshotCells_.showItem(index);
    showSnapshots(screen);
    showPreview(screen);
    showOrganizeButtons(screen);
}

bool StoryEditorDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    if (message_.isOpen()) {
        if (const auto button = message_.clicked(screen, window)) {
            answer(screen, *button == kYesButton);
        }
        return false;
    }
    leaveTexts(screen);
    switch (screen.id(window)) {
    case kClose: return true;
    case kOrganize: showPage(screen, Page::Organize); break;
    case kEditStory: showPage(screen, setup_.album.blog ? Page::Blog : Page::Album); break;
    case kEditAlbum:
        setup_.album.blog = false;
        showPage(screen, Page::Album);
        break;
    case kEditBlog:
        setup_.album.blog = true;
        showPage(screen, Page::Blog);
        break;
    case kAdd: add(screen); break;
    case kEntryUp: moveEntry(screen, false); break;
    case kEntryDown: moveEntry(screen, true); break;
    case kDeleteSnapshot: ask(screen, Asked::DeleteSnapshot); break;
    case kRemove:
    case kDeleteAlbumEntry:
    case kDeleteBlogEntry: ask(screen, Asked::DeleteEntry); break;
    case kHouseholdBin:
    case kNeighborhoodBin: screen.setChecked(window, true); break;
    case kPreviousPage:
    case kNextPage:
        if (entry_) {
            entry_ = screen.id(window) == kNextPage ? *entry_ + 1 : *entry_ - std::min<std::size_t>(*entry_, 1);
            showAlbumEntry(screen);
        }
        break;
    case kCellButton:
        if (const auto item = snapshotCells_.itemAt(window)) {
            pickSnapshot(screen, *item);
        } else if (const auto entry = entryCells_.itemAt(window)) {
            entry_ = *entry;
            showEntryCells(screen);
            showOrganizeButtons(screen);
        }
        break;
    case kBlogButton:
        if (const auto item = blogCells_.itemAt(window)) {
            entry_ = *item;
            blogCells_.show(setup_.album.entries.size(),
                            [&](int cell, std::size_t index) { screen.setChecked(screen.find(cell, kBlogButton), index == entry_); });
        }
        break;
    default:
        if (snapshotCells_.clicked(window)) {
            showSnapshots(screen);
        } else if (entryCells_.clicked(window)) {
            showEntryCells(screen);
        } else if (blogCells_.clicked(window)) {
            showBlog(screen);
        }
        break;
    }
    return false;
}

bool StoryEditorDialog::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0) {
        return false;
    }
    const bool key = e.type == Type::KeyDown, left = e.button == pf::MouseButton::Left;
    if (message_.isOpen()) {
        if (key && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            answer(screen, e.key == pf::Key::Return);
        }
        return key || e.type == Type::Text;
    }
    const std::uint64_t ms = pf::ticksNs() / 1'000'000;
    const auto boxes = shownBoxes();
    if (key || e.type == Type::Text) {
        if (key && e.key == pf::Key::Escape) {
            closeAsked_ = !e.repeat;
            return true;
        }
        for (DescriptionBox* box : boxes) {
            if (box->focused() && key) {
                box->key(screen, e.key, e.shift, e.ctrl);
            } else if (box->focused()) {
                box->type(screen, e.text);
            }
        }
        followTexts(screen);
        return true;
    }
    if (page_ == Page::Organize ? snapshotBar_.mouseEvent(screen, e, x, y, ms) || entryBar_.mouseEvent(screen, e, x, y, ms)
                                : page_ == Page::Blog && blogBar_.mouseEvent(screen, e, x, y, ms)) {
        return true;
    }
    if (e.type == Type::MouseDown && left) {
        DescriptionBox* pressed = nullptr;
        for (DescriptionBox* box : boxes) {
            if (pressed == nullptr && box->mouseDown(screen, x, y, ms, e.shift)) {
                pressed = box;
            }
        }
        for (DescriptionBox* box : boxes) {
            if (box != pressed && box->focused()) {
                box->unfocus(screen);
            }
        }
        if (pressed != nullptr && pressed->focused()) {
            pf::startTextInput();
        }
        followTexts(screen);
        return pressed != nullptr;
    }
    bool held = false;
    for (DescriptionBox* box : boxes) {
        if (e.type == Type::MouseMotion) {
            held = held || box->holdsMouse();
            box->mouseMove(screen, x, y);
        } else if (e.type == Type::MouseUp && left) {
            held = held || box->holdsMouse();
            box->mouseUp(screen, x, y);
        } else if (e.type == Type::MouseWheel && box->wheel(screen, x, y, static_cast<int>(std::lround(e.wheel * 120)))) {
            return true;
        }
    }
    return held;
}

bool StoryEditorDialog::takeCloseAsked() {
    return std::exchange(closeAsked_, false);
}

void StoryEditorDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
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
    if (page_ == Page::Organize) {
        if (follow(snapshotBar_, snapshotCells_)) {
            showSnapshots(screen);
        }
        if (follow(entryBar_, entryCells_)) {
            showEntryCells(screen);
        }
    } else if (page_ == Page::Blog && follow(blogBar_, blogCells_)) {
        leaveTexts(screen);
        showBlog(screen);
    }
    for (DescriptionBox* box : shownBoxes()) {
        box->tick(screen, ms);
    }
}

} // namespace app
