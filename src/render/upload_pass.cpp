#include "render/upload_pass.hpp"

#include "diag/log.hpp"
#include "render/gpu_report.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstring>
#include <format>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ts2::render::render_detail {

namespace {

constexpr Uint32 kSharedBytes = 32u << 20;
constexpr Uint32 kOffsetAlign = 512;  // where Direct3D 12 can copy a texture from
constexpr std::size_t kRowPitch = 256;  // the row pitch Direct3D 12 copies from without extra features
// A GPU that refuses this many batches before taking any, or kLostLater in a row after, is lost.
// One that refuses a kind of copy can refuse hundreds in a row, such as a scene's lot pictures.
constexpr std::size_t kLostAtStart = 16;
constexpr std::size_t kLostLater = 2048;
// Sending copies on the way leaves many command buffers to recycle. Waiting now and then lets SDL
// reuse them.
constexpr std::size_t kWaitEvery = 256;
// Passes that refuse copies are logged this many times, since an update can repeat every frame.
constexpr int kMostReports = 10;

std::atomic<Uint32> gBatchSize{0};
std::atomic<int> gReports{0};

// The batch size file is a few dozen bytes. A larger one is broken and left unread.
constexpr std::uintmax_t kMostMemoryBytes = 4096;

std::mutex gMemoryLock;
std::filesystem::path gMemoryFile;
std::string gMemoryDevice;

// The texels across one of the format's blocks, 1 for a format without blocks, and 0 for the ASTC
// formats, whose rows this pass doesn't pad.
Uint32 blockWidth(SDL_GPUTextureFormat format) {
    switch (format) {
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB:
        return 4;
    default:
        return format >= SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM ? 0 : 1;
    }
}

const char* formatName(SDL_GPUTextureFormat format) {
    switch (format) {
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM: return "RGBA8";
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM: return "R8";
    case SDL_GPU_TEXTUREFORMAT_A8_UNORM: return "A8";
    case SDL_GPU_TEXTUREFORMAT_R32_FLOAT: return "R32F";
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT: return "RGBA32F";
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM: return "BC1";
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM: return "BC2";
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM: return "BC3";
    default: return nullptr;
    }
}

std::string sizeText(std::size_t bytes) {
    if (bytes >= (1u << 20)) {
        return std::format("{:.1f} MB", static_cast<double>(bytes) / (1u << 20));
    }
    if (bytes >= 1024) {
        return std::format("{} KB", bytes / 1024);
    }
    return std::format("{} bytes", bytes);
}

// SDL 3.4.22 ignores the row width it is given on Metal and reads rows with no gaps, so padded
// pictures would come out slanted.
bool takesPaddedRows(SDL_GPUDevice* device) {
    const char* driver = SDL_GetGPUDeviceDriver(device);
    return driver == nullptr || std::strcmp(driver, "metal") != 0;
}

} // namespace

Uint32 batchSize() {
    return gBatchSize;
}

void setBatchSize(Uint32 copies) {
    if (gBatchSize.exchange(copies) == copies) {
        return;
    }
    const std::lock_guard lock(gMemoryLock);
    if (gMemoryFile.empty()) {
        return;
    }
    std::ofstream out(gMemoryFile, std::ios::trunc);
    out << "device=" << gMemoryDevice << "\nbatch=" << copies << "\n";
    if (!out) {
        diag::warnOnce("GPU upload: the batch size couldn't be saved");
    }
}

void rememberBatchSize(const std::filesystem::path& file, std::string device) {
    std::replace_if(device.begin(), device.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    std::string keptDevice;
    std::optional<Uint32> kept;
    std::error_code ec;
    std::ifstream in;
    if (std::filesystem::file_size(file, ec) <= kMostMemoryBytes && !ec) {
        in.open(file);
    }
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.starts_with("device=")) {
            keptDevice = line.substr(7);
        } else if (line.starts_with("batch=")) {
            Uint32 value = 0;
            const char* end = line.data() + line.size();
            const auto [at, error] = std::from_chars(line.data() + 6, end, value);
            kept = error == std::errc{} && at == end && value <= kMostRememberedBatch ? std::optional(value) : std::nullopt;
        }
    }
    if (kept && keptDevice == device) {
        gBatchSize = *kept;
        if (*kept > 0) {
            diag::info(std::format("GPU upload: copies go {} at a time, as this card and driver needed before",
                                   *kept == 1 ? std::string("one") : std::to_string(*kept)));
        }
    }
    const std::lock_guard lock(gMemoryLock);
    gMemoryFile = file;
    gMemoryDevice = std::move(device);
}

