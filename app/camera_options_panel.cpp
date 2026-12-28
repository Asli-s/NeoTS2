#include "camera_options_panel.hpp"

#include "content/install.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <string_view>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kCameraOptions = 0x49060F05;
constexpr std::uint32_t kMenuButton = 0x0000A245;
// The round button in the panel's corner, which puts every setting back to the install's.
constexpr std::uint32_t kDefaults = 0xAABBCCDD;

struct Choice {
    std::uint32_t button;
    const char* key;
    const char* value;
    bool isBool;
    bool works;  // false while NeoTS2 has nothing the setting changes
};
constexpr std::array<Choice, 21> kChoices{{
    {0x01, CameraOptionsPanel::kLivePicture, "true", true, true},
    {0x02, CameraOptionsPanel::kLivePicture, "false", true, true},
    {0x11, CameraOptionsPanel::kEventCameras, "true", true, true},
    {0x12, CameraOptionsPanel::kEventCameras, "false", true, true},
    {0x31, CameraOptionsPanel::kDrift, "true", true, true},
    {0x32, CameraOptionsPanel::kDrift, "false", true, true},
    {0x71, "snapshotPictureSize", "1", false, true},
    {0x72, "snapshotPictureSize", "2", false, true},
    {0x73, "snapshotPictureSize", "3", false, true},
    {0x41, "snapshotPictureQuality", "1", false, true},
    {0x42, "snapshotPictureQuality", "2", false, true},
    {0x43, "snapshotPictureQuality", "3", false, true},
    {0x81, "videoCaptureSize", "1", false, false},
    {0x82, "videoCaptureSize", "2", false, false},
    {0x83, "videoCaptureSize", "3", false, false},
    {0x61, "videoCaptureAudioOn", "true", true, false},
    {0x62, "videoCaptureAudioOn", "false", true, false},
    {0x91, "videoCaptureQuality", "1", false, false},
    {0x92, "videoCaptureQuality", "2", false, false},
    {0x93, "videoCaptureQuality", "3", false, false},
    {0x94, "videoCaptureQuality", "4", false, false},
}};

// Maximum Video Recording Time: its number box and the arrows that add or take away a second.
constexpr std::uint32_t kSecondsBox = 0x53, kSecondsUp = 0x51, kSecondsDown = 0x52;
constexpr const char* kSecondsKey = "videoCaptureMaxRecordingSeconds";
constexpr long kFewestSeconds = 1, kMostSeconds = 9999;

// The keys the Defaults button puts back, each to globalProps.xml's value.
constexpr std::array<const char*, 9> kDefaultKeys{CameraOptionsPanel::kEventCameras, "videoCaptureSize", CameraOptionsPanel::kDrift,
                                                  "snapshotPictureQuality", "snapshotPictureSize", kSecondsKey, "videoCaptureAudioOn",
                                                  "videoCaptureQuality", "livePIP"};

const std::string kNotWorking = "Not working in NeoTS2 yet. The choice is saved, but changes nothing.";

} // namespace

void CameraOptionsPanel::readSettings(const std::filesystem::path& install, const std::filesystem::path& userFolder) {
    userFolder_ = userFolder;
    saved_ = ts2::content::readUserProps(userFolder).values;
    defaults_.clear();
    if (const auto file = ts2::content::newestDataFile(ts2::content::findProducts(install), "Res/Config/globalProps.xml")) {
        defaults_ = ts2::content::readPropsFile(*file).values;
    }
    // The Picture In Picture default comes from the install's Graphics Rules, which give livePIPDefault
    // true on every graphics card NeoTS2 runs on.
    defaults_["livePIPDefault"] = "true";
}

void CameraOptionsPanel::takeSettings(const CameraOptionsPanel& other) {
    userFolder_ = other.userFolder_;
    saved_ = other.saved_;
    defaults_ = other.defaults_;
    showChoices();
}

void CameraOptionsPanel::load() {
    remove();
    panel_ = screen_.load(kScripts, kCameraOptions, 0, 0, menu_.menu());
    if (panel_ < 0) {
        ts2::diag::warnOnce("camera options: the panel's script is missing, so Camera Options opens nothing");
        return;
    }
    screen_.setVisible(panel_, false);
    menu_.place(panel_);
    for (const Choice& c : kChoices) {
        if (!c.works) {
            screen_.setTip(screen_.find(panel_, c.button), kNotWorking);
        }
    }
    for (const std::uint32_t id : {kSecondsUp, kSecondsDown}) {
        screen_.setTip(screen_.find(panel_, id), kNotWorking);
    }
    showChoices();
}

