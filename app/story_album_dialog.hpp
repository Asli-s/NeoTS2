#pragma once

#include "content/story_album.hpp"
#include "description_box.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace app {

// The neighborhood's story album, "Welcome to <neighborhood>!" (UI script 0x49001030), as the game
// opens it on a neighborhood's first visit: a page at a time, its picture beside its text, with "1 of
// 4" and arrows to the pages before and after. An album with no pages shows the script's "There is
// no story for this Neighborhood" instead. Edit Neighborhood Story opens the Story Mode editor in
// the game, which is not ported, so it does nothing. OK closes it.
class StoryAlbumDialog {
public:
    void open(ts2::ui::Screen& screen, int width, int height, const std::string& neighborhood, std::vector<ts2::content::StoryPage> pages);
    // Turns the page or closes the dialog for a click on its arrows or its OK.
    void clicked(ts2::ui::Screen& screen, int window);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    int root() const { return root_; }

private:
    void showPage(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    std::vector<ts2::content::StoryPage> pages_;
    std::size_t page_ = 0;
    DescriptionBox text_;
};

} // namespace app
