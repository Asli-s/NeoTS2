#include "station_editor.hpp"

#include "audio_options_panel.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <format>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40024, kConstants = 0xFFFF;
constexpr std::uint32_t kName = 0x2002, kSave = 0xA6002, kCancel = 0xA6003;
constexpr std::uint32_t kCategoryBox = 0x400, kCategoryTemplate = 0x201, kUp = 0x2AA, kDown = 0x2BB;
constexpr std::uint32_t kCategoryList = 0x297, kCategoryBar = 0x299, kAdd = 0x2000;
constexpr std::uint32_t kSongList = 0x6000, kRemove = 0xEC80057A, kMoveUp = 0x2FF, kMoveDown = 0x2EE, kPlay = 0x2CC, kPause = 0x2DD;
constexpr std::size_t kMostName = 48;
constexpr int kCategoryX = -2, kCategoryY = 4, kCategoryWidth = 120, kCategoryHeight = 22, kCategoryRows = 10;
constexpr std::uint32_t kFirstCategoryId = 0x00B10000;  // window id, leakcheck: ok

} // namespace

bool StationEditor::open(ts2::ui::Screen& screen, int width, int height, ts2::audio::System& music, std::optional<std::size_t> edited) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    // The script's second top window holds only constants.
    screen.remove(screen.findTop(kConstants));
    const int box = screen.find(root_, kName), left = screen.find(root_, kCategoryList), right = screen.find(root_, kSongList);
    categoryBox_ = screen.find(root_, kCategoryBox);
    if (box < 0 || left < 0 || right < 0 || categoryBox_ < 0) {
        screen.remove(root_);
        root_ = -1;
        return false;
    }
    music_ = &music;
    edited_ = edited;
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    // Only samples, as the lists make their own.
    screen.setVisible(screen.find(root_, kCategoryBar), false);
    screen.setVisible(screen.find(root_, kCategoryTemplate), false);
    OptionsList::RowStyle rows = AudioOptionsPanel::songRows({294, -3, 256});
    rows.dots = false;
    categoryList_.attach(screen, left, rows);
    songList_.attach(screen, right);

    std::string name = screen.text(box);
    songs_.clear();
    if (edited) {
        songs_ = music.customSongs(*edited);
        const auto names = music.customStationNames();
        if (*edited < names.size() && !names[*edited].empty()) {
            name = names[*edited];
        }
    }
    name_.attach(screen, box, kMostName, true);
    name_.setText(screen, name);

    categories_ = music.categoriesWithSongs();
    top_ = category_ = 0;
    addCategories(screen);
    showCategorySongs();
    showSongs(screen);
    changed(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    name_.selectAll(screen);
    return true;
}

void StationEditor::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = categoryBox_ = -1;
    categoryButtons_.clear();
    categories_.clear();
    categorySongs_.clear();
    songs_.clear();
    music_ = nullptr;
}

void StationEditor::addCategories(ts2::ui::Screen& screen) {
    categoryButtons_.clear();
    for (const std::string& category : categories_) {
        const ts2::ui::Window button{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstCategoryId + categoryButtons_.size())},
                                      {"area", std::format("(0,0,{},{})", kCategoryWidth, kCategoryHeight)}, {"image", "{499db772,0bb40041}"},
                                      {"style", "toggle"}, {"showcaption", "yes"}, {"font", "OptionsText"}, {"colorfontnormal", "(5,6,113)"},
                                      {"colorfonthilited", "(204,214,255)"}, {"gutters", "(8,3,8,3)"}, {"align", "left"}},
                                     {}};
        const int made = screen.addWindows({button}, 0, 0, categoryBox_);
        screen.setText(made, AudioOptionsPanel::stationTitle(music_, category));
        categoryButtons_.push_back(made);
    }
    placeCategories(screen);
}

void StationEditor::placeCategories(ts2::ui::Screen& screen) {
    const int count = static_cast<int>(categoryButtons_.size());
    for (int i = 0; i < count; ++i) {
        const int button = categoryButtons_[static_cast<std::size_t>(i)], row = i - top_;
        screen.setVisible(button, row >= 0 && row < kCategoryRows);
        screen.move(button, kCategoryX, kCategoryY + row * kCategoryHeight);
        screen.setChecked(button, i == category_);
    }
    screen.setEnabled(screen.find(root_, kUp), top_ > 0);
    screen.setEnabled(screen.find(root_, kDown), top_ + kCategoryRows < count);
}