void CameraOptionsPanel::remove() {
    if (panel_ >= 0) {
        if (shown()) {
            menu_.close();
        }
        screen_.remove(panel_);
    }
    panel_ = -1;
}

void CameraOptionsPanel::show(bool show) {
    if (panel_ < 0 || show == shown()) {
        return;
    }
    if (show && menu_.isOutdated(panel_)) {
        menu_.close();
        load();
    }
    if (show) {
        showChoices();
        menu_.open(panel_, kMenuButton);
    } else {
        menu_.close();
    }
}

std::string CameraOptionsPanel::value(const std::string& key) const {
    for (const auto* values : {&saved_, &defaults_}) {
        if (const auto it = values->find(key); it != values->end()) {
            return it->second;
        }
    }
    return {};
}

bool CameraOptionsPanel::flag(const std::string& key, bool fallback) const {
    const std::string text = value(key);
    return text.empty() ? fallback : text == "true";
}

int CameraOptionsPanel::number(const std::string& key, int fallback) const {
    const std::string text = value(key);
    int out = fallback;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc() && end == text.data() + text.size() ? out : fallback;
}

void CameraOptionsPanel::showChoices() {
    if (panel_ < 0) {
        return;
    }
    for (const Choice& c : kChoices) {
        screen_.setChecked(screen_.find(panel_, c.button), value(c.key) == c.value);
    }
    const long seconds = std::strtol(value(kSecondsKey).c_str(), nullptr, 10);
    screen_.setText(screen_.find(panel_, kSecondsBox), std::to_string(seconds));
}

void CameraOptionsPanel::choose(const std::string& key, const std::string& value, bool isBool) {
    if (saved_[key] == value) {
        return;
    }
    saved_[key] = value;
    changed_ = true;
    if (!ts2::content::saveUserProps(userFolder_, {{key, {value, isBool}}})) {
        ts2::diag::warnOnce("camera options: a choice could not be saved to userProps.xml");
    }
}

void CameraOptionsPanel::stepSeconds(int step) {
    const long now = std::strtol(value(kSecondsKey).c_str(), nullptr, 10);
    const long seconds = std::clamp(std::clamp(now, 0L, kMostSeconds) + step, kFewestSeconds, kMostSeconds);
    choose(kSecondsKey, std::to_string(seconds), false);
}

void CameraOptionsPanel::restoreDefaults() {
    std::map<std::string, std::pair<std::string, bool>> settings;
    for (const char* key : kDefaultKeys) {
        const std::string from = std::string_view(key) == "livePIP" ? "livePIPDefault" : key;
        if (const auto it = defaults_.find(from); it != defaults_.end()) {
            const bool isBool = std::any_of(kChoices.begin(), kChoices.end(), [&](const Choice& c) { return c.isBool && c.key == std::string_view(key); });
            saved_[key] = it->second;
            settings[key] = {it->second, isBool};
        }
    }
    changed_ = true;
    if (!ts2::content::saveUserProps(userFolder_, settings)) {
        ts2::diag::warnOnce("camera options: the default settings could not be saved to userProps.xml");
    }
}

bool CameraOptionsPanel::clicked(int window) {
    if (panel_ < 0 || window < 0) {
        return false;
    }
    if (window == menu_.button(kMenuButton)) {
        show(!shown());
        return true;
    }
    bool inPanel = false;
    for (int w = window; w >= 0 && !inPanel; w = screen_.parent(w)) {
        inPanel = w == panel_;
    }
    if (!inPanel) {
        return false;
    }
    const std::uint32_t id = screen_.id(window);
    if (id == kDefaults) {
        restoreDefaults();
    } else if (id == kSecondsUp || id == kSecondsDown) {
        stepSeconds(id == kSecondsUp ? 1 : -1);
    } else {
        const auto c = std::find_if(kChoices.begin(), kChoices.end(), [&](const Choice& c) { return c.button == id; });
        if (c != kChoices.end()) {
            choose(c->key, c->value, c->isBool);
        }
    }
    showChoices();
    return true;
}

bool CameraOptionsPanel::takeChanged() {
    const bool changed = changed_;
    changed_ = false;
    return changed;
}

} // namespace app
