#include "formats/cinematic_scene.hpp"

#include "formats/binary_reader.hpp"

#include <stdexcept>
#include <string_view>

namespace ts2::cinematic {
namespace {

constexpr std::uint32_t kContainerVersion = 0xFFFF0001;
constexpr std::uint32_t kSceneVersion = 4;

// A class header: its name, id and version. Returns the version.
std::uint32_t classHeader(BinaryReader& r, std::string_view expected) {
    if (r.varString() != expected) {
        throw std::runtime_error("cinematic scene: " + std::string(expected) + " expected");
    }
    r.u32();
    return r.u32();
}

// The names in a comma separated list, without the spaces around them.
std::vector<std::string> namesIn(std::string_view list) {
    std::vector<std::string> names;
    while (!list.empty()) {
        const std::size_t comma = list.find(',');
        std::string_view name = list.substr(0, comma);
        list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
        const std::size_t first = name.find_first_not_of(" \t\r\n");
        if (first != std::string_view::npos) {
            names.emplace_back(name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1));
        }
    }
    return names;
}

} // namespace

std::string Scene::cameraClip(std::uint32_t index) const {
    return cameraClips > 1 ? camera + "-" + std::to_string(index + 1) : camera;
}

Scene parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    if (r.u32() != kContainerVersion) {
        throw std::runtime_error("cinematic scene: unknown container version");
    }
    r.skip(r.u32Count(16) * 16);  // links to other resources, none in the game's files
    if (r.u32() != 1 || r.u32() != kType) {
        throw std::runtime_error("cinematic scene: not a single scene");
    }
    if (classHeader(r, "cCinematicScene") != kSceneVersion) {
        throw std::runtime_error("cinematic scene: unknown version");
    }
    classHeader(r, "cSGResource");

    Scene scene;
    scene.name = r.varString();
    scene.camera = r.varString();
    constexpr std::size_t kSmallestActor = 11;  // four empty texts, three flags and the groups
    const std::size_t actors = r.u32Count(kSmallestActor);
    scene.actors.reserve(actors);
    for (std::size_t i = 0; i < actors; ++i) {
        Actor& a = scene.actors.emplace_back();
        a.name = r.varString();
        a.required = r.u8() != 0;
        a.sceneName = r.varString();
        a.renderGroups = r.u32();
        a.created = r.u8() != 0;
        a.atOrigin = r.u8() != 0;
        a.model = r.varString();
        a.animations = namesIn(r.varString());
    }
    scene.origin = r.u32();
    scene.cameraClips = r.u32();
    if (scene.origin >= scene.actors.size()) {
        throw std::runtime_error("cinematic scene: no origin actor");
    }
    return scene;
}

} // namespace ts2::cinematic
