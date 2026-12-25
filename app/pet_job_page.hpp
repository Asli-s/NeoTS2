#pragma once

#include "career_view.hpp"
#include "command_list.hpp"

#include <span>
#include <string>
#include <vector>

namespace app {

// The pet panel's career and commands: the pet's job, retirement or no job by its age, beside the
// commands its next promotion needs and those it has learned.
class PetJobPage : private CareerView {
public:
    // `content` is the loaded script's root window.
    void attach(ts2::ui::Screen& screen, int content);

    // The commands' names.
    struct Commands {
        std::vector<std::string> learned, needed;
    };
    void show(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code, const std::string& petName,
              const Commands& commands);

    // The mouse and the wheel on the learned commands' list (see ListBoxRows).
    ListBoxRows& list() { return learned_.list(); }

private:
    void showCommands(const std::string& petName, const Commands& commands);

    int commandsWindow_ = -1;
    CommandList learned_;
};

} // namespace app
