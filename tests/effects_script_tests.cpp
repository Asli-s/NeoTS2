#include "test_resources.hpp"
#include "test_support.hpp"

#include "content/cameras.hpp"
#include "formats/effects_script.hpp"
#include "formats/hash.hpp"
#include "scene/effect_motion.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ts2;
using Particles = effects::ParticleBlock;
using Meta = effects::MetaParticleBlock;
using Vec3 = std::array<float, 3>;

bool close(float a, float b) { return std::abs(a - b) < 1e-4f; }
bool close(const Vec3& a, const Vec3& b) { return close(a[0], b[0]) && close(a[1], b[1]) && close(a[2], b[2]); }

effects::File read(std::string_view text) {
    effects::File file;
    const auto report = effects::addScript(file, text);
    CHECK(report.error.empty());
    return file;
}

Particles particles(const std::string& lines) { return read("particles a\n" + lines + "\nend\n").particles.at(0); }
Meta meta(const std::string& lines) { return read("metaParticles a\n" + lines + "\nend\n").metaParticles.at(0); }

std::string errorOf(std::string_view text) {
    effects::File file;
    return effects::addScript(file, text).error;
}
bool fails(const std::string& line) { return !errorOf("particles a\n" + line + "\nend\n").empty(); }

void scriptsMakeEffects() {
    const auto file = read("# bees\r\n"
                           "particles Bees   # around the hive\r\n"
                           "  life 4 2\r\n"
                           "  rate 3 -loop 1\r\n"
                           "  emit -dir (0, 0, 2) (0.5, 0.5, 0) -speed 1 0.25\r\n"
                           "  source -box (1, 2, 3) -offset (0, 0, 1)\r\n"
                           "  size 0.1 0.2 -vary 0.5\r\n"
                           "  color255 (255, 0, 51)\r\n"
                           "  alpha 1\r\n"
                           "  texture \"hive bees\" -tile 4 2 -draw additive\r\n"
                           "end\r\n"
                           "#< effect hidden\r\n end #< inner #> \r\n#>\r\n"
                           "effect Hive_Active -priority 2 -rigid\r\n"
                           "  particleEffect bees -offset (0, 0, 0.5) -scale 2 -lodRange 2 5\r\n"
                           "end");
    CHECK(file.effects.size() == 1 && file.particles.size() == 1);
    const auto* effect = file.find("hive_active");
    CHECK(effect && effect->level == 2 && effect->flags == effects::VisualEffect::kRigid && effect->components.size() == 1);
    const auto& part = effect->components.at(0);
    CHECK(part.type == 1 && part.index == 0 && part.scale == 2 && close(part.offset, {0, 0, 0.5f}) && part.lowestDetail == 2 && part.detailEnd == 5);
    const Particles& b = file.particles[0];
    CHECK((b.life == std::array<float, 2>{2, 6}) && b.prewarm == 4 && b.interval == 1 && b.burstLimit == 0 && b.count.values == std::vector<float>{3});
    CHECK(close(b.directionLow, {-0.5f, -0.5f, 1}) && close(b.directionHigh, {0.5f, 0.5f, 1}) && (b.speed == std::array<float, 2>{0.75f, 1.25f}));
    CHECK(close(b.spawnLow, {-1, -2, -2}) && close(b.spawnHigh, {1, 2, 4}));
    CHECK((b.size.values == std::vector<float>{0.1f, 0.2f}) && b.sizeVary == 0.5f && close(b.colours.at(0), {1, 0, 0.2f}));
    CHECK(b.texture == "hive bees" && b.atlasColumns == 4 && b.atlasRows == 2 && b.blend == Particles::Additive);
}