std::string describe(const UploadItem& item) {
    if (item.format == SDL_GPU_TEXTUREFORMAT_INVALID) {
        return std::format("{}, {}", item.kind, sizeText(item.bytes));
    }
    const char* name = formatName(item.format);
    std::string text = std::format("{}, {} x {} {}", item.kind, item.width, item.height,
                                   name ? std::string(name) : std::format("format {}", static_cast<int>(item.format)));
    if (item.layer > 0) {
        text += std::format(", layer {}", item.layer);
    }
    if (item.level > 0) {
        text += std::format(", level {}", item.level);
    }
    return text + ", " + sizeText(item.bytes);
}

UploadPass::UploadPass(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, Uint32 copiesPerSubmit)
    : device_(device), cmd_(cmd), copy_(SDL_BeginGPUCopyPass(cmd)), perSubmit_(copiesPerSubmit), padRows_(takesPaddedRows(device)) {}

UploadPass::~UploadPass() {
    unmap();
    if (copy_) {
        SDL_EndGPUCopyPass(copy_);
        SDL_CancelGPUCommandBuffer(cmd_);
    }
    for (auto* t : transfers_) {
        SDL_ReleaseGPUTransferBuffer(device_, t);
    }
}

std::uint8_t* UploadPass::reserve(Uint32 size, SDL_GPUTransferBufferLocation& at) {
    at = {};
    if (size > kSharedBytes / 4) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = size;
        SDL_GPUTransferBuffer* own = SDL_CreateGPUTransferBuffer(device_, &info);
        if (own == nullptr) {
            return nullptr;
        }
        transfers_.push_back(own);
        auto* out = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, own, false));
        if (out == nullptr) {
            return nullptr;
        }
        own_ = own;
        at = {own, 0};
        return out;
    }
    Uint32 offset = (used_ + kOffsetAlign - 1) / kOffsetAlign * kOffsetAlign;
    if (mapped_ == nullptr || offset + size > kSharedBytes) {
        unmap();
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = kSharedBytes;
        shared_ = SDL_CreateGPUTransferBuffer(device_, &info);
        if (shared_ == nullptr) {
            return nullptr;
        }
        transfers_.push_back(shared_);
        mapped_ = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, shared_, false));
        if (mapped_ == nullptr) {
            return nullptr;
        }
        offset = 0;
    }
    used_ = offset + size;
    at = {shared_, offset};
    return mapped_ + offset;
}

SDL_GPUTransferBufferLocation UploadPass::stage(const void* data, Uint32 size) {
    SDL_GPUTransferBufferLocation at{};
    if (std::uint8_t* out = reserve(size, at)) {
        std::memcpy(out, data, size);
    }
    unmapOwn();
    return at;
}

bool UploadPass::texture(const void* texels, std::size_t size, const SDL_GPUTextureRegion& to, SDL_GPUTextureFormat format, const char* kind,
                         bool cycle) {
    if (to.d != 1 || to.w == 0 || to.h == 0) {
        diag::warnOnce("renderer: a texture copy of no size or of several layers is left out");
        return true;
    }
    const Uint32 block = blockWidth(format);
    const std::size_t blockBytes = SDL_GPUTextureFormatTexelBlockSize(format);
    const std::size_t rowBytes = block > 0 ? (to.w + block - 1) / block * blockBytes : SDL_CalculateGPUTextureFormatSize(format, to.w, to.h, 1);
    const std::size_t rows = block > 0 ? (to.h + block - 1) / block : 1;
    if (blockBytes == 0 || rowBytes == 0 || size < rowBytes * rows) {
        diag::warnOnce("renderer: a texture's data is shorter than its size, so it is left out");
        return true;
    }
    const bool padded = padRows_ && block > 0 && kRowPitch % blockBytes == 0;
    const std::size_t pitch = padded ? (rowBytes + kRowPitch - 1) / kRowPitch * kRowPitch : rowBytes;
    const std::size_t total = pitch * rows;
    if (total > std::numeric_limits<Uint32>::max()) {
        diag::warnOnce("renderer: a texture too large to upload is left out");
        return true;
    }
    SDL_GPUTransferBufferLocation at{};
    std::uint8_t* out = reserve(static_cast<Uint32>(total), at);
    if (out != nullptr) {
        const auto* in = static_cast<const std::uint8_t*>(texels);
        if (pitch == rowBytes) {
            std::memcpy(out, in, total);
        } else {
            for (std::size_t r = 0; r < rows; ++r) {
                std::memcpy(out + r * pitch, in + r * rowBytes, rowBytes);
            }
        }
    }
    unmapOwn();
    if (at.transfer_buffer == nullptr) {
        return false;
    }
    SDL_GPUTextureTransferInfo from{};
    from.transfer_buffer = at.transfer_buffer;
    from.offset = at.offset;
    // A compressed texture's smallest levels are still whole blocks.
    from.pixels_per_row = block > 0 ? static_cast<Uint32>(pitch / blockBytes * block) : to.w;
    from.rows_per_layer = block > 0 ? static_cast<Uint32>(rows * block) : to.h;
    SDL_UploadToGPUTexture(copy_, &from, &to, cycle);
    recorded({kind, format, to.w, to.h, to.layer, to.mip_level, rowBytes * rows, at.offset, static_cast<Uint32>(pitch)});
    return true;
}

