#include "content/video_capture.hpp"

#include "formats/long_path.hpp"

#include <cstdio>
#include <system_error>

namespace ts2::content {

std::optional<std::filesystem::path> nextVideoFile(const std::filesystem::path& folder, const std::string& stem,
                                                   const std::string& extension) {
    constexpr long kLastNumber = 99999;
    for (long n = 1; n <= kLastNumber; ++n) {
        char number[16];
        std::snprintf(number, sizeof number, "%03ld", n);
        const std::filesystem::path file = folder / (stem + number + extension);
        std::error_code error;
        if (!std::filesystem::exists(files::longPath(file), error) && !error) {
            return file;
        }
    }
    return std::nullopt;
}

std::unique_ptr<VideoEncoder> openVideoEncoder(const std::filesystem::path&, const VideoFormat&) {
    return nullptr;
}

} // namespace ts2::content
