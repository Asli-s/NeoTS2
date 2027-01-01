#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The pieces of sending a crash report that aren't platform code: the zip the report travels in,
// and reading and writing the web requests' bodies. Sending itself is in app/report_upload.cpp.
namespace ts2::diag {

// BugSplat's crash database for NeoTS2.
constexpr std::string_view kReportDatabase = "NeoTS2";
constexpr std::string_view kReportApp = "NeoTS2";

struct ZipFile {
    std::string name;  // inside the zip
    std::vector<std::uint8_t> data;
};

// A zip of the files, stored as they are (not compressed). Empty when a file is too large for a
// plain zip (4 GB) or there are no files.
std::vector<std::uint8_t> zip(const std::vector<ZipFile>& files);

// A log as it is sent: whole when it is at most `head` + `tail` bytes, otherwise its start (the version,
// the system and how the game was started) and its end, cut at whole lines, with a line between them
// saying so.
std::vector<std::uint8_t> shortenedLog(std::vector<std::uint8_t> log, std::size_t head, std::size_t tail);

// Whether a file holds plain text: 8-bit without zero bytes, or little-endian UTF-16 with its byte order mark.
bool isText(std::span<const std::uint8_t> data);

// The report field for how a player can be reached, as they wrote it: "email" for an address, "user"
// for anything else, such as a name on Reddit or Discord. Both are empty when they wrote nothing.
std::pair<std::string, std::string> contactField(std::string_view contact);

// The CRC-32 zips use.
std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

// The value of a string field in a JSON object (`{"url":"https:\/\/..."}`), escapes undone.
// Empty when it isn't there.
std::string jsonString(std::string_view json, std::string_view key);

// A multipart/form-data body of plain fields, split by `boundary`.
std::string formBody(const std::vector<std::pair<std::string, std::string>>& fields, std::string_view boundary);

// The same with files after the fields, each sent as bytes under its field name and file name.
// `boundary` must not appear in any file, so it should be random and long.
struct FormFile {
    std::string field;
    std::string fileName;
    std::vector<std::uint8_t> data;
};
std::string formBody(const std::vector<std::pair<std::string, std::string>>& fields, const std::vector<FormFile>& files,
                     std::string_view boundary);

} // namespace ts2::diag
