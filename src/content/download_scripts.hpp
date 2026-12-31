#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// Not in the original game: the build and light scripts of custom content, read from Downloads. The original
// takes them only once the player has added them to the game's own scripts.
struct DownloadedScripts {
    // One with several kinds of items is in several lists.
    std::vector<std::string> staircases, fireplaces, walls, fences, fenceArches, lights;
};

[[nodiscard]] std::shared_ptr<const DownloadedScripts> downloadedScripts();

// A script with lighting states is left out, as those light the whole lot.
void addDownloadedScript(DownloadedScripts& scripts, std::string_view text);

} // namespace ts2::content