void scriptNumbersAreSums() {
    CHECK(close(particles("stretch (1 + 2 * (3 - 1) / 4)").stretch, 2));
    CHECK(close(particles("stretch -.5").stretch, -0.5f) && close(particles("stretch 1.5E-1").stretch, 0.15f) && close(particles("stretch (-(-2))").stretch, 2));
    CHECK(close(particles("force -wind (1, 2)").gravity, {1, 2, 0}) && close(particles("force -wind ((1,2,3) * (2,2,2)) 0.5").gravity, {1, 2, 3}));
    for (const char* line : {"stretch", "stretch 1 2", "stretch (1, 2)", "stretch 0x10", "stretch 1/0", "stretch 1e99", "stretch (1", "stretch 1)", "stretch -", "stretch banana",
                             "stretch \"1", "Stretch 1", "size 1 -Vary 0.5", "size 1 -vary 2", "size 1 -vary 0.1 -vary 0.1", "force -wind (1, 2, 3, 4)", "color (1, 1)", "stretch 1 -fast"}) {
        CHECK(fails(line));
    }
    CHECK(fails("stretch " + std::string(100, '(') + "1" + std::string(100, ')')));
}

void scriptCurves() {
    CHECK(particles("size 2 2 2").size.values == std::vector<float>{2});
    CHECK(particles("size -vary 0.1").size.values == std::vector<float>{0});
    const auto wave = particles("alpha255 9 -sin 51 2").alpha;
    CHECK(wave.packed && close(wave.values.at(0), 0.2f) && close(wave.values.at(1), 12.56637f) && wave.values.at(3) == 0);
    CHECK(particles("rate -sin").count.values == std::vector<float>{30});
    CHECK(fails("alpha -sin 0"));
}

void anErrorEndsTheScript() {
    effects::File file;
    const auto report = effects::addScript(file, "effect a\nend\neffect b\n  sparkle\nend\neffect c\nend\n");
    CHECK(report.effects == 1 && report.line == 4 && !report.error.empty() && file.knows("a") && !file.knows("b") && !file.knows("c"));
    CHECK(!errorOf("effect a\n").empty() && !errorOf("end\n").empty() && !errorOf("effect a\neffect b\n").empty() && !errorOf("effect a\nend now\n").empty());
    CHECK(!errorOf("effect a\nparticleEffect nothing\nend\n").empty() && !errorOf("effect a\nvisualEffect a\nend\n").empty());
    CHECK(!errorOf("effect a -priority 6\nend\n").empty());
}

void scriptsReplaceEffectsOfTheirLevel() {
    effects::File file;
    file.effects.resize(2);
    file.effects[0].level = 1;
    file.effects[1].level = 3;
    file.names["glow"] = {0, 1};
    CHECK(effects::addScript(file, "effect Glow -hardStop\nend\neffect other\nvisualEffect GLOW\nend\n").error.empty());
    CHECK(file.effects.size() == 3 && file.effects[0].flags == effects::VisualEffect::kHardStop && file.effects[1].flags == 0);
    CHECK(file.find("glow") == &file.effects[1] && file.find("other")->components.at(0).name == "glow");
}

void blocksStartFromOthers() {
    const auto file = read("particles a\nsize 3\nlife 1\nend\nparticles b : A\nlife 2\nend\neffect e\nparticleEffect a\nend\nparticles a\nsize 5\nend\n");
    CHECK(file.particles.size() == 2 && file.particles[1].size.values == std::vector<float>{3} && file.particles[1].life[0] == 2);
    CHECK(file.effects.at(0).components.at(0).index == 0 && file.particles[0].size.values == std::vector<float>{5} && file.particles[0].life[0] == 2);
    CHECK(!errorOf("particles b : missing\nend\n").empty() && !errorOf("particles b: a\nend\n").empty());
}

