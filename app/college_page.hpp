#pragma once

#include "formats/tga.hpp"
#include "sim/code_source.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace app {

// The skills and career panel's page for a young adult in college or graduated: the major, school
// year, GPA, the class and its hours, academic probation and the class performance meter.
class CollegePage {
public:
    // What the page shows besides the person data.
    struct Sim {
        bool gpaToken = false;  // whether the Sim holds the GPA token, which a grade of 0 needs
        // Within 5 hours of the final exam the class line shows the college timer's text instead.
        std::optional<std::string> finalText;
    };

    // `page` is the page's own window (the college page or the graduate page).
    void show(ts2::ui::Screen& screen, int page, std::span<const std::int16_t> personData, ts2::sim::CodeSource& code, const Sim& sim);

private:
    void showMeter(ts2::ui::Screen& screen, int bar, std::span<const std::int16_t> personData, ts2::sim::CodeSource& code,
                   std::uint32_t majorGroup);

    // The meter as last drawn: gates opened, gate count, performance and its ceiling.
    struct Meter {
        int opened = -1, gates = -1, performance = -1, ceiling = -1;
        bool operator==(const Meter&) const = default;
    };
    Meter meter_;
    std::optional<std::uint32_t> iconShown_;
};

} // namespace app
