#pragma once

#include "audio/custom_stations.hpp"
#include "audio/system.hpp"
#include "description_box.hpp"
#include "options_list.hpp"
#include "platform/platform.hpp"
#include "text_list.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The Create Custom Radio Station window (UI script 0x0BB40024).
class StationEditor {
public:
    // `edited` is the place of the player's station to change, none for a new one. `music` must outlive the window.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::audio::System& music, std::optional<std::size_t> edited);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void clicked(ts2::ui::Screen& screen, int window);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);
    bool takeMusicOn() { return std::exchange(musicOn_, false); }

private:
    void addCategories(ts2::ui::Screen& screen);
    void placeCategories(ts2::ui::Screen& screen);
    void showCategorySongs();
    void showPlaying();
    void showSongs(ts2::ui::Screen& screen);
    void showMoves(ts2::ui::Screen& screen);
    void checkSave(ts2::ui::Screen& screen, bool needsSongs);
    void changed(ts2::ui::Screen& screen);
    void addSong(ts2::ui::Screen& screen);
    void removeSong(ts2::ui::Screen& screen);
    void moveSong(ts2::ui::Screen& screen, int by);
    void play(const std::vector<ts2::audio::MusicSong>& songs, int row);
    void save(ts2::ui::Screen& screen);
    bool buttonClicked(ts2::ui::Screen& screen, std::uint32_t id);

    ts2::audio::System* music_ = nullptr;
    std::optional<std::size_t> edited_;
    int root_ = -1, modalBefore_ = -1;
    DescriptionBox name_;
    std::vector<std::string> categories_;
    std::vector<int> categoryButtons_;
    int categoryBox_ = -1, top_ = 0, category_ = 0;
    std::vector<ts2::audio::MusicSong> categorySongs_, songs_;
    OptionsList categoryList_;
    TextList songList_;
    bool musicOn_ = false;
};

} // namespace app
