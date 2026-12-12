#pragma once

#include "content/ui_data.hpp"
#include "content/wants.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace app {

// `icon` and `badge` are UI pictures in group 0x499DB772, 0 for none.
struct LifetimeWant {
    std::uint32_t icon = 0, badge = 0;
    bool fear = false, power = false;
    std::uint32_t stringSet = 0;
    std::int32_t aspiration = 0, influence = 0;
};

// An aspiration's title and description. Empty for a flag that isn't an aspiration's.
struct AspirationText {
    std::string title, description;
};
AspirationText aspirationText(ts2::content::UiData& data, int flag);

std::vector<LifetimeWant> lifetimeWants(const ts2::content::WantDefinitions& wants, int flag);

std::string wantTip(ts2::content::UiData& data, const std::string& name, std::int32_t aspiration, std::int32_t influence);

// Adds the wants' windows to `items`. Wants past the last row are left out.
void showLifetimeWants(ts2::ui::Screen& screen, int area, const std::vector<LifetimeWant>& wants, int columns, int rows, int marginX,
                       int marginY, std::vector<int>& items);

} // namespace app