void partsTurnInOrder() {
    const auto file = read("particles a\nend\neffect e\nparticleEffect a -rotateZ 0.25\nparticleEffect a -rotateX 0.25\nparticleEffect a -rotateXYZ 0.25 0 0.25\nend\n");
    const auto& parts = file.effects.at(0).components;
    const auto times = [](const std::array<float, 9>& m, const Vec3& v) {
        return Vec3{m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
    };
    CHECK(close(times(parts.at(0).orientation, {1, 0, 0}), {0, 1, 0}) && close(times(parts.at(1).orientation, {0, 1, 0}), {0, 0, 1}));
    CHECK(close(times(parts.at(2).orientation, {0, 1, 0}), {0, 0, 1}) && close(times(parts.at(2).orientation, {1, 0, 0}), {0, 1, 0}));
}

void selectsShareTheirChances() {
    const auto file = read("particles a\nend\neffect e\nselect\nparticleEffect a -prob 0.5\nparticleEffect a\nparticleEffect a\nend\nselect\nend\nparticleEffect a\nend\n");
    const auto& parts = file.effects.at(0).components;
    CHECK(parts.at(0).weight == 32768 && parts.at(1).weight == 32767 && parts.at(2).weight == 32767);
    CHECK(parts.at(0).group == 1 && parts.at(2).group == 1 && parts.at(3).group == 0 && parts.at(3).weight == 0);
    CHECK(!errorOf("particles a\nend\neffect e\nparticleEffect a -prob 1\nend\n").empty());
}

void scriptPartsOfEveryKind() {
    const auto file = read("decal d\n texture grass -draw modulate -water\n life 3 -sustain\n size 2\nend\n"
                           "sequence s -loop -noStop\n play a 1 2\n wait 3\nend\n"
                           "camera c\n life 2\n fov 0.1 0.2\n control -slave -noStop\nend\n"
                           "shake k\n length 1\n amplitude 1 0\n table sineY\nend\n"
                           "model m\n name chair_cres\nend\n"
                           "screen f\n mode tint\n length 4 -loop\nend\n"
                           "water w\n drop -size 2 -depth 0.5\nend\n"
                           "light l\nend\n"
                           "soundID Buzz FF00\n"
                           "effect e -cameraFacing\n decalEffect d\n sequenceEffect s\n cameraEffect c\n shakeEffect k\n modelEffect m\n modelEffect -name table_cres -size 2\n"
                           " screenEffect f\n waterEffect w\n lightEffect l\n soundEffect -name buzz\n soundEffect -name hum -length 2\n cameraEffect -snapshot\n brushEffect -name dirt\n"
                           " states\n  decalEffect d -flag 3 on -flag 4 off\n end\nend\n");
    CHECK(file.decals.at(0).draw == effects::DecalBlock::Draw::Multiplied && file.decals[0].lifeMode == effects::DecalBlock::Life::Holds && file.decals[0].flags == effects::DecalBlock::kOnWater);
    CHECK(file.sequences.at(0).items.size() == 2 && file.sequences[0].items[1].effect.empty() && (file.sequences[0].items[0].range == std::array<float, 2>{1, 2}));
    CHECK(file.cameras.at(0).flags == (0x2u | 0x4u | 0x20u | 0x8000u) && file.cameras.at(1).shake == effects::CameraBlock::Shake::Sine && file.cameras.at(2).flags == (0x10000u | 0x8000u));
    CHECK(file.models.at(1).model == "table_cres" && file.models[1].size == 2 && file.screens.at(0).colours.size() == 1 && file.waters.at(0).strength == 0.5f);
    CHECK(file.sounds.at(0).track == 0xFF00 && file.sounds.at(1).track == (0xFF000000u | hash::crc24("hum")) && file.sounds[1].length == 2);
    const auto& parts = file.effects.at(0).components;
    CHECK(parts.size() == 14 && parts[2].index == 0 && parts[3].index == 1 && parts[9].flags == effects::Component::kIgnoreLength && parts[10].flags == 0);
    CHECK(parts[13].flags == effects::Component::kStateList && parts[13].state == 8 && parts[13].stateMask == 24 && file.effects[0].stateBits == 24);
    CHECK(file.effects[0].flags == 0x203);
    CHECK(!errorOf("water w\ndrop -size 1\nend\n").empty());
}

void scriptPaths() {
    const auto b = particles("path -tractor\np (0, 0, 0)\np (0, 0, 2)\ndp (0, 0, 2)\nt 4\nend");
    CHECK(b.path.size() == 3 && close(b.path[1].time, 2) && close(b.path[2].time, 4) && close(b.path[1].velocity, {0, 0, 1}));
    CHECK((b.life == std::array<float, 2>{4, 4}) && (b.flags & Particles::kRigidPath) && !(b.flags & Particles::kPulledAlongPath) && (b.flags & Particles::kFromPathStart));
    CHECK(particles("force -drag 1\npath -tractor\np (0, 0, 0)\np (0, 0, 2)\ns 1\nend").flags & Particles::kPulledAlongPath);
    for (const char* lines : {"path\np (0,0,0)\nt 1\nend", "path\np (0,0,0)\np (0,0,0)\nt 1\nend", "path\np (0,0,0)\np (0,0,1)\ns 0\nend", "path\np (0,0,0)\np (0,0,1)\nend",
                              "path\nt 2\nt 1\nend", "path\ns 1\nv (0,0,1)\nend"}) {
        CHECK(fails(lines));
    }
}

void scriptsPullAndBounce() {
    const auto b = particles("attractor 2 -1 -line (0, 0, 1) (0, 3, 0)\nattractor 1 1 -sphere (0, 0, 0) 2\ncollide plane -rect (0, 0, 1) 2 4\ncollide floors -bounce 0.5 0.25\ncollide plane");
    CHECK(b.attractors.size() == 2 && close(b.attractors[0].direction, {0, 1, 0}) && b.attractors[1].direction[0] == 2);
    CHECK(b.colliders.size() == 2 && close(b.colliders[0].point, {-1, -2, 1}) && b.colliders[1].kind == effects::Collider::Kind::Floors && b.colliders[1].slide == 0.25f);
    std::vector<Vec3> points(1);
    Vec3 force{};
    const std::vector<effects::Attractor> line{{2, {}, {{1}, false}, 1, -1, {0, 1, 0}}};
    CHECK(scene::addPull(line, points, {3, 5, 0}, force) && close(force, {-1, 0, 0}));
    force = {};
    const std::vector<effects::Attractor> ball{{4, {}, {{1}, false}, 1, -1, {2, 0, 0}}};
    CHECK(scene::addPull(ball, points, {5, 0, 0}, force) && close(force, {-1, 0, 0}));
}

void scriptMetaParticles() {
    const auto b = meta("effect spark\ninject 4 -single\nsource -sphere 1 -pinToTerrain\nrandomWalk -sync -strength 2 1\nrandomWalk -mix 0.5\nforce -tractor (0, 0, 2) 1 3\nalign dirX -damp 0.5");
    CHECK(b.effect == "spark" && b.burstLimit == 1 && b.count.values == std::vector<float>{4} && close(b.interval, 0.001f));
    CHECK(b.flags == (0x1u | 0x800u | 0x4000u | 0x800000u | 0x1000000u | 0x20000000u));
    CHECK((b.wander[0].speed == std::array<float, 2>{1, 3}) && b.wander[1].upward == 0.5f && b.alignment == 2 && b.alignSmoothing == 0.5f);
    CHECK(b.path.size() == 1 && close(b.path[0].velocity, {0, 0, 1}) && b.path[0].time == 3);
    CHECK(!errorOf("metaParticles a\nrandomWalk\nrandomWalk\nrandomWalk\nend\n").empty());
}

void scriptsIncludeOthers() {
    effects::File file;
    const auto open = [](std::string_view name) -> std::optional<std::string> {
        return name == "sets/a.fx" ? std::optional<std::string>("effect a\nend\ninclude b.fx\n") : name == "sets/b.fx" ? std::optional<std::string>("effect b\nend\n\nbad\n") : std::nullopt;
    };
    const auto report = effects::addScript(file, "sinclude missing.fx\ninclude sets/a.fx\neffect c\nend\n", open);
    CHECK(file.knows("a") && file.knows("b") && !file.knows("c") && report.file == "sets/b.fx" && report.line == 4);
    effects::File loop;
    CHECK(!effects::addScript(loop, "include x\n", [](std::string_view) { return std::optional<std::string>("include x\ninclude x\n"); }).error.empty());
}

void attractorsWithoutAShapeCount() {
    CHECK(particles("attractor 1 1").flags & Particles::kAttractor);
    CHECK(particles("attractor 1 1").attractors.empty());
    CHECK(particles("force -gravity 2 -presetAttractor 1 1").flags & Particles::kAttractor);
}

void unusedWordsAreAccepted() {
    CHECK(errorOf("brushID dirt 4\neffect a\nend\n").empty());
    CHECK(errorOf("metaParticles a\nterrainCollide -limitHeight 2\nrandomWalk -mix 0.5 -preferDir\nend\n").empty());
    CHECK(!errorOf("metaParticles a\nrandomWalk -preferDir\nend\n").empty());
}

void copiesOfLargeBlocksHaveALimit() {
    std::string text = "sequence a0\n";
    for (int i = 0; i < 16; ++i) {
        text += "play " + std::string(60000, 'x') + "\n";
    }
    text += "end\n";
    CHECK(errorOf(text + "sequence b : a0\nend\n").empty());
    for (int i = 0; i < 64; ++i) {
        text += "sequence a" + std::to_string(i + 1) + " : a" + std::to_string(i) + "\nend\n";
    }
    CHECK(!errorOf(text).empty());
}

void theInstallsScriptIsRead() {
    namespace fs = std::filesystem;
    const fs::path root = testres::gameFolder("neots2-effect-script-test", {});
    const fs::path plugins = root / "base" / "TSBin" / "Plugins";
    fs::create_directories(plugins / "more");
    std::ofstream(root / "outside.fx") << "effect outside\nend\n";
    std::ofstream(plugins / "more" / "b.fx") << "effect b\nend\n";
    std::ofstream(plugins / "main.fx") << "include more\\b.fx\neffect a\nend\nsinclude ..\\..\\..\\outside.fx\nsinclude caf\xe9.fx\neffect c\nend\n";
    effects::File file;
    content::addEffectScript(root, file);
    CHECK(file.effects.size() == 3 && file.knows("a") && file.knows("b") && file.knows("c"));
    fs::remove_all(root);
}

} // namespace

std::vector<Test> effectsScriptTests() {
    return {
        {"effect scripts make effects", scriptsMakeEffects},
        {"effect script numbers are sums", scriptNumbersAreSums},
        {"effect script curves", scriptCurves},
        {"an error ends the effect script", anErrorEndsTheScript},
        {"effect scripts replace effects of their level", scriptsReplaceEffectsOfTheirLevel},
        {"effect script blocks start from others", blocksStartFromOthers},
        {"effect script parts turn in order", partsTurnInOrder},
        {"effect script selects share their chances", selectsShareTheirChances},
        {"effect script parts of every kind", scriptPartsOfEveryKind},
        {"effect script paths", scriptPaths},
        {"effect scripts pull and bounce", scriptsPullAndBounce},
        {"effect script metaparticles", scriptMetaParticles},
        {"effect scripts include others", scriptsIncludeOthers},
        {"attractors without a shape count", attractorsWithoutAShapeCount},
        {"effect script words without a use are accepted", unusedWordsAreAccepted},
        {"copies of large effect script blocks have a limit", copiesOfLargeBlocksHaveALimit},
        {"the install's effect script is read", theInstallsScriptIsRead},
    };
}
