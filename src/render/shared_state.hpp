// What every renderer keeps of the scene on the CPU: its materials and instances, which are shown
// and how they are lit and posed, and the settings. A renderer adds what it uploads to its GPU.
#pragma once

#include "render/irenderer.hpp"
#include "render/lamp_shadows.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace ts2::render {

enum class ImposterLayer { Ground, Building };

class RendererState : public IRenderer {
public:
    void show(std::vector<std::uint8_t> visible) override;
    bool posedInView(std::size_t instance, const Camera& camera, unsigned width, unsigned height) const override;
    void setClearColor(float r, float g, float b) override { clear_[0] = r; clear_[1] = g; clear_[2] = b; }
    void showSprites(std::vector<Sprite>& sprites, bool scene = true) override;
    void showParticles(std::vector<scene::ParticleVertex>& vertices, std::vector<ParticleBatch>& batches) override {
        particleVertices_.swap(vertices);
        particleBatches_.swap(batches);
    }
    void setSpriteScale(float scale) override { spriteScale_ = scale; }
    void setTerrainTiles(float tiles) override { terrainTiles_ = tiles; }
    void setDetailedTrees(bool on) override { detailedTrees_ = on; }
    void setJoints(std::size_t instance, const std::vector<scene::Transform>& joints) override;
    void setMorphWeights(std::size_t instance, const std::vector<float>& weights) override;
    void setEyes(std::size_t instance, const std::array<float, 4>& eyes) override;
    // An instance's eye values, all 0 for none.
    std::array<float, 4> eyesOf(std::size_t instance) const;
    // Where an instance's morph weights start in the joint array, in rows of four floats (see
    // skinned.vert.hlsl), kNoMorphWeights for none.
    std::uint32_t morphRow(std::size_t instance) const;
    static constexpr std::uint32_t kNoMorphWeights = 0xFFFFFFFF;
    void setPlace(std::size_t instance, const scene::Transform& transform) override;
    void setMaterials(std::size_t instance, std::vector<int> materials) override;
    void changeMaterials(const scene::Scene& scene, const std::vector<int>& indexes) override;
    void setInstance(const scene::Scene& scene, std::size_t index) override;
    void setLights(const scene::Scene& scene, std::size_t index) override;
    void replaceLightSets(const scene::Scene& scene) override;
    void setImposterLight(const std::array<float, 3>& light) override { imposterLight_ = light; }
    void setNeighborGrounds(const std::vector<std::array<float, 4>>& lots) override { neighborGrounds_ = lots; }
    void setImpostersShown(bool shown) override { impostersShown_ = shown; }
    void setImposterAlpha(std::uint32_t lot, float alpha) override {
        if (alpha >= 1) {
            imposterAlphas_.erase(lot);
        } else {
            imposterAlphas_[lot] = alpha;
        }
    }
    void setImpostersLeftOut(std::set<std::uint32_t> lots) override { impostersLeftOut_ = std::move(lots); }
    bool imposterLeftOut(std::uint32_t lot) const { return impostersLeftOut_.contains(lot); }
    // A lot's imposter's alpha (see setImposterAlpha).
    float imposterAlpha(std::uint32_t lot) const {
        const auto it = imposterAlphas_.find(lot);
        return it == imposterAlphas_.end() ? 1.0f : it->second;
    }
    void setObjectLighting(std::optional<scene::ObjectLighting> lighting) override { objectLighting_ = std::move(lighting); }
    void setTime(float seconds) override { time_ = seconds; }
    void setLotTime(double seconds) override { lotTime_ = seconds; }
    void setBumpMapping(bool on) override { bumpMapping_ = on; }
    void setMaterialDetailBumps(bool on) override { materialDetailBumps_ = on; }
    void setFloorAndWallNormalMapping(bool on) override { floorAndWallNormalMapping_ = on; }
    void setSoftSkinLight(bool on) override { softSkinLight_ = on; }
    void setSnowShimmer(bool on) override { snowShimmer_ = on; }
    void setSnowCursor(std::optional<std::array<float, 3>> ground) override { snowCursor_ = ground; }
    void setSunCasters(std::vector<std::uint8_t> casters) override { sunCasters_ = std::move(casters); }
    void setStreetShadow(int image, const std::array<std::array<float, 4>, 2>& rows) override {
        streetShadow_ = image;
        streetShadowRows_ = rows;
    }
    void setShadows(Shadows shadows) override {
        shadows_ = std::move(shadows);
        std::erase_if(shadows_.casters, [&](const ShadowCaster& c) { return c.objectCamera ? !shadowOptions_.objects : !shadowOptions_.sims; });
        if (!shadowOptions_.objects) {
            shadows_.objects.reset();
        }
    }
    void setShadowOptions(const scene::objectshadow::Options& options) override { shadowOptions_ = options; }
    void setReflections(bool on) override { reflections_ = on; }
    void setWaterReflections(bool on) override { waterReflections_ = on; }
    void setSeaReflections(bool on) override { seaReflections_ = on; }
    void setSpecularHighlights(bool on) override { specularHighlights_ = on; }
    void setHighlight(std::uint32_t object, float ambient) override {
        highlightObject_ = object;
        highlightAmbient_ = ambient;
    }
    void setCensorBoxes(std::vector<scene::CensorBox> boxes) override { censorBoxes_ = std::move(boxes); }
    void setTileHighlight(std::optional<TileHighlight> highlight) override { tileHighlight_ = highlight; }
    void setShapeColor(std::size_t instance, std::optional<std::array<float, 4>> color) override {
        if (instance < instances_.size()) {
            instances_[instance].shapeColor = color;
        }
    }
    void setShapeAdds(std::size_t instance, bool on) override {
        if (instance < instances_.size()) {
            instances_[instance].shapeAdds = on;
        }
    }
    void setRefusedLook(std::size_t instance, bool on) override {
        if (instance < instances_.size()) {
            instances_[instance].refusedLook = on;
        }
    }
    void setShapeLight(std::size_t instance, bool whiteAmbient, bool solid) override {
        if (instance < instances_.size()) {
            instances_[instance].whiteAmbient = whiteAmbient;
            instances_[instance].shapeSolid = solid;
        }
    }
    void setNoReflection(std::size_t instance, bool on) override {
        if (instance < instances_.size()) {
            instances_[instance].noReflection = on;
        }
    }
    void setObjectShadow(std::size_t instance, scene::objectshadow::Kind shadow) override {
        if (instance < instances_.size()) {
            instances_[instance].shadow = shadow;
        }
    }

protected:
    // Takes the light sets the scene has gained (they only ever grow).
    void addLightSets(const scene::Scene& scene);
    // Fills a prepared scene's share with the scene's.
    static void copyScene(PreparedBase& to, const scene::Scene& scene);
    // Swaps the drawn scene's share with a prepared one's, and starts the instances' state over.
    void swapScene(PreparedBase& prepared);
    // A world box around a run of kInstanceBlock instances, so a pass skips a run out of view at once.
    // A run holding a Sim or a primitive without a box is never skipped.
    struct InstanceBlock {
        std::array<float, 3> low{}, high{};
        bool cullable = false;
        bool dirty = true;
    };
    // A posed Sim's world box this frame, so a pass skips its skinned parts out of view. Not valid
    // when some part can't be bounded (see GpuPrimitive::skinBounded).
    struct SkinBox {
        std::array<float, 3> low{}, high{};
        bool valid = false;
    };
    // What the drawn scene keeps of its instances beside its share: which are shown, and how they are
    // posed and shadowed.
    struct InstanceState {
        std::vector<std::uint8_t> visible;
        std::vector<std::vector<int>> instanceMaterials;
        std::vector<int> jointBase, jointCount, morphBase, morphRoom;
        std::vector<std::array<float, 4>> eyes;
        std::vector<float> jointData;
        Shadows shadows;
        std::vector<InstanceBlock> instanceBlocks;
        std::vector<SkinBox> skinBoxes;
        const void* blockMeshes = nullptr;
        std::size_t blockMeshCount = 0;
    };
    // Swaps the drawn scene's share and instance state with a prepared scene's share and `kept`, so
    // that the prepared scene is drawn for a moment. Doing it again puts both back as they were.
    void lendScene(PreparedBase& prepared, InstanceState& kept);

