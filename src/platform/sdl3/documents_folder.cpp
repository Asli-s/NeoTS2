#include "platform/platform.hpp"

#include <SDL3/SDL.h>

namespace ts2::platform {

namespace {

std::filesystem::path userFolder(SDL_Folder folder) {
    const char* path = SDL_GetUserFolder(folder);
    return path != nullptr ? std::filesystem::path(reinterpret_cast<const char8_t*>(path)) : std::filesystem::path();
}

} // namespace

std::filesystem::path documentsFolder() {
    std::filesystem::path documents = userFolder(SDL_FOLDER_DOCUMENTS);
#ifndef _WIN32
    // Linux only knows its Documents folder when the desktop has set one up.
    if (documents.empty()) {
        if (const std::filesystem::path home = userFolder(SDL_FOLDER_HOME); !home.empty()) {
            documents = home / "Documents";
        }
    }
#endif
    return documents;
}

} // namespace ts2::platform