bool UploadPass::buffer(const void* data, Uint32 size, SDL_GPUBuffer* to, const char* kind) {
    const SDL_GPUTransferBufferLocation from = stage(data, size);
    if (from.transfer_buffer == nullptr) {
        return false;
    }
    const SDL_GPUBufferRegion region{to, 0, size};
    SDL_UploadToGPUBuffer(copy_, &from, &region, false);
    recorded({kind, SDL_GPU_TEXTUREFORMAT_INVALID, 0, 0, 0, 0, size, from.offset, 0});
    return true;
}

void UploadPass::end() {
    unmap();
    if (copy_) {
        SDL_EndGPUCopyPass(copy_);
        copy_ = nullptr;
    }
    if (refusedCount_ == 0) {
        return;
    }
    const int report = ++gReports;
    if (report > kMostReports) {
        return;
    }
    diag::error(perSubmit_ == 1 ? std::format("GPU upload: the GPU refused {} of {} copies sent one at a time:", refusedCount_, copies_)
                                : std::format("GPU upload: the GPU refused {} batches of up to {} copies, of {} copies in all:", refusedCount_,
                                              perSubmit_, copies_));
    for (const auto& r : refused_) {
        diag::error(std::format("  {} ({}{})", r.what, r.times > 1 ? std::format("{} times, the first ", r.times) : "", r.staged));
    }
    if (const std::string memory = videoMemoryText(); !memory.empty()) {
        diag::error("GPU upload: video memory: " + memory);
    }
    if (report == kMostReports) {
        diag::error("GPU upload: later refusals are left out of the log");
    }
}

void UploadPass::recorded(const UploadItem& item) {
    ++copies_;
    Tally& tally = tallies_[part_];
    ++tally.copies;
    tally.bytes += item.bytes;
    if (item.format != SDL_GPU_TEXTUREFORMAT_INVALID &&
        std::size_t{item.width} * item.height > std::size_t{tally.largest.width} * tally.largest.height) {
        tally.largest = item;
    }
    if (perSubmit_ > 0 && ++inBatch_ >= perSubmit_) {
        send(item);
    }
}

// The shared buffer stays mapped while batches are sent: they read parts of it no longer written.
void UploadPass::send(const UploadItem& last) {
    SDL_EndGPUCopyPass(copy_);
    copy_ = nullptr;
    const bool sent = SDL_SubmitGPUCommandBuffer(cmd_);
    cmd_ = nullptr;
    const Uint32 batch = std::exchange(inBatch_, 0);
    ++sent_;
    if (sent) {
        ++taken_;
        refusedInRow_ = 0;
    } else {
        ++refusedCount_;
        std::string what = batch == 1 ? std::format("{} ({}): {}", describe(last), part_, SDL_GetError())
                                      : std::format("a batch of {} copies ending with {} ({}): {}", batch, describe(last), part_, SDL_GetError());
        if (const auto same = std::find_if(refused_.begin(), refused_.end(), [&](const Refusal& r) { return r.what == what; });
            same != refused_.end()) {
            ++same->times;
        } else if (refused_.size() < kKeptRefusals) {
            refused_.push_back({std::move(what), last.pitch > 0 ? std::format("staged at byte {} in rows of {} bytes", last.offset, last.pitch)
                                                                 : std::format("staged at byte {}", last.offset)});
        }
        if (++refusedInRow_ >= (taken_ == 0 ? kLostAtStart : kLostLater)) {
            throw std::runtime_error(std::format("GPU upload: the GPU refused {} batches in a row: {}", refusedInRow_, SDL_GetError()));
        }
    }
    if (sent_ % kWaitEvery == 0) {
        SDL_WaitForGPUIdle(device_);
    }
    cmd_ = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd_ == nullptr) {
        throw std::runtime_error(std::string("GPU command buffer: ") + SDL_GetError());
    }
    copy_ = SDL_BeginGPUCopyPass(cmd_);
}

std::string UploadPass::tally() const {
    std::string text;
    for (const auto& [part, t] : tallies_) {
        text += std::format("{}{}: {} copies, {}", text.empty() ? "" : "; ", part, t.copies, sizeText(t.bytes));
        if (t.largest.format != SDL_GPU_TEXTUREFORMAT_INVALID) {
            text += ", largest " + describe(t.largest);
        }
    }
    return text.empty() ? "nothing" : text;
}

void UploadPass::unmapOwn() {
    if (own_) {
        SDL_UnmapGPUTransferBuffer(device_, own_);
        own_ = nullptr;
    }
}

void UploadPass::unmap() {
    unmapOwn();
    if (mapped_) {
        SDL_UnmapGPUTransferBuffer(device_, shared_);
        mapped_ = nullptr;
    }
}

} // namespace ts2::render::render_detail
