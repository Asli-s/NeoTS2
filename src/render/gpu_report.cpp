#include "render/gpu_report.hpp"

#include "render/system_cards.hpp"

#include "diag/log.hpp"

#include <format>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <mutex>
#endif

namespace ts2::render {

namespace {

// The texture formats NeoTS2 uploads that the device can't sample, as SDL's backend reports.
std::string formatsText(SDL_GPUDevice* device) {
    struct Format {
        SDL_GPUTextureFormat format;
        const char* name;
    };
    const Format formats[] = {{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, "RGBA8"}, {SDL_GPU_TEXTUREFORMAT_R8_UNORM, "R8"},
                              {SDL_GPU_TEXTUREFORMAT_A8_UNORM, "A8"},          {SDL_GPU_TEXTUREFORMAT_R32_FLOAT, "R32F"},
                              {SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, "RGBA32F"}, {SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, "BC1"},
                              {SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, "BC2"},  {SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM, "BC3"}};
    std::string missing;
    for (const auto& f : formats) {
        if (!SDL_GPUTextureSupportsFormat(device, f.format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
            missing += std::string(missing.empty() ? "" : ", ") + f.name;
        }
    }
    return missing.empty() ? "all that NeoTS2 uploads can be sampled" : "can't sample " + missing;
}

#ifdef _WIN32

using Microsoft::WRL::ComPtr;

std::mutex gLock;
IDXGIAdapter3* gInUse = nullptr;  // never released: video memory is read until the program ends

std::string utf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    out.pop_back();
    return out;
}

std::string driverVersion(IDXGIAdapter1* adapter) {
    LARGE_INTEGER version{};
    if (FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) {
        return "unknown";
    }
    const auto high = static_cast<DWORD>(version.HighPart);
    const DWORD low = version.LowPart;
    return std::format("{}.{}.{}.{}", HIWORD(high), LOWORD(high), HIWORD(low), LOWORD(low));
}

// What the card supports of what NeoTS2 uses: the Direct3D level and shader model, and how freely it
// binds and copies. Direct3D 12 keeps one device per card, so this borrows SDL's.
std::string features(IDXGIAdapter1* adapter) {
    using CreateDevice = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    const HMODULE library = LoadLibraryW(L"d3d12.dll");
    const auto create = library ? reinterpret_cast<CreateDevice>(GetProcAddress(library, "D3D12CreateDevice")) : nullptr;
    ComPtr<ID3D12Device> device;
    if (create == nullptr || FAILED(create(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
        return "no Direct3D 12 device";
    }
    std::string text;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1,
                                        D3D_FEATURE_LEVEL_12_2};
    D3D12_FEATURE_DATA_FEATURE_LEVELS level{static_cast<UINT>(std::size(levels)), levels, D3D_FEATURE_LEVEL_11_0};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &level, sizeof level))) {
        text += std::format("feature level {}_{}", (level.MaxSupportedFeatureLevel >> 12) & 0xF, (level.MaxSupportedFeatureLevel >> 8) & 0xF);
    }

    // A runtime that doesn't know the shader model asked for refuses the question, so lower ones are asked next.
    for (int model = D3D_HIGHEST_SHADER_MODEL; model >= D3D_SHADER_MODEL_6_0; --model) {
        D3D12_FEATURE_DATA_SHADER_MODEL shader{static_cast<D3D_SHADER_MODEL>(model)};
        if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shader, sizeof shader))) {
            text += std::format(", shader model {}.{}", (shader.HighestShaderModel >> 4) & 0xF, shader.HighestShaderModel & 0xF);
            break;
        }
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof options))) {
        text += std::format(", binding tier {}", static_cast<int>(options.ResourceBindingTier));
    }

    // Without it, Direct3D 12 copies textures only from rows a multiple of 256 bytes apart.
    D3D12_FEATURE_DATA_D3D12_OPTIONS13 options13{};
    const bool known = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS13, &options13, sizeof options13));
    text += std::string(", copies from any row pitch: ") + (!known ? "unknown" : options13.UnrestrictedBufferTextureCopyPitchSupported ? "yes" : "no");
    return text;
}

void logCards(const std::string& inUse) {
    using CreateFactory = HRESULT(WINAPI*)(REFIID, void**);
    const HMODULE library = LoadLibraryW(L"dxgi.dll");
    const auto create = library ? reinterpret_cast<CreateFactory>(GetProcAddress(library, "CreateDXGIFactory1")) : nullptr;
    ComPtr<IDXGIFactory1> factory;
    if (create == nullptr || FAILED(create(IID_PPV_ARGS(&factory)))) {
        diag::warning("graphics cards: DXGI isn't there to list them");
        return;
    }
    ComPtr<IDXGIAdapter1> used;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }
        const std::string name = utf8(desc.Description);
        const bool current = used == nullptr && name == inUse;
        if (current) {
            used = adapter;
        }
        // Windows always lists its software renderer, which matters only when it is the one drawing.
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 && !current) {
            continue;
        }
        diag::info(std::format("graphics card: {} (PCI {:04x}:{:04x}), driver {}, {} of its own memory and {} shared{}", name, desc.VendorId,
                               desc.DeviceId, driverVersion(adapter.Get()), memoryText(desc.DedicatedVideoMemory),
                               memoryText(desc.SharedSystemMemory), current ? ", in use" : ""));
    }
    if (used == nullptr) {
        diag::warning("graphics cards: the one in use, " + inUse + ", isn't among them");
        return;
    }
    diag::info("graphics card in use: " + features(used.Get()));
    ComPtr<IDXGIAdapter3> memory;
    if (SUCCEEDED(used.As(&memory))) {
        const std::lock_guard lock(gLock);
        if (gInUse == nullptr) {
            gInUse = memory.Detach();
        }
    }
}

#elif defined(__linux__)

void logCards(const std::string&) {
    const auto cards = systemCards("/sys/class/drm");
    if (cards.empty()) {
        diag::info("graphics cards: Linux lists none");
    }
    for (const auto& card : cards) {
        diag::info("graphics card: " + describe(card));
    }
}

#else

void logCards(const std::string&) {}

#endif

} // namespace

void logGraphicsCards(SDL_GPUDevice* device) {
    const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device);
    const std::string name = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
    const std::string driver = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "");
    const std::string info = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, "");
    if (!driver.empty() || !info.empty()) {
        diag::info("graphics driver: " + driver + (driver.empty() || info.empty() ? "" : ", ") + info);
    }
    logCards(name);
    diag::info("texture formats: " + formatsText(device));
    if (const std::string memory = videoMemoryText(); !memory.empty()) {
        diag::info("video memory at start: " + memory);
    }
}

std::string videoMemoryText() {
#ifdef _WIN32
    const std::lock_guard lock(gLock);
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
    if (gInUse == nullptr || FAILED(gInUse->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) ||
        FAILED(gInUse->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared))) {
        return {};
    }
    return std::format("{} used of a {} budget, and {} of {} in system memory", memoryText(local.CurrentUsage),
                       memoryText(local.Budget), memoryText(shared.CurrentUsage), memoryText(shared.Budget));
#elif defined(__linux__)
    // Only some drivers say, for the whole card rather than this program. With several cards that
    // say, which one draws isn't known.
    const auto cards = systemCards("/sys/class/drm");
    const SystemCard* only = nullptr;
    for (const auto& card : cards) {
        if (card.memory > 0) {
            if (only != nullptr) {
                return {};
            }
            only = &card;
        }
    }
    return only ? std::format("{} of {} in use on the card", memoryText(only->memoryUsed), memoryText(only->memory)) : std::string();
#else
    return {};
#endif
}

} // namespace ts2::render