    std::vector<scene::Material> materials_;
    std::vector<scene::Instance> instances_;
    static constexpr std::size_t kInstanceBlock = 64;
    std::vector<scene::CensorBox> censorBoxes_;
    std::vector<InstanceBlock> instanceBlocks_;
    std::vector<SkinBox> skinBoxes_;  // by instance, made each frame
    const void* blockMeshes_ = nullptr;  // the mesh list the boxes were made from
    std::size_t blockMeshCount_ = 0;
    void instanceChanged(std::size_t index) {
        if (index / kInstanceBlock < instanceBlocks_.size()) {
            instanceBlocks_[index / kInstanceBlock].dirty = true;
        }
    }
    // For a mesh replaced in place, which changes the boxes of every instance that uses it.
    void meshesChanged() { instanceBlocks_.clear(); }
    std::vector<std::vector<int>> instanceMaterials_;  // see setMaterials
    std::optional<scene::ObjectLighting> objectLighting_;
    std::array<float, 3> imposterLight_{1, 1, 1};
    std::vector<std::array<float, 4>> neighborGrounds_;
    bool impostersShown_ = true;
    std::map<std::uint32_t, float> imposterAlphas_;  // the imposters that fade, by lot id
    std::set<std::uint32_t> impostersLeftOut_;        // see setImpostersLeftOut
    std::vector<scene::ObjectLighting> lightSets_;  // objects lit by their room
    std::vector<std::uint8_t> visible_;

