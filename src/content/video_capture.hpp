#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>

// Recording a video of the game, the camera button's movie mode. The original records AVI files
// with the VP6 codec. NeoTS2 records WebM files with VP9 pictures and Opus sound, the free
// successors of that codec that every platform can write the same way. Only the pieces below are
// here so far.
namespace ts2::content {

// The file a new recording goes in: `stem` with the first free number from 1, at least three digits
// ("movie001.webm", then "movie1000.webm" after "movie999.webm"), in `folder`. Nothing when every
// number up to our own limit of 99999 is taken.
std::optional<std::filesystem::path> nextVideoFile(const std::filesystem::path& folder, const std::string& stem = "movie",
                                                   const std::string& extension = ".webm");

// What a recording is made with. The game's options give the size (160 x 120, 320 x 240 or 640 x 480)
// and quality, and the original takes 10 frames a second of 16-bit mono sound by default.
struct VideoFormat {
    std::uint32_t width = 320, height = 240;
    std::uint32_t framesPerSecond = 10;
    std::uint32_t kilobitsPerSecond = 150;  // the original's data rate at medium quality
    bool sound = true;
    std::uint32_t soundRate = 0;  // samples a second, one channel, the rate the sound is mixed at
};

// Writes one recording. Frames are RGBA, 8 bits a channel, rows from the top, exactly
// width x height of the format. Each call returns false once the file can't be written, such as
// when the disk is full, and the recording should then stop.
class VideoEncoder {
public:
    virtual ~VideoEncoder() = default;
    virtual bool addFrame(std::span<const std::uint8_t> rgba) = 0;
    virtual bool addSound(std::span<const std::int16_t> samples) = 0;
    // Ends the file. Nothing can be added after it.
    virtual bool finish() = 0;
};

// An encoder writing a new file at `file`, or null when it can't be opened. The WebM encoder is
// not written yet, so this always gives null for now.
std::unique_ptr<VideoEncoder> openVideoEncoder(const std::filesystem::path& file, const VideoFormat& format);

} // namespace ts2::content
