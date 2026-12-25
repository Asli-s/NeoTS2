#include "content/lot_content.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/objd.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

namespace ts2::content {

namespace {

constexpr std::uint32_t kPatternProperties = 0xCCA8E925, kFenceProperties = 0x2CB230B8, kRoofProperties = 0xACA8EA06,
                        kTerrainPaintProperties = 0x4DCADB7E, kMaterialOverride = 0x4C697E5A;
constexpr std::size_t kGlobalSimObject = 0x2A;  // object data

enum class Kind { WallPattern, FloorPattern, RoofPattern, TerrainPaint, Fence, Object, Recolour };

const char* typeName(Kind kind) {
    switch (kind) {
    case Kind::WallPattern: return "WallPattern";
    case Kind::FloorPattern: return "FloorPattern";
    case Kind::RoofPattern: return "RoofPattern";
    case Kind::TerrainPaint: return "TerrainPaint";
    case Kind::Fence: return "Fence";
    case Kind::Object: return "Object";
    case Kind::Recolour: return "DesignModeResource";
    }
    return "UnknownType";
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c); });
    return text;
}

// The other entries of a lot's pattern list name the game's own materials.
std::set<std::uint32_t> patternGuids(const std::map<std::uint16_t, stringmap::Entry>& patterns) {
    std::set<std::uint32_t> out;
    for (const auto& [id, entry] : patterns) {
        std::uint32_t guid = 0;
        const char* end = entry.name.data() + entry.name.size();
        if (const auto read = std::from_chars(entry.name.data(), end, guid, 16); read.ec == std::errc{} && read.ptr == end) {
            out.insert(guid);
        }
    }
    return out;
}

// The texture names of the terrain paints that show on the lot, lowercase. A lot keeps the paints it
// once used, so only those with any strength left count.
std::set<std::string> laidGroundPaints(const Lot& lot) {
    std::set<std::string> paints;
    if (lot.terrainTextures) {
        for (std::size_t i = 0; i < lot.terrainTextures->paints.size(); ++i) {
            const auto strength = lot.flatGrids.find(kFirstPaintMapInstance + static_cast<std::uint32_t>(i));
            if (strength != lot.flatGrids.end() &&
                std::any_of(strength->second.elements.begin(), strength->second.elements.end(), [](std::uint8_t v) { return v != 0; })) {
                paints.insert(lower(lot.terrainTextures->paints[i]));
            }
        }
    }
    return paints;
}

bool isProperties(std::uint32_t type) {
    return type == kPatternProperties || type == kFenceProperties || type == kRoofProperties || type == kTerrainPaintProperties || type == kMaterialOverride;
}

struct ReadResource {
    const ResourceIndex::Resource* resource = nullptr;
    std::vector<std::uint8_t> bytes;  // empty when it can't be read
};

// Nearly every package has to be opened for these, and waiting for the files takes the time, so
// several threads read.
std::vector<ReadResource> readDescriptions(const ResourceIndex& downloads, const std::atomic<bool>& stop) {
    std::vector<ReadResource> out;
    for (const auto& r : downloads.resources()) {
        if (isProperties(r.entry.key.type) || r.entry.key.type == types::kObjectDefinition) {
            out.push_back({&r, {}});
        }
    }
    std::map<std::size_t, std::vector<std::size_t>> byPackage;
    for (std::size_t i = 0; i < out.size(); ++i) {
        byPackage[downloads.packageNumber(out[i].resource->package)].push_back(i);
    }
    const std::vector<std::pair<std::size_t, std::vector<std::size_t>>> packages(byPackage.begin(), byPackage.end());
    std::atomic<std::size_t> next{0};
    std::atomic<bool> unread{false};
    const auto work = [&] {
        for (std::size_t i = next++; i < packages.size() && !stop; i = next++) {
            try {
                dbpf::Package package(downloads.packagePath(packages[i].first));
                for (const std::size_t at : packages[i].second) {
                    out[at].bytes = package.read(out[at].resource->entry);
                }
            } catch (const std::exception&) {
                unread = true;
            }
        }
    };
    constexpr unsigned kMostThreads = 8;
    std::vector<std::thread> threads;
    const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads);
    threads.reserve(count);
    try {
        for (unsigned i = 1; i < count && i < packages.size(); ++i) {
            threads.emplace_back(work);
        }
    } catch (const std::system_error&) {
    }
    work();
    for (std::thread& thread : threads) {
        thread.join();
    }
    if (unread) {
        diag::warnOnce("lot pack: custom content that can't be read is left out");
    }
    return out;
}

void checkStop(const std::atomic<bool>& stop) {
    if (stop) {
        throw std::runtime_error("stopped");
    }
}

} // namespace

bool usesCovering(const Lot& lot, bool wall, std::uint32_t guid) {
    return patternGuids(wall ? lot.wallPatterns : lot.floorPatterns).contains(guid) || (wall && patternGuids(lot.stageWallPatterns).contains(guid));
}

bool usesFence(const Lot& lot, std::uint32_t guid) {
    return std::ranges::any_of(lot.savedWallCoverings, [&](const auto& wall) { return wall.type == guid; });
}

bool hasGroundPaint(const Lot& lot, const std::string& texture) {
    return laidGroundPaints(lot).contains(lower(texture));
}