void StationEditor::showCategorySongs() {
    categorySongs_.clear();
    if (category_ >= 0 && category_ < static_cast<int>(categories_.size())) {
        categorySongs_ = music_->musicSongs(categories_[static_cast<std::size_t>(category_)]);
    }
    std::erase_if(categorySongs_, [](const ts2::audio::MusicSong& song) { return song.title.empty(); });
    AudioOptionsPanel::sortByTitle(categorySongs_);
    std::vector<std::string> titles;
    for (const ts2::audio::MusicSong& song : categorySongs_) {
        titles.push_back(song.title);
    }
    categoryList_.setRows(titles);
    const std::uint32_t playing = music_->previewedSong();
    const auto found = playing != 0 ? std::ranges::find(categorySongs_, playing, &ts2::audio::MusicSong::id) : categorySongs_.end();
    if (found != categorySongs_.end()) {
        categoryList_.pick(static_cast<int>(found - categorySongs_.begin()));
    }
    showPlaying();
}

void StationEditor::showPlaying() {
    const std::uint32_t playing = music_->previewedSong();
    const auto found = playing != 0 ? std::ranges::find(categorySongs_, playing, &ts2::audio::MusicSong::id) : categorySongs_.end();
    categoryList_.setPlaying(found != categorySongs_.end() ? static_cast<int>(found - categorySongs_.begin()) : -1);
}

void StationEditor::showSongs(ts2::ui::Screen& screen) {
    std::vector<std::string> titles;
    for (const ts2::audio::MusicSong& song : songs_) {
        titles.push_back(song.title);
    }
    songList_.setRows(screen, titles);
    showMoves(screen);
}

void StationEditor::showMoves(ts2::ui::Screen& screen) {
    const int row = songList_.picked(), last = static_cast<int>(songs_.size()) - 1;
    screen.setEnabled(screen.find(root_, kRemove), row >= 0);
    screen.setEnabled(screen.find(root_, kMoveUp), row > 0);
    screen.setEnabled(screen.find(root_, kMoveDown), row >= 0 && row < last);
}

void StationEditor::checkSave(ts2::ui::Screen& screen, bool needsSongs) {
    screen.setEnabled(screen.find(root_, kSave), ts2::audio::goodStationName(name_.text()) && (!needsSongs || !songs_.empty()));
}

void StationEditor::changed(ts2::ui::Screen& screen) {
    screen.setEnabled(screen.find(root_, kAdd), songs_.size() <= ts2::audio::kMostSongsToAdd);
    checkSave(screen, true);
}

void StationEditor::addSong(ts2::ui::Screen& screen) {
    const int row = categoryList_.picked();
    if (row < 0 || row >= static_cast<int>(categorySongs_.size()) || songs_.size() > ts2::audio::kMostSongsToAdd) {
        return;
    }
    songs_.push_back(categorySongs_[static_cast<std::size_t>(row)]);
    songList_.addRow(screen, songs_.back().title);
    showMoves(screen);
    changed(screen);
}

void StationEditor::removeSong(ts2::ui::Screen& screen) {
    const int row = songList_.picked();
    if (row < 0 || row >= static_cast<int>(songs_.size())) {
        return;
    }
    songs_.erase(songs_.begin() + row);
    showSongs(screen);
    changed(screen);
}

void StationEditor::moveSong(ts2::ui::Screen& screen, int by) {
    const int row = songList_.picked(), to = row + by, count = static_cast<int>(songs_.size());
    if (row < 0 || row >= count || to < 0 || to >= count) {
        return;
    }
    std::swap(songs_[static_cast<std::size_t>(row)], songs_[static_cast<std::size_t>(to)]);
    showSongs(screen);
    songList_.pick(screen, to);
    showMoves(screen);
}

void StationEditor::play(const std::vector<ts2::audio::MusicSong>& songs, int row) {
    if (row < 0 || row >= static_cast<int>(songs.size())) {
        return;
    }
    musicOn_ = true;
    const ts2::audio::MusicSong& song = songs[static_cast<std::size_t>(row)];
    music_->previewCustomSong({song.id, song.id2});
}

