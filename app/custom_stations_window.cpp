#include "custom_stations_window.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40025, kConstants = 0xFFFF;
constexpr std::uint32_t kList = 0x200, kEdit = 0x211, kNew = 0x212, kDelete = 0xEC80057A, kAccept = 0xA6003;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kDeleteTitle = 0xBB410044, kDeleteText = 0xBB410045;
constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2;

} // namespace

bool CustomStationsWindow::open(ts2::ui::Screen& screen, int width, int height, ts2::audio::System& music) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    // The script's second top window holds only constants.
    screen.remove(screen.findTop(kConstants));
    const int list = screen.find(root_, kList);
    if (list < 0) {
        screen.remove(root_);
        root_ = -1;
        return false;
    }
    music_ = &music;
    width_ = width;
    height_ = height;
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    stations_.attach(screen, list);
    showStations(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void CustomStationsWindow::close(ts2::ui::Screen& screen) {
    deleteAsk_.close(screen);
    editor_.close(screen);
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    music_ = nullptr;
}

void CustomStationsWindow::showStations(ts2::ui::Screen& screen) {
    stations_.setRows(screen, music_->customStationNames());
    showButtons(screen);
}

void CustomStationsWindow::showButtons(ts2::ui::Screen& screen) {
    for (const std::uint32_t button : {kEdit, kDelete}) {
        screen.setEnabled(screen.find(root_, button), stations_.picked() >= 0);
    }
}

void CustomStationsWindow::openEditor(ts2::ui::Screen& screen, std::optional<std::size_t> station) {
    editor_.open(screen, width_, height_, *music_, station);
}

void CustomStationsWindow::askDelete(ts2::ui::Screen& screen) {
    auto& data = screen.data();
    deleteAsk_.open(screen, width_, height_, data.text(kUiText, kDeleteTitle), data.text(kUiText, kDeleteText),
                    {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}});
}

void CustomStationsWindow::answerDelete(ts2::ui::Screen& screen, bool yes) {
    deleteAsk_.close(screen);
    if (yes && stations_.picked() >= 0) {
        music_->removeCustomStation(static_cast<std::size_t>(stations_.picked()));
        showStations(screen);
    }
}

void CustomStationsWindow::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return;
    }
    if (deleteAsk_.isOpen()) {
        if (const auto button = deleteAsk_.clicked(screen, window)) {
            answerDelete(screen, *button == kYes);
        }
        return;
    }
    if (editor_.isOpen()) {
        editor_.clicked(screen, window);
        if (!editor_.isOpen()) {
            showStations(screen);
        }
        return;
    }
    if (stations_.clicked(screen, window)) {
        showButtons(screen);
        return;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept) {
        close(screen);
    } else if (id == kNew) {
        screen.setChecked(window, false);
        openEditor(screen, std::nullopt);
    } else if (id == kEdit && stations_.picked() >= 0) {
        openEditor(screen, static_cast<std::size_t>(stations_.picked()));
    } else if (id == kDelete && stations_.picked() >= 0) {
        askDelete(screen);
    }
}

bool CustomStationsWindow::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0) {
        return false;
    }
    const bool key = e.type == Type::KeyDown, left = e.button == pf::MouseButton::Left;
    if (deleteAsk_.isOpen()) {
        if (key && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            answerDelete(screen, e.key == pf::Key::Return);
        }
        return key || e.type == Type::Text || e.type == Type::MouseWheel;
    }
    if (editor_.isOpen()) {
        const bool took = editor_.event(screen, e, x, y);
        if (!editor_.isOpen()) {
            showStations(screen);
        }
        return took;
    }
    ListBoxRows& list = stations_.box();
    switch (e.type) {
    case Type::KeyDown:
        if (e.key == pf::Key::Escape && !e.repeat) {
            close(screen);
        }
        return true;
    case Type::Text: return true;
    case Type::MouseDown: return left && list.mouseDown(x, y, pf::ticksNs() / 1'000'000);
    case Type::MouseMotion: list.mouseMove(x, y); return list.holdsMouse();
    case Type::MouseUp: {
        const bool held = left && list.holdsMouse();
        if (left) {
            list.mouseUp(x, y);
        }
        return held;
    }
    case Type::MouseWheel:
        if (e.wheel != 0) {
            list.wheel(x, y, e.wheel < 0 ? -1 : 1);
        }
        return true;
    default: return false;
    }
}

void CustomStationsWindow::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        stations_.box().tick(ms);
        editor_.tick(screen, ms);
    }
}

} // namespace app
