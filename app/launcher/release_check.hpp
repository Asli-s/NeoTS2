#pragma once

#include <memory>
#include <mutex>
#include <string>

namespace ts2::launcher {

// The page of NeoTS2's newest release.
constexpr const char* kNewestRelease = "https://github.com/Asli-s/NeoTS2/releases/latest";

// Asks GitHub once whether there is a newer NeoTS2. The launcher never waits for the answer, and without
// one (no internet, for example) there is just no news.
class ReleaseCheck {
public:
    // Starts asking, the first time it is called.
    void start();
    // The newer release's number, empty when there is none or no answer yet.
    std::string newer() const;

private:
    struct Answer {
        std::mutex lock;
        std::string newer;
    };
    std::shared_ptr<Answer> answer_;  // shared with the asking thread, which may outlive the window
};

} // namespace ts2::launcher
