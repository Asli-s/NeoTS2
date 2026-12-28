#pragma once

#include "audio/system.hpp"
#include "dialog_box.hpp"
#include "platform/platform.hpp"
#include "station_editor.hpp"
#include "text_list.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace app {

// The Custom Radio Stations window (UI script 0x0BB40025).
class CustomStationsWindow {
public:
    // `music` must outlive the open window.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::audio::System& music);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // False for a mouse event the window's buttons should get (see clicked).
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void clicked(ts2::ui::Screen& screen, int window);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);
    bool takeMusicOn() { return editor_.takeMusicOn(); }

private:
    void showStations(ts2::ui::Screen& screen);
    void showButtons(ts2::ui::Screen& screen);
    void openEditor(ts2::ui::Screen& screen, std::optional<std::size_t> station);
    void askDelete(ts2::ui::Screen& screen);
    void answerDelete(ts2::ui::Screen& screen, bool yes);

    ts2::audio::System* music_ = nullptr;
    int width_ = 0, height_ = 0;
    int root_ = -1, modalBefore_ = -1;
    TextList stations_;
    StationEditor editor_;
    DialogBox deleteAsk_;
};

} // namespace app
