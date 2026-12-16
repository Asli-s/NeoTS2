// Uploads textures and buffers to the GPU, and names in the log the copies a GPU refuses.
#pragma once

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ts2::render::render_detail {

struct UploadItem {
    const char* kind = "";
    SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;  // invalid for a buffer
    Uint32 width = 0, height = 0, layer = 0, level = 0;
    std::size_t bytes = 0;
    Uint32 offset = 0, pitch = 0;  // where it was staged, and its rows' pitch (0 for a buffer)
};

// The item as a line of the log, such as "texture, 64 x 64 BC3, level 2, 4 KB".
std::string describe(const UploadItem& item);

// How many copies an upload pass sends to the GPU at a time, 0 for all in one batch. It is lowered
// when a GPU refuses a scene.
Uint32 batchSize();
void setBatchSize(Uint32 copies);
// Keeps the batch size in `file` for the card and driver `device` names. A size kept for them is
// taken up now, and later changes are written, so each start doesn't learn it again. Another card or
// driver starts from 0, since a new driver may take what an old one refused.
void rememberBatchSize(const std::filesystem::path& file, std::string device);
// Larger batch sizes in the file are ignored.
constexpr Uint32 kMostRememberedBatch = 64;

// A copy pass for uploading many pictures and buffers. If the upload stops with an error before
// end(), the pass is closed and its command buffer cancelled. The upload buffers are released
// either way.
//
// With `copiesPerSubmit` above 0, every that many copies are submitted in a command buffer of their
// own. Some drivers refuse a large batch, or a whole batch for one copy they don't take, and this
// way the rest still go in. A pass in a frame's command buffer must pass 0, since the frame goes on
// drawing into it.
class UploadPass {
public:
    UploadPass(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, Uint32 copiesPerSubmit = batchSize());
    UploadPass(const UploadPass&) = delete;
    UploadPass& operator=(const UploadPass&) = delete;
    ~UploadPass();

    SDL_GPUCopyPass* copy() const { return copy_; }
    // The command buffer to record more into and submit after end(), not always the one given.
    SDL_GPUCommandBuffer* commandBuffer() const { return cmd_; }
    void setPart(const char* part) { part_ = part; }

    // A copy of `size` bytes in an upload buffer. A null buffer when the GPU is out of memory. Small
    // pieces share big buffers: making one takes as long as copying a few hundred kilobytes.
    SDL_GPUTransferBufferLocation stage(const void* data, Uint32 size);

    // Uploads `size` bytes of `texels`, region `to`'s rows with no gaps. Each row is staged at a pitch
    // of whole 256 bytes, which Direct3D 12 copies from on every GPU, so SDL needs no buffer of its
    // own. On Metal the rows stay without gaps. False when the GPU is out of memory. Data short of the
    // region is left out with a warning.
    [[nodiscard]] bool texture(const void* texels, std::size_t size, const SDL_GPUTextureRegion& to, SDL_GPUTextureFormat format,
                               const char* kind, bool cycle = false);
    // False when the GPU is out of memory.
    [[nodiscard]] bool buffer(const void* data, Uint32 size, SDL_GPUBuffer* to, const char* kind);

    // Closes the copy pass and logs the batches the GPU refused. The caller submits commandBuffer().
    void end();

    // What the pass recorded, part by part: the copies, their bytes and the largest texture.
    std::string tally() const;
    // The batches the GPU refused, the same refusals counted once, the first kKeptRefusals of them
    // kept, and how many in all. The last batch, which the caller submits, isn't among them.
    struct Refusal {
        std::string what;
        std::string staged;  // where the first of them was staged
        std::size_t times = 1;
    };
    static constexpr std::size_t kKeptRefusals = 20;
    const std::vector<Refusal>& refused() const { return refused_; }
    std::size_t refusedCount() const { return refusedCount_; }
    std::size_t copies() const { return copies_; }

private:
    struct Tally {
        std::size_t copies = 0, bytes = 0;
        UploadItem largest;
    };

    // Room for `size` bytes in an upload buffer, null when the GPU is out of memory.
    std::uint8_t* reserve(Uint32 size, SDL_GPUTransferBufferLocation& at);
    void recorded(const UploadItem& item);
    void send(const UploadItem& last);
    void unmapOwn();
    void unmap();

    SDL_GPUDevice* device_;
    SDL_GPUCommandBuffer* cmd_;
    SDL_GPUCopyPass* copy_;
    Uint32 perSubmit_;
    bool padRows_;
    Uint32 inBatch_ = 0;
    std::vector<SDL_GPUTransferBuffer*> transfers_;
    SDL_GPUTransferBuffer* shared_ = nullptr;  // the one being filled
    std::uint8_t* mapped_ = nullptr;
    Uint32 used_ = 0;
    SDL_GPUTransferBuffer* own_ = nullptr;  // a large copy's own buffer while it is mapped
    const char* part_ = "scene";
    std::map<std::string, Tally> tallies_;
    std::size_t copies_ = 0, sent_ = 0, taken_ = 0;
    std::vector<Refusal> refused_;
    std::size_t refusedCount_ = 0, refusedInRow_ = 0;
};

} // namespace ts2::render::render_detail
