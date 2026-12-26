#pragma once

#include "cell_list.hpp"
#include "content/photo_album.hpp"
#include "content/story_album.hpp"
#include "description_box.hpp"
#include "dialog_box.hpp"
#include "game_scroll_bar.hpp"
#include "photo_album_dialogs.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

struct StoryFrame {
    std::uint32_t frame, picture, shape;
};

class StoryEditorDialog {
public:
    struct Setup {
        std::filesystem::path storytelling;
        ts2::content::StoryAlbum album;
        std::string defaultTitle;
        std::string owner;
        bool household = false;
        std::uint32_t noSnapshotsText = 0;
    };

    bool open(ts2::ui::Screen& screen, int width, int height, Setup setup);
    bool save(ts2::ui::Screen& screen);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    bool clicked(ts2::ui::Screen& screen, int window);
    bool takeCloseAsked();
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    enum class Page { Organize, Album, Blog };
    enum class Asked { Nothing, DeleteSnapshot, DeleteEntry, LoseChanges };

    void showPage(ts2::ui::Screen& screen, Page page);
    bool writeChanges();
    void showSnapshots(ts2::ui::Screen& screen);
    void showEntryCells(ts2::ui::Screen& screen);
    void showPreview(ts2::ui::Screen& screen);
    void showOrganizeButtons(ts2::ui::Screen& screen);
    void showAlbumEntry(ts2::ui::Screen& screen);
    void showBlog(ts2::ui::Screen& screen);

    void pickSnapshot(ts2::ui::Screen& screen, std::size_t index);
    void add(ts2::ui::Screen& screen);
    void moveEntry(ts2::ui::Screen& screen, bool down);
    void ask(ts2::ui::Screen& screen, Asked what);
    void answer(ts2::ui::Screen& screen, bool yes);
    void deleteSnapshot(ts2::ui::Screen& screen);
    void deleteEntry(ts2::ui::Screen& screen);

    struct Caption {
        int box = -1;
        std::optional<std::size_t> entry;
        DescriptionBox text;
        bool hint = false;
    };
    void showCaption(ts2::ui::Screen& screen, Caption& caption, std::optional<std::size_t> entry);
    void followCaption(ts2::ui::Screen& screen, Caption& caption);
    void followTexts(ts2::ui::Screen& screen);
    void leaveTexts(ts2::ui::Screen& screen);
    std::vector<DescriptionBox*> shownBoxes();

    std::string entryText(ts2::ui::Screen& screen, const ts2::content::StoryEntry& entry) const;
    std::optional<ts2::tga::Pixels> entryPicture(const ts2::content::StoryEntry& entry) const;
    const ts2::tga::Pixels& blogPicture(ts2::ui::Screen& screen, const ts2::content::StoryEntry& entry, const ts2::tga::Pixels& shape);
    void showInFrame(ts2::ui::Screen& screen, const std::array<StoryFrame, 3>& frames, const std::optional<ts2::tga::Pixels>& picture);
    void setVisible(ts2::ui::Screen& screen, std::uint32_t id, bool visible);
    void setEnabled(ts2::ui::Screen& screen, std::uint32_t id, bool enabled);

    int root_ = -1, modalBefore_ = -1, width_ = 0, height_ = 0;
    Setup setup_;
    ts2::content::StoryAlbum saved_;
    bool losesChanges_ = false;
    Page page_ = Page::Organize;
    PhotoCells photos_;
    CellList snapshotCells_, entryCells_, blogCells_;
    GameScrollBar snapshotBar_, entryBar_, blogBar_;
    std::vector<ts2::content::AlbumPhoto> snapshots_;
    std::optional<std::size_t> snapshot_, entry_;
    DescriptionBox title_;
    Caption caption_;
    std::vector<Caption> blogCaptions_;
    std::map<std::string, ts2::tga::Pixels> blogPictures_;
    DialogBox message_;
    Asked asked_ = Asked::Nothing;
    bool closeAsked_ = false;
};

} // namespace app
