# SDL 3.4.22 with Direct3D 12 fixes

NeoTS2 needs SDL 3.4.22 with [d3d12-descriptor-heap.patch](d3d12-descriptor-heap.patch) applied. Builds made with
the stock SDL release, and the SDL3.dll shipped with them, are affected by this bug.

## Why

In SDL 3.4.14 to 3.4.22, the Direct3D 12 backend runs one descriptor past the end of its sampler heap when a frame
binds textures on more than about a thousand draws. A large lot does that. The driver then writes outside the heap
without any warning. With the D3D12 debug layer on, the game stops with exception 0x87D in
`ID3D12Device::CopyDescriptorsSimple`. This is SDL issue
[#16369](https://github.com/libsdl-org/SDL/issues/16369), which is still open; upstream plans a fix for SDL 3.6.0.

SDL starts a new heap only once the current one is completely full. It doesn't check whether the next batch of
descriptors fits. The patch:

- makes that check cover the whole batch;
- before each draw, starts new heaps if the draw's descriptors might not fit in the current ones, and writes all of
  that draw's bindings into the new heaps. Without this, a heap could change halfway through a draw.

The patch also lets SDL recover from failed submits and resizes, which in stock 3.4.22 freeze or crash the game:

- Three error paths return without releasing SDL's submit lock: a failed command list close in `D3D12_INTERNAL_Submit`, and a
  failed fence event in `D3D12_Wait` and `D3D12_WaitForFences`. The next `SDL_SubmitGPUCommandBuffer` then waited
  forever.
- Every early error return of `D3D12_INTERNAL_Submit` skipped giving back the swapchain buffers the frame acquired, so the
  window's next resize failed.
- A failed resize freed the swapchain textures and was retried the next frame, freeing them again.
- A command list that failed to close was never handed back to SDL's pool, so every texture and buffer it used
  stayed in memory for good. It now also logs whether Direct3D removed the device or refused only that list.

With the fixes the calls fail instead, and NeoTS2 logs SDL's reason. SDL builds with this part are marked
`NEOTS2_D3D12_SUBMIT_UNLOCK` in `SDL_version.h`, and CMake warns when it's missing.

When video memory runs out, SDL can't make a new descriptor heap. Stock SDL then reads the missing heap and the
game crashes. The patch keeps the heaps in use, skips that draw and logs it, and drawing goes on once memory
frees up. Builds with this part are marked `NEOTS2_D3D12_HEAP_GUARD`, and CMake warns when it's missing.

Stock SDL uploads a compressed texture's mip smaller than one 4x4 block (2x2, 1x1, 4x2...) with a footprint of the
mip's own size. Direct3D 12 wants whole blocks there, as `GetCopyableFootprints` gives them. Windows 11 accepts the
smaller size, but Windows 10 refuses the whole command list when it closes (`E_INVALIDARG`), so every texture in it
is lost and objects seen from afar draw with empty mips. This is SDL issue
[#15348](https://github.com/libsdl-org/SDL/issues/15348), planned for SDL 3.6.0. The patch rounds the footprint up
to whole blocks. Builds with this part are marked `NEOTS2_D3D12_BLOCK_COPY`, and CMake warns when it's missing.

Drop the patch once an SDL release includes these fixes.

## Vulkan: the smallest mips of textures that aren't square

[vulkan-mip-size.patch](vulkan-mip-size.patch) is a separate fix for systems that draw with Vulkan. The Linux release
build applies it. Making a texture's mips on Vulkan, SDL 3.4.22 halves its width and height for every level and lets
the shorter side reach 0, so a 128 x 64 texture's last level is drawn 1 x 0. Vulkan doesn't allow that. Some drivers
ignore it, but the Galaxy Note 8's reports the graphics device lost. SDL's Direct3D 12 code keeps every side at
least 1, and the patch does the same.

Apply it with `git apply`, as below, before building SDL.

SDL has fixed this itself since ([#16938](https://github.com/libsdl-org/SDL/pull/16938)), so drop this patch with the
first SDL release after 3.4.22.

## Vulkan: many textures made between two frames

[vulkan-fence-reuse.patch](vulkan-fence-reuse.patch) is for systems that draw with Vulkan too. SDL 3.4.22 submits a
command buffer, with a fence of its own, for every texture it creates, and reuses finished ones only when a frame is
shown. A lot with its surroundings makes hundreds of textures between two frames, so SDL makes hundreds of fences.
A player's NVIDIA driver on Linux then refused one with `VK_ERROR_OUT_OF_HOST_MEMORY`, which closed the game
([#39](https://github.com/Asli-s/NeoTS2/issues/39)). The patch also reuses finished ones once 64 are waiting.
Builds with it are marked `NEOTS2_VULKAN_FENCE_REUSE`.

Apply it with `git apply`, as below, before building SDL.

## Building

1. Download and unpack the official source release
   [SDL3-3.4.22.tar.gz](https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz).
2. From the unpacked `SDL3-3.4.22` folder:

   ```
   git apply <NeoTS2>/third_party/sdl/d3d12-descriptor-heap.patch
   cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF -DCMAKE_INSTALL_PREFIX=<SDL install folder>
   cmake --build build --config Release
   cmake --install build --config Release
   ```

3. Configure NeoTS2 with `-DSDL3_DIR=<SDL install folder>/cmake`. The build copies that SDL3.dll next to neots2.exe.

The patch also defines `NEOTS2_D3D12_HEAP_FIX` in `SDL_version.h`. On Windows, configuring stops if the SDL 3 it
finds doesn't have it. `-DNEOTS2_ALLOW_ANY_SDL3=ON` builds with an unpatched SDL anyway, with a warning.
