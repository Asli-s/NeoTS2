#include "content/scripts.hpp"

#include "content/install.hpp"
#include "formats/dbpf.hpp"
#include "formats/resource_types.hpp"

#include <exception>

namespace ts2::content {

namespace fs = std::filesystem;

std::optional<fs::path> objectScriptsPackage(const fs::path& installRoot) {
    return newestDataFile(findProducts(installRoot), "Res/ObjectScripts/ObjectScripts.package");
}

ObjectScripts loadObjectScripts(const fs::path& path) {
    dbpf::Package package{path};
    ObjectScripts result;
    for (const auto& e : package.entries()) {
        if (e.key.type != types::kLuaModule && e.key.type != types::kLuaScript) {
            continue;
        }
        try {
            auto script = luascript::parse(package.read(e));
            (e.key.type == types::kLuaModule ? result.modules : result.scripts).push_back(std::move(script));
        } catch (const std::exception& ex) {
            result.problems.push_back("script " + std::to_string(e.key.instance) + ": " + ex.what());
        }
    }
    return result;
}

} // namespace ts2::content