    // Skinned instances' joint matrices (3x4, by rows), all in one array: where each instance's
    // start (in matrices, -1 for none) and how many it has.
    std::vector<int> jointBase_, jointCount_;
    // Each instance's morph weights in the same array: where they start (in matrices' room, 12
    // floats, -1 for none) and how many floats they have room for.
    std::vector<int> morphBase_, morphRoom_;
    std::vector<std::array<float, 4>> eyes_;  // by instance, as set
    std::vector<float> jointData_;
    bool jointsChanged_ = false;

    std::vector<Sprite> sprites_;
    // Leaves the UI's sprites out while it lives, and puts them back even if drawing throws.
    struct WithoutSprites {
        std::vector<Sprite>& sprites;
        std::vector<Sprite> kept = std::exchange(sprites, {});
        ~WithoutSprites() { sprites = std::move(kept); }
    };
    float spriteScale_ = 1;
    float terrainTiles_ = 0;  // see setTerrainTiles
    bool detailedTrees_ = false;
    std::vector<scene::ParticleVertex> particleVertices_;
    std::vector<ParticleBatch> particleBatches_;
    bool drawScene_ = true;
    bool instancesOnly_ = false;  // while drawing only the instances (see drawInstancesToImage)
    bool ownLights_ = false;      // and lighting all of them with the lighting given there
    bool gameAlpha_ = false;      // and blending alpha by the colour's factors
    float clear_[3] = {0.17f, 0.18f, 0.19f};
    float time_ = 0;
    double lotTime_ = 0;
    bool bumpMapping_ = true;
    bool materialDetailBumps_ = true;
    bool floorAndWallNormalMapping_ = true;
    bool softSkinLight_ = false;
    bool snowShimmer_ = false;
    std::optional<std::array<float, 3>> snowCursor_;
    std::vector<std::uint8_t> sunCasters_;
    LampPicks lampPicks_;     // the lamps casting shadows
    ShadowSims shadowSims_;
    std::vector<std::uint32_t> shadowSimKeys_;  // which Sim each instance is a part of (see ShadowSims::Sim::key), 0 for none
    bool lampsSeen_ = false;  // this frame draws their shadows
    bool sunSeen_ = false;  // this frame's sun shadows are drawn from what the sun sees
    int streetShadow_ = -1;
    std::array<std::array<float, 4>, 2> streetShadowRows_{};
    std::uint32_t highlightObject_ = 0;
    float highlightAmbient_ = 0;
    std::optional<TileHighlight> tileHighlight_;
    Shadows shadows_;
    scene::objectshadow::Options shadowOptions_;
    bool reflections_ = true;
    bool waterReflections_ = true;
    bool openWaterReflects() const { return reflections_ && waterReflections_; }
    bool seaReflections_ = true;
    bool specularHighlights_ = true;
    // This frame's pool caustics are drawn: its tile and shadow map are made (a renderer that draws
    // them sets it).
    bool poolCaustics_ = false;

    // What a frame plan reads (see frame_plan.hpp).
    friend struct FramePlan;
};

} // namespace ts2::render
