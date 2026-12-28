#include "content/material_scripts.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "paths/any_case.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <string_view>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

template <typename Read>
void eachScript(const std::vector<Product>& products, Read&& read) {
    auto ordered = products;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Product& a, const Product& b) { return a.releaseOrder < b.releaseOrder; });
    std::set<fs::path> seen;
    for (const auto& product : ordered) {
        for (const auto& objects : product.objectPackages) {
            fs::path res = objects.parent_path();
            while (res.has_relative_path() && lower(res.filename().string()) != "res") {
                res = res.parent_path();
            }
            const fs::path file = paths::anyCase(res / "Materials" / "Materials.package");
            std::error_code ec;
            if (!fs::is_regular_file(file, ec) || !seen.insert(file).second) {
                continue;
            }
            const auto leftOut = [](const std::exception& ex) { diag::warnOnce(std::string("material scripts: one that can't be read is left out: ") + ex.what()); };
            try {
                dbpf::Package package{file};
                for (const auto& e : package.entries()) {
                    if (e.key.type != kMaterialScript) {
                        continue;
                    }
                    std::vector<std::uint8_t> bytes;
                    try {
                        bytes = package.read(e);
                    } catch (const std::exception& ex) {
                        leftOut(ex);
                        continue;
                    }
                    read(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                }
            } catch (const std::exception& ex) {
                leftOut(ex);
            }
        }
    }
}

std::map<std::string, std::string> scriptedTextures(const std::vector<Product>& products, std::string_view macro) {
    std::map<std::string, std::string> out;
    const std::string kCreate = "create " + std::string(macro) + "(";
    eachScript(products, [&](std::string_view text) {
        for (std::size_t at = text.find(kCreate); at != std::string_view::npos; at = text.find(kCreate, at + 1)) {
            const std::size_t from = at + kCreate.size();
            const std::size_t end = text.find(')', from);
            if (end == std::string_view::npos) {
                break;
            }
            std::istringstream in{std::string(text.substr(from, end - from))};
            std::string material, texture;
            if (in >> material >> texture) {
                out[material] = texture;
            }
        }
    });
    return out;
}

// Comments are the rest of a line after # and whole lines from #< to #>.
bool nextLine(std::string_view& script, bool& inBlock, std::string_view& line) {
    while (!script.empty()) {
        const std::size_t end = std::min(script.find('\n'), script.size());
        line = script.substr(0, end);
        script.remove_prefix(std::min(end + 1, script.size()));
        inBlock = inBlock || line.starts_with("#<");
        if (inBlock) {
            inBlock = line.find("#>") == std::string_view::npos;
            continue;
        }
        line = line.substr(0, line.find('#'));
        return true;
    }
    return false;
}

std::string_view takeWord(std::string_view& line) {
    constexpr std::string_view kSpace = " \t\r";
    line.remove_prefix(std::min(line.find_first_not_of(kSpace), line.size()));
    const std::string_view word = line.substr(0, line.find_first_of(kSpace));
    line.remove_prefix(word.size());
    return word;
}

} // namespace

std::map<std::string, std::string> neighborhoodRoadTextures(const std::vector<Product>& products) {
    return scriptedTextures(products, "NHoodRoadMaterial");
}

std::map<std::string, std::string> lotSkirtRoadTextures(const std::vector<Product>& products) {
    return scriptedTextures(products, "LotSkirtRoadMaterialInstance");
}

void readScriptMaterials(std::string_view script, ScriptMaterials& out) {
    bool inBlock = false;
    ScriptMaterial* material = nullptr;
    for (std::string_view line; nextLine(script, inBlock, line);) {
        const std::string word = lower(std::string(takeWord(line)));
        if (word == "materialdefinition") {
            std::string name = lower(std::string(takeWord(line)));
            std::erase(name, '"');
            // A name with a $ or & is filled in by a macro.
            material = name.empty() || name.find_first_of("$&") != std::string::npos ? nullptr : &(out[name] = {});
        } else if (word == "end") {
            material = nullptr;
        } else if (material != nullptr && word == "setdefinition") {
            material->type = std::string(takeWord(line));
        } else if (material != nullptr && word == "addparam") {
            const std::string name(takeWord(line));
            std::string value;
            for (const char c : line) {
                if (std::string_view("()\" \t\r").find(c) == std::string_view::npos) {
                    value += c;
                }
            }
            material->properties[name] = value;
        }
    }
}

ScriptMaterials scriptMaterials(const std::vector<Product>& products) {
    ScriptMaterials out;
    eachScript(products, [&](std::string_view text) { readScriptMaterials(text, out); });
    return out;
}

std::optional<bool> drawsCensorBlocks(std::string_view script) {
    std::optional<bool> draws;
    bool inBlock = false;
    for (std::string_view line; nextLine(script, inBlock, line);) {
        if (line.find("define CensorCompositingMaterial") != std::string_view::npos) {
            draws = false;
        } else if (draws && line.find("enddef") != std::string_view::npos) {
            break;
        } else if (draws && line.find("\"CensorTexture\"") != std::string_view::npos) {
            draws = true;
        }
    }
    return draws;
}

} // namespace ts2::content
