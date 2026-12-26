#pragma once

#include "cell_list.hpp"
#include "content/photo_album.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The cells that show photos, cut to the cell's shape, with the sign of the kind of vacation they
// were taken on. Thumbnails already read are kept, cut to the cell, while the window is open.
class PhotoCells {
public:
    void open(ts2::ui::Screen& screen, std::filesystem::path storytelling);
    void show(ts2::ui::Screen& screen, int cell, const ts2::content::AlbumPhoto& photo, bool picked, const std::string& tip);
    // The photo's full picture in the large frame.
    void showLarge(ts2::ui::Screen& screen, int root, const ts2::content::AlbumPhoto& photo);
    void close();

private:
    const ts2::tga::Pixels& thumbnail(ts2::ui::Screen& screen, const ts2::content::AlbumPhoto& photo);

    std::filesystem::path storytelling_;
    ts2::tga::Pixels shape_;
    std::map<std::filesystem::path, ts2::tga::Pixels> thumbnails_;
};

// The photo organizer (Dialog type 0x48, UI script 0xACDC4000): the photos the household's cameras
// took, and a new album they can be added to. The player orders the album or a print of one photo.
class PhotoOrganizerDialog {
public:
    struct Setup {
        std::filesystem::path storytelling;
        std::uint32_t album = 0;     // the household's, whose photos are listed
        std::uint32_t newAlbum = 0;  // the number of the album being put together
        std::string owner;           // the photos' tip
        std::int32_t albumPrice = 0, printPrice = 0;
    };
    enum class Answer { None, Closed, Album, Print };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Setup setup, std::int32_t funds);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    Answer clicked(ts2::ui::Screen& screen, int window);
    // The mouse on the scroll bars. True when one took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms, std::int32_t funds);

    const std::vector<ts2::content::AlbumPhoto>& albumPhotos() const { return chosen_; }
    // The photo picked among the snapshots, the one a print shows.
    std::optional<ts2::content::AlbumPhoto> picked() const;
    std::uint32_t newAlbum() const { return setup_.newAlbum; }
    // Keeps the new album's photo files when the window closes, once the album is ordered.
    void keepAlbum() { keepsAlbum_ = true; }

private:
    // Lists the photos again without those in the new album. The pick stays on its photo.
    void showSnapshots(ts2::ui::Screen& screen);
    // Shows the album's cells with their pick. The first photo is picked when none is.
    void showAlbum(ts2::ui::Screen& screen);
    void showAlbumCells(ts2::ui::Screen& screen);
    void showButtons(ts2::ui::Screen& screen);
    void add(ts2::ui::Screen& screen);
    void removePicked(ts2::ui::Screen& screen);
    void movePicked(ts2::ui::Screen& screen, bool down);

    int root_ = -1, modalBefore_ = -1;
    Setup setup_;
    std::int32_t funds_ = 0;
    bool keepsAlbum_ = false;
    PhotoCells photos_;
    CellList snapshotCells_, albumCells_;
    GameScrollBar snapshotBar_, albumBar_;
    std::vector<ts2::content::AlbumPhoto> snapshots_, chosen_;
    std::optional<std::size_t> snapshot_, entry_;  // the picks in the two lists
};

// A photo album being looked at (Dialog type 0x49, UI script 0xACDC4001).
class PhotoAlbumDialog {
public:
    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::filesystem::path& storytelling,
              std::vector<ts2::content::AlbumPhoto> album);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // True when the click closes the window.
    bool clicked(ts2::ui::Screen& screen, int window);

private:
    void pick(ts2::ui::Screen& screen, std::size_t photo);

    int root_ = -1, modalBefore_ = -1;
    PhotoCells photos_;
    CellList cells_;
    std::vector<ts2::content::AlbumPhoto> album_;
};

} // namespace app
