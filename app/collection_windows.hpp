#pragma once

#include "collection_page.hpp"
#include "formats/tga.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "scene/collection_edit.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The part the windows below share: a script shown in the middle of the screen that keeps the mouse
// from everything under it.
class CollectionWindow {
public:
    bool isOpen() const { return root_ >= 0; }

protected:
    bool openScript(ts2::ui::Screen& screen, std::uint32_t script);
    void closeScript();
    // The window's own child with this id. The cells inside its page use some of the same ids.
    int own(std::uint32_t id) const;
    // The id of a window when it is the window's own child, 0 for any other.
    std::uint32_t ownId(int window) const;

    ts2::ui::Screen* screen_ = nullptr;
    int root_ = -1;

private:
    int modalBefore_ = -1;
};

// The window that makes a collection or changes one (UI script 0xFEED3000): its name, its icon and
// whether homes, community lots or both show it. Accept needs a name and an icon.
class MakeCollectionWindow : public CollectionWindow {
public:
    struct Answer {
        std::string name;
        std::optional<std::size_t> icon;  // the place among the icons offered, none when it keeps its own
        std::uint32_t kind = 0;           // see ts2::scene::kHomeCollection
    };
    // An empty name starts a new collection. False when the script is missing.
    bool open(ts2::ui::Screen& screen, const std::string& name, std::uint32_t kind, const std::vector<ts2::tga::Pixels>& icons);
    void close();
    // A released button. True when it answers: then `answer` is empty for Cancel.
    bool clicked(int window, std::optional<Answer>& answer);
    // The keyboard, and the mouse at (x, y) in UI pixels.
    void event(const ts2::platform::Event& e, int x, int y);
    void tick();

private:
    void showKind();
    void showAccept();

    NameBox name_;
    CollectionPage icons_;
    bool hasIcon_ = false;
    std::uint32_t kind_ = 0;
};

// The window that puts a collection's items or the collections themselves in order (UI script
// 0xFEED3001). Four buttons move the one chosen, and so do the arrow keys.
class OrganizeWindow : public CollectionWindow {
public:
    bool open(ts2::ui::Screen& screen, bool collections);
    void close();
    // Shows the list as it is now, with the entry at `chosen` picked.
    void setEntries(std::vector<CollectionPage::Entry> entries, std::optional<std::size_t> chosen);
    // The entry picked, which a move is for.
    std::optional<std::size_t> chosen() const { return page_.chosen(); }
    // A released button. True for Accept, which only closes the window, as each move is kept at once.
    bool clicked(int window);
    void event(const ts2::platform::Event& e, int x, int y);
    void tick() { page_.tick(); }
    // The move just asked for, once.
    std::optional<ts2::scene::CollectionMove> takeMove() { return std::exchange(move_, std::nullopt); }
    void showPictures(const std::function<const ts2::tga::Pixels*(std::size_t place)>& picture) { page_.showPictures(picture); }

private:
    bool canMove(ts2::scene::CollectionMove move) const;
    void showButtons();

    CollectionPage page_;
    std::optional<ts2::scene::CollectionMove> move_;
};

// The window that asks which collection an item goes in (UI script 0x8CABEAEC). Those that have it
// already can't be chosen.
class ChooseCollectionWindow : public CollectionWindow {
public:
    bool open(ts2::ui::Screen& screen);
    void close();
    void setEntries(std::vector<CollectionPage::Entry> entries, std::optional<std::size_t> chosen);
    // The id of the collection chosen, if any.
    std::optional<std::uint64_t> chosenId() const;
    enum class Click { None, Accept, Cancel, New, Delete };
    Click clicked(int window);
    void event(const ts2::platform::Event& e, int x, int y);
    void tick() { page_.tick(); }

private:
    void showButtons();

    CollectionPage page_;
};

} // namespace app