sims2pack::PackedFile packedDownload(const ResourceIndex& downloads, std::size_t package, const std::string& type) {
    sims2pack::PackedFile file;
    file.source = downloads.packagePath(package);
    file.name = paths::utf8Text(file.source.filename());
    file.type = type;
    dbpf::Package source(file.source);
    file.identity = sims2pack::identify(source, packageNameGroup(file.source));
    file.size = std::filesystem::file_size(file.source);
    return file;
}

std::vector<sims2pack::PackedFile> lotContent(const Lot& lot, const ResourceIndex& downloads, const std::atomic<bool>& stop) {
    const std::set<std::uint32_t> walls = patternGuids(lot.wallPatterns), floors = patternGuids(lot.floorPatterns);
    std::set<std::uint32_t> roofs, fences;
    const std::set<std::string> paints = laidGroundPaints(lot);
    for (const auto& roof : lot.roofs) {
        roofs.insert(roof.pattern);
    }
    for (const auto& wall : lot.savedWallCoverings) {
        fences.insert(wall.type);
    }

    std::vector<std::pair<std::size_t, Kind>> found;  // package numbers
    std::set<std::size_t> used;
    const auto use = [&](const ResourceIndex::Resource& r, Kind kind) {
        const std::size_t package = downloads.packageNumber(r.package);
        if (used.insert(package).second) {
            found.emplace_back(package, kind);
        }
    };
    struct Definition {
        const ResourceIndex::Resource* resource = nullptr;
        std::uint32_t masterId = 0;
        bool globalSimObject = false;
    };
    std::map<std::uint32_t, Definition> definitions;  // by GUID
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> masters;  // multi-tile objects' own GUIDs, by group and master id
    std::map<std::uint32_t, std::vector<const ResourceIndex::Resource*>> recolours;  // by the GUID each was made for
    std::array<std::vector<const ResourceIndex::Resource*>, 5> patterns;  // by Kind, up to Fence
    const auto pattern = [&](const ResourceIndex::Resource& r, Kind kind) { patterns[static_cast<std::size_t>(kind)].push_back(&r); };
    const std::vector<ReadResource> descriptions = readDescriptions(downloads, stop);
    checkStop(stop);
    for (const auto& [resource, bytes] : descriptions) {
        const auto& r = *resource;
        const std::uint32_t type = r.entry.key.type;
        if (bytes.empty()) {
            continue;
        }
        try {
            if (!isProperties(type)) {
                const auto definition = objd::parse(bytes);
                const std::uint32_t masterId = definition.field(objd::field::kMultiTileMasterId);
                if (definition.isMultiTileMaster()) {
                    masters[{r.entry.key.group, masterId}] = definition.guid();
                }
                definitions[definition.guid()] = {&r, masterId, definition.field(kGlobalSimObject) != 0};
                continue;
            }
            auto set = propset::parse(bytes);
            const std::uint32_t guid = propset::number(set, "guid");
            if (type == kMaterialOverride) {
                recolours[propset::number(set, "objectGUID")].push_back(&r);
            } else if (type == kTerrainPaintProperties) {
                if (paints.contains(lower(set["texturetname"]))) {
                    pattern(r, Kind::TerrainPaint);
                }
            } else if (type == kFenceProperties) {
                if (fences.contains(guid)) {
                    pattern(r, Kind::Fence);
                }
            } else if (type == kRoofProperties) {
                if (roofs.contains(guid)) {
                    pattern(r, Kind::RoofPattern);
                }
            } else if (lower(set["type"]) == "floor") {
                if (floors.contains(guid)) {
                    pattern(r, Kind::FloorPattern);
                }
            } else if (walls.contains(guid)) {
                pattern(r, Kind::WallPattern);
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("lot pack: custom content that can't be read is left out: ") + ex.what());
        }
    }
    for (std::size_t kind = 0; kind < patterns.size(); ++kind) {
        for (const auto* r : patterns[kind]) {
            use(*r, static_cast<Kind>(kind));
        }
    }
    std::set<std::uint32_t> seen;
    for (const LotObject& object : lot.objects) {
        if (!object.type || object.type->kind == objt::kPersonKind || !seen.insert(object.type->guid).second) {
            continue;
        }
        const auto definition = definitions.find(object.type->guid);
        if (definition == definitions.end() || definition->second.globalSimObject) {
            continue;
        }
        use(*definition->second.resource, Kind::Object);
        // Recolours are made for a multi-tile object as a whole, not for its parts.
        const auto master = definition->second.masterId != 0 ? masters.find({definition->second.resource->entry.key.group, definition->second.masterId}) : masters.end();
        const auto made = recolours.find(master != masters.end() ? master->second : object.type->guid);
        if (made != recolours.end()) {
            for (const auto* r : made->second) {
                use(*r, Kind::Recolour);
            }
        }
    }

    std::vector<sims2pack::PackedFile> out;
    std::set<std::string> packed;  // types and checksums: the same package twice in Downloads is packed once
    for (const auto& [number, kind] : found) {
        checkStop(stop);
        sims2pack::PackedFile file = packedDownload(downloads, number, typeName(kind));
        if (packed.insert(file.type + file.identity.checksum).second) {
            out.push_back(std::move(file));
        }
    }
    return out;
}

} // namespace ts2::content
