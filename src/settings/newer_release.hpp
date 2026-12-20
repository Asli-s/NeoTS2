#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace ts2::settings {

// The number ("0.4.4") of the NeoTS2 release that `link`, a page on GitHub, belongs to, when it is newer
// than `current`, this build's version. Nullopt for any other link. A build made on the way to a release
// ("0.4.4-dev.12") is older than that release.
std::optional<std::string> newerRelease(std::string_view link, std::string_view current);

} // namespace ts2::settings
