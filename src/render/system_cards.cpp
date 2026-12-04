#include "render/system_cards.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>

namespace ts2::render {

namespace {

// The files read are a few dozen bytes. More than this is a broken file, and the rest is left out.
constexpr std::size_t kMostFileBytes = 4096;
constexpr std::size_t kMostCards = 16;

std::string readSmall(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text(kMostFileBytes, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

template <class T>
std::optional<T> number(std::string_view text, int base = 10) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional<T>(value) : std::nullopt;
}

// The number after "card" in a card's folder name, none for its outputs ("card0-HDMI-A-1") and
// anything else.
std::optional<unsigned> cardNumber(std::string_view name) {
    return name.starts_with("card") ? number<unsigned>(name.substr(4)) : std::nullopt;
}

} // namespace

std::string memoryText(std::uint64_t bytes) {
    if (bytes >= (std::uint64_t{1} << 30)) {
        return std::format("{:.1f} GB", static_cast<double>(bytes) / static_cast<double>(std::uint64_t{1} << 30));
    }
    return std::format("{} MB", bytes >> 20);
}

std::vector<SystemCard> systemCards(const std::filesystem::path& drm) {
    std::vector<std::pair<unsigned, std::filesystem::path>> folders;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(drm, ec), end; it != end && folders.size() < kMostCards; it.increment(ec)) {
        if (const auto n = cardNumber(it->path().filename().string())) {
            folders.emplace_back(*n, it->path());
        }
    }
    std::sort(folders.begin(), folders.end());
    std::vector<SystemCard> cards;
    for (const auto& [n, folder] : folders) {
        const std::filesystem::path device = folder / "device";
        SystemCard card;
        card.name = folder.filename().string();
        // uevent holds lines such as "DRIVER=amdgpu" and "PCI_ID=1002:73FF".
        const std::string uevent = readSmall(device / "uevent");
        for (std::size_t at = 0; at < uevent.size();) {
            const std::size_t next = std::min(uevent.find('\n', at), uevent.size());
            const std::string_view line = std::string_view(uevent).substr(at, next - at);
            if (line.starts_with("DRIVER=")) {
                card.driver = std::string(line.substr(7));
            } else if (line.starts_with("PCI_ID=") && line.size() == 16 && line[11] == ':') {
                card.vendor = number<unsigned>(line.substr(7, 4), 16).value_or(0);
                card.device = number<unsigned>(line.substr(12, 4), 16).value_or(0);
            }
            at = next + 1;
        }
        if (card.driver.empty()) {
            continue;
        }
        card.bootDisplay = readSmall(device / "boot_vga") == "1";
        card.memory = number<std::uint64_t>(readSmall(device / "mem_info_vram_total")).value_or(0);
        card.memoryUsed = number<std::uint64_t>(readSmall(device / "mem_info_vram_used")).value_or(0);
        cards.push_back(std::move(card));
    }
    return cards;
}

std::string describe(const SystemCard& card) {
    std::string text = card.name + ": ";
    if (card.vendor != 0 || card.device != 0) {
        text += std::format("PCI {:04x}:{:04x}, ", card.vendor, card.device);
    }
    text += "driver " + card.driver;
    if (card.bootDisplay) {
        text += ", boot display";
    }
    if (card.memory > 0) {
        text += std::format(", {} of video memory, {} in use", memoryText(card.memory), memoryText(card.memoryUsed));
    }
    return text;
}

} // namespace ts2::render