void StationEditor::save(ts2::ui::Screen& screen) {
    ts2::audio::CustomStation station{name_.text(), {}};
    for (const ts2::audio::MusicSong& song : songs_) {
        station.songs.push_back({song.id, song.id2});
    }
    music_->saveCustomStation(edited_, std::move(station));
    close(screen);
}

bool StationEditor::buttonClicked(ts2::ui::Screen& screen, std::uint32_t id) {
    switch (id) {
    case kSave: save(screen); return true;
    case kCancel: close(screen); return true;
    case kUp:
    case kDown: {
        const int by = id == kUp ? -1 : 1, top = top_ + by;
        if (top >= 0 && top + kCategoryRows <= static_cast<int>(categories_.size())) {
            top_ = top;
            category_ += by;
            placeCategories(screen);
            showCategorySongs();
        }
        return true;
    }
    case kAdd: addSong(screen); return true;
    case kRemove: removeSong(screen); return true;
    case kMoveUp: moveSong(screen, -1); return true;
    case kMoveDown: moveSong(screen, 1); return true;
    case kPlay:
    case kPause:
        if (id == kPlay) {
            play(songs_, songList_.picked());
        } else {
            music_->stopPreview();
        }
        screen.setChecked(screen.find(root_, id), false);
        return true;
    default: return false;
    }
}

void StationEditor::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return;
    }
    if (const auto found = std::ranges::find(categoryButtons_, window); found != categoryButtons_.end()) {
        category_ = static_cast<int>(found - categoryButtons_.begin());
        placeCategories(screen);
        showCategorySongs();
    } else if (songList_.clicked(screen, window)) {
        showMoves(screen);
    } else if (categoryList_.clicked(window)) {
        if (categoryList_.asked() == OptionsList::Asked::Play) {
            play(categorySongs_, categoryList_.picked());
        } else if (categoryList_.asked() == OptionsList::Asked::Stop) {
            music_->stopPreview();
        }
    } else {
        buttonClicked(screen, screen.id(window));
    }
}

bool StationEditor::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0) {
        return false;
    }
    const std::uint64_t ms = pf::ticksNs() / 1'000'000;
    const bool left = e.button == pf::MouseButton::Left;
    switch (e.type) {
    case Type::KeyDown:
    case Type::Text:
        if (e.type == Type::KeyDown && e.key == pf::Key::Escape) {
            if (!e.repeat) {
                close(screen);
            }
            return true;
        }
        {
            const std::string before = name_.text();
            if (e.type == Type::Text) {
                name_.type(screen, e.text);
            } else {
                name_.key(screen, e.key, e.shift, e.ctrl);
            }
            // The original asks only for a good name here, so typing lights Save on a station without songs.
            if (name_.text() != before) {
                checkSave(screen, false);
            }
        }
        return true;
    case Type::MouseDown:
        if (!left) {
            return false;
        }
        if (name_.mouseDown(screen, x, y, ms, e.shift)) {
            pf::startTextInput();
            return true;
        }
        return categoryList_.mouseDown(x, y, ms) || songList_.box().mouseDown(x, y, ms);
    case Type::MouseMotion: {
        name_.mouseMove(screen, x, y);
        categoryList_.mouseMove(x, y);
        songList_.box().mouseMove(x, y);
        return name_.holdsMouse() || categoryList_.holdsMouse() || songList_.box().holdsMouse();
    }
    case Type::MouseUp: {
        const bool held = left && (name_.holdsMouse() || categoryList_.holdsMouse() || songList_.box().holdsMouse());
        if (left) {
            name_.mouseUp(screen, x, y);
            categoryList_.mouseUp(x, y);
            songList_.box().mouseUp(x, y);
        }
        return held;
    }
    case Type::MouseWheel:
        if (e.wheel != 0) {
            const int delta = e.wheel < 0 ? -1 : 1;
            if (!categoryList_.wheel(x, y, delta)) {
                songList_.box().wheel(x, y, delta);
            }
        }
        return true;
    default: return false;
    }
}

void StationEditor::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        name_.tick(screen, ms);
        categoryList_.tick(ms);
        songList_.box().tick(ms);
        showPlaying();
    }
}

} // namespace app
