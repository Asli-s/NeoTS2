#pragma once

#include "content/material_shine.hpp"
#include "content/recolour_package.hpp"
#include "formats/tga.hpp"
#include "scene/cas_picture.hpp"
#include "scene/part_colour.hpp"
#include "scene/part_looks.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

class LotLife;

class ObjectRecolour {
public:
    using Rgb = ts2::scene::Rgb;

    static std::optional<ObjectRecolour> of(LotLife& life, std::uint32_t object, ts2::scene::Scene& scene, std::vector<int>& slots);

    std::uint32_t object() const { return object_; }
    std::size_t partCount() const { return parts_.parts.size(); }
    const ts2::scene::PartColours& colours() const { return colours_; }
    const std::vector<Rgb>& split(std::size_t part, std::size_t count);
    std::vector<ts2::tga::Pixels> partPictures(const ts2::scene::Scene& scene, unsigned side) const;

    int paint(ts2::scene::Scene& scene, std::size_t part, std::span<const std::optional<Rgb>> colours);
    std::vector<std::size_t> materialNumbers() const;
    std::vector<std::optional<ts2::content::Shine>> shine() const;
    std::vector<int> polish(LotLife& life, ts2::scene::Scene& scene, std::size_t part, const ts2::content::ShineChange& shine);
    std::vector<int> images() const;
    using Materials = std::vector<std::pair<std::size_t, std::vector<int>>>;
    Materials materials(LotLife& life, ts2::scene::Scene& scene, bool coloured);

    std::optional<ts2::scene::PictureView> view(LotLife& life, const ts2::scene::Scene& scene, unsigned width, unsigned height, float turn,
                                                float away) const;

    bool wearsUnsaved() const;
    // The first colour of an unsaved recolour the object wears.
    std::optional<Rgb> unsavedColour() const;
    std::optional<Rgb> mainColour(std::span<const std::optional<Rgb>> colours) const;
    ts2::dbpf::PackageImage package(std::span<const std::optional<Rgb>> colours, std::span<const ts2::content::ShineChange> shine, bool unsaved,
                                      std::string_view changedToken = {}) const;

private:
    struct Polish {
        std::array<float, 3> highlight{}, mirrored{};
        float power = 0;
        int mirror = -1;  // index into Scene::envCubes
        bool locked = false;
    };
    struct Surface {
        std::size_t subset = 0;
        std::optional<std::size_t> linked;
        std::string group;      // lower case
        std::vector<std::string> alsoOn;
        std::size_t shown = 0;
        ts2::scene::Image usual;
        ts2::scene::Image basis;  // the picture that tells the parts and their colours
        std::optional<std::size_t> source;  // the design a recolour was made from, whose picture is the basis
        std::optional<ts2::content::RecolourOrigin> origin;
        ts2::scene::PaintGuide guide;
        bool cutOut = false;
        std::vector<ts2::scene::PartRecolourer> painter;
        std::optional<ts2::content::Shine> shine;
        std::optional<Polish> polish;
        int image = -1;
        std::vector<std::pair<int, int>> copies;
    };
    struct Tile {
        std::uint32_t object = 0;
        int mesh = -1;
        ts2::scene::Transform place;
    };

    std::vector<Surface>::const_iterator surfaceOf(std::size_t subset, std::optional<std::size_t> linked) const;
    std::span<const ts2::content::OtherDesign> designs(const Surface& surface) const;
    const std::vector<ts2::content::RecolourState>& looks(const Surface& surface) const;
    std::vector<ts2::scene::PlacedMesh> meshes(const ts2::scene::Scene& scene) const;
    bool findTiles(LotLife& life, ts2::scene::Scene& scene);
    void findSubsets(LotLife& life, ts2::scene::Scene& scene);
    bool addSubset(LotLife& life, ts2::scene::Scene& scene, const ts2::content::DesignSubset& subset,
                   std::span<const ts2::content::DesignSubset> followers);
    void addSurface(const ts2::scene::Scene& scene, std::size_t subset, std::optional<std::size_t> linked, const std::string& group, int material);
    void findColours(const ts2::scene::Scene& scene);
    std::vector<ts2::scene::Image> findSource(Surface& surface) const;
    void restoreSplits();
    std::string originMark(std::size_t surface) const;
    void makePainter(std::size_t surface);
    ts2::scene::Image fullGuide(const Surface& surface) const;
    float areaOf(const ts2::scene::Scene& scene, const std::string& group) const;
    int coloured(ts2::scene::Scene& scene, Surface& surface, int material) const;
    static bool isOn(const Surface& surface, const std::string& group);
    static void wear(const Surface& surface, const ts2::scene::Material& own, ts2::scene::Material& copy);

    std::uint32_t object_ = 0;
    std::vector<Tile> tiles_;
    std::vector<ts2::content::RecolourSubset> subsets_;
    std::vector<std::vector<ts2::content::OtherDesign>> designs_;
    std::vector<Surface> surfaces_;
    ts2::scene::MeshParts parts_;
    ts2::scene::PartColours colours_;
    std::vector<std::map<std::size_t, std::array<std::vector<Rgb>, 2>>> splits_;
};

} // namespace app
