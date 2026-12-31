#include "content/download_scripts.hpp"

#include "content/downloads.hpp"
#include "content/script_includes.hpp"
#include "diag/log.hpp"
#include "formats/long_path.hpp"

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

// Against broken files. A script of one item takes about 1 KB.
constexpr std::uintmax_t kMostFileBytes = 1u << 20;
constexpr std::uintmax_t kMostBytes = 8u << 20, kMostLookedAt = 64u << 20;

struct Kind {
    std::string_view start;
    std::vector<std::string_view> parts;
    std::string_view texts;                  // the catalog texts and tip of the game's own items
    std::vector<std::string> DownloadedScripts::* list;
};

const std::vector<Kind>& kinds() {
    static const std::vector<Kind> all{
        {"modularStairs", {"objectID"}, "catalogTextResource build 139\nbuildTipIndex 8\n", &DownloadedScripts::staircases},
        {"fireplace", {"mantle", "chimneyhearth"}, "catalogTextResource build 144\nbuildTipIndex 22\n", &DownloadedScripts::fireplaces},
        {"wall", {"wallThickness", "defaultPattern"}, "catalogTextResource build 129\n", &DownloadedScripts::walls},
        {"fence", {"railModel", "postModel"}, "catalogTextResource build 143\n", &DownloadedScripts::fences},
        {"fenceArch", {"archCenterModel", "archEastModel", "archWestModel"}, "catalogTextResource build 143\n", &DownloadedScripts::fenceArches},
    };
    return all;
}

bool startsWithDigit(const std::string& word) {
    return !word.empty() && std::isdigit(static_cast<unsigned char>(word.front())) != 0;
}

} // namespace

void addDownloadedScript(DownloadedScripts& scripts, std::string_view text) {
    std::vector<bool> started(kinds().size()), found(kinds().size());
    bool lights = false, wholeLighting = false;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line.substr(0, line.find('#')));
        ScriptCommand key;
        std::string first, second, third;
        words >> key.name >> first >> second >> third;
        for (std::size_t k = 0; k < kinds().size(); ++k) {
            const Kind& kind = kinds()[k];
            if (key == kind.start) {
                started[k] = startsWithDigit(first);
            } else if (started[k] && !first.empty()) {
                for (const std::string_view part : kind.parts) {
                    found[k] = found[k] || key == part;
                }
            }
        }
        lights = lights || (key == "lightAttribOverride" && !third.empty()) ||
                 (key == "create" && (first.find('(') != std::string::npos || (second.starts_with('(') && third.empty())) && line.find(')') != std::string::npos);
        wholeLighting = wholeLighting || key == "lightingState";
    }
    for (std::size_t k = 0; k < kinds().size(); ++k) {
        if (found[k]) {
            (scripts.*kinds()[k].list).push_back(std::string(kinds()[k].texts) + std::string(text));
        }
    }
    if (wholeLighting) {
        diag::warnOnce("downloads: a script for the lighting of the whole lot is left out, it belongs in the game's Lights folder");
    } else if (lights) {
        scripts.lights.emplace_back(text);
    }
}

std::shared_ptr<const DownloadedScripts> downloadedScripts() {
    static std::mutex lock;
    static std::uint64_t choice = 0;
    static std::shared_ptr<const DownloadedScripts> kept;
    const std::lock_guard guard(lock);
    const std::uint64_t now = downloadsChoice();
    if (choice == now) {
        return kept;
    }
    auto scripts = std::make_shared<DownloadedScripts>();
    const auto count = [&] {
        return scripts->staircases.size() + scripts->fireplaces.size() + scripts->walls.size() + scripts->fences.size() + scripts->fenceArches.size() +
               scripts->lights.size();
    };
    std::uintmax_t read = 0, taken = 0;
    for (const fs::path& path : downloadTexts()) {
        std::error_code error;
        const std::uintmax_t size = fs::file_size(files::longPath(path), error);
        if (error || size > kMostFileBytes) {
            continue;
        }
        if (read + size > kMostLookedAt || taken + size > kMostBytes) {
            diag::warnOnce("downloads: the text files are too long together, the rest is not looked at for scripts");
            break;
        }
        read += size;
        std::string text(static_cast<std::size_t>(size), '\0');
        std::ifstream in(files::longPath(path), std::ios::binary);
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(in.gcount()));
        const std::size_t before = count();
        addDownloadedScript(*scripts, text);
        taken += count() != before ? size : 0;
    }
    if (count() > 0) {
        diag::info("downloads: " + std::to_string(count()) + " build and light scripts");
    }
    kept = std::move(scripts);
    choice = now;
    return kept;
}

} // namespace ts2::content
