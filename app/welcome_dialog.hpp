#pragma once

#include "content/ui_data.hpp"
#include "formats/ui_script.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace app {

// The "Welcome to <pack>!" dialog the game shows once a neighborhood's first load made a pack's
// sub-neighborhood: the UI script that UI script 0xCC870A1B's table of constants names
// "InstalledScript_<pack>", in the middle of the screen until its OK button is clicked. The game
// shows none for pack 10 (Bon Voyage) or a pack whose entry is 0.
class WelcomeDialog {
public:
    void open(ts2::ui::Screen& screen, int width, int height, std::uint32_t pack) {
        close(screen);
        constexpr std::uint32_t kBonVoyage = 10;
        if (pack == 0 || pack == kBonVoyage) {
            return;
        }
        const std::uint32_t script = installedScript(screen, pack);
        if (script == 0) {
            return;
        }
        root_ = screen.load(kScripts, script, 0, 0);
        if (root_ < 0) {
            return;
        }
        screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
        modalBefore_ = screen.modal();
        screen.raise(root_);
        screen.setModal(root_);
    }

    // Whether `window` is the dialog's OK button, the only button each pack's dialog has. Its id
    // differs by pack (0xC3, or 0x0A in University's).
    bool clicked(ts2::ui::Screen& screen, int window) const { return root_ >= 0 && window >= 0 && screen.parent(window) == root_; }

    void close(ts2::ui::Screen& screen) {
        if (root_ >= 0) {
            screen.remove(root_);
            screen.setModal(modalBefore_);
            root_ = -1;
            modalBefore_ = -1;
        }
    }

    bool isOpen() const { return root_ >= 0; }

private:
    static constexpr std::uint32_t kScripts = 0xA99D8A11, kConstants = 0xCC870A1B;
    // The constants script's table of the packs' dialogs ("(Associate NBH) Nag Dialogs").
    static constexpr std::uint32_t kPackDialogs = 0x50885654;

    // The script "InstalledScript_<pack>" names in the table of constants, 0 for none. The constants
    // script is read, not shown: it has several top windows of tables.
    static std::uint32_t installedScript(ts2::ui::Screen& screen, std::uint32_t pack) {
        const auto windows = screen.data().script(kScripts, kConstants);
        const ts2::ui::Window* table = windows ? findWindow(*windows, kPackDialogs) : nullptr;
        if (table == nullptr) {
            return 0;
        }
        const std::string key = "InstalledScript_" + std::to_string(pack) + "=";
        std::uint32_t script = 0;
        for (const ts2::ui::Window& line : table->children) {
            const std::string text = line.text("caption");
            if (text.starts_with(key)) {
                script = static_cast<std::uint32_t>(std::strtoul(text.c_str() + key.size(), nullptr, 16));
            }
        }
        return script;
    }

    static const ts2::ui::Window* findWindow(const std::vector<ts2::ui::Window>& windows, std::uint32_t id) {
        for (const ts2::ui::Window& w : windows) {
            if (w.number("id") == id) {
                return &w;
            }
            if (const ts2::ui::Window* found = findWindow(w.children, id)) {
                return found;
            }
        }
        return nullptr;
    }

    int root_ = -1;
    int modalBefore_ = -1;
};

} // namespace app
