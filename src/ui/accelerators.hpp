#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

namespace ts2::ui {

// The game's keyboard accelerator tables (resource type 0xA2E3D533 in ui.package, group 0x8CA033A2).
// Each is text, one binding a line: the key on the left of "=", then the command's number and up to
// three numbers more, then the command's name in quotes. A line starting with a semicolon or two
// slashes is a comment.
class Accelerators {
public:
    static constexpr std::uint32_t kType = 0xA2E3D533, kGroup = 0x8CA033A2;

    // The table instances by the game modes they bind.
    static constexpr std::uint32_t kMostModes = 0x6A9362F2, kNeighborhood = 0x6A9362F3, kLot = 0x6A9362F5,
                                   kObjectTools = 0x6A9362F6;

    // A key's code: the Windows virtual-key code with the modifier bits below.
    static constexpr std::uint32_t kShift = 0x10000, kControl = 0x20000, kAlt = 0x40000, kRelease = 0x10000000;

    struct Binding {
        std::uint32_t command = 0;
        std::int32_t param = 0;  // the number after the command, 0 when there is none
    };

    // Reads a table. Lines it can't read are skipped, as the game skips them.
    static Accelerators parse(std::string_view text);

    // The binding of a key, by its virtual-key code and the modifiers held, pressed or released.
    std::optional<Binding> find(std::uint16_t virtualKey, bool shift, bool control, bool alt, bool released = false) const;

    std::size_t size() const { return bindings_.size(); }

private:
    void add(std::uint32_t code, Binding binding);

    std::map<std::uint32_t, Binding> bindings_;
};

// The virtual-key code of one word of a binding's key ("Escape", "PageUp", "NumPad+", "F10", "a"),
// read by the game's rules. None for a word it doesn't know.
std::optional<std::uint32_t> virtualKeyOf(std::string_view word);

}  // namespace ts2::ui
