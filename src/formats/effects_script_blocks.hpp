#pragma once

#include "formats/effects_script_line.hpp"

#include <vector>

// The words inside an effect script's blocks. Each `...Word` runs one line and returns false for a word its block doesn't
// have. Each `default...` is the block a script starts from.
namespace ts2::effects::script {

struct PathLines {
    std::vector<Vec3> places, velocities;
    std::vector<float> speeds, times;
    bool tractor = false;
};
bool pathWord(PathLines& path, Line& line);

ParticleBlock defaultParticles();
bool particleWord(ParticleBlock& block, Line& line);
PathLines openPath(ParticleBlock& block, Line& line);
void closePath(ParticleBlock& block, const PathLines& path);
void finish(ParticleBlock& block);

// A block in the making, with what its words need from the lines before them.
struct MetaParticles {
    MetaParticleBlock block;
    std::size_t walks = 0;
    float tractorTime = 0, tractorScale = 1;
};
MetaParticleBlock defaultMetaParticles();
bool metaParticleWord(MetaParticles& meta, Line& line);
PathLines openPath(MetaParticles& meta, Line& line);
void closePath(MetaParticles& meta, const PathLines& path);
void finish(MetaParticles& meta);

DecalBlock defaultDecal();
bool decalWord(DecalBlock& block, Line& line);

void sequenceOptions(SequenceBlock& block, Line& line);
bool sequenceWord(SequenceBlock& block, Line& line);

CameraBlock defaultCamera();
bool cameraWord(CameraBlock& block, Line& line);
bool shakeWord(CameraBlock& block, Line& line);
void cameraOptions(CameraBlock& block, Line& line);

bool modelWord(ModelBlock& block, Line& line);

ScreenBlock defaultScreen();
bool screenWord(ScreenBlock& block, Line& line);

WaterBlock defaultWater();
bool waterWord(WaterBlock& block, Line& line);

} // namespace ts2::effects::script
