#include "paths/any_case.hpp"

#include "paths/names.hpp"

#include <system_error>

namespace ts2::paths {

namespace fs = std::filesystem;

fs::path anyCase(const fs::path& path) {
    std::error_code error;
    if (path.empty() || fs::exists(path, error)) {
        return path;
    }
#ifdef _WIN32
    return path;
#else
    const fs::path parent = path.parent_path();
    if (parent.empty() || parent == path) {
        return path;
    }
    const fs::path folder = anyCase(parent);
    const std::string wanted = foldedName(path.filename());
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (!wanted.empty() && foldedName(it->path().filename()) == wanted) {
            return it->path();
        }
    }
    return path;
#endif
}

} // namespace ts2::paths
