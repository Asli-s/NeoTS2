#pragma once

// simrun <install> --check-pet-shape <character package>: builds a made pet's face, body, tail and
// ears from its age data and compares every point with the meshes the game saved. Returns 0 when
// all match.
int checkPetShape(const char* install, const char* characterFile);

// Compares the DNA made from a saved pet's age data with the record its neighborhood package holds.
int checkPetDna(const char* install, const char* characterFile, const char* neighborhoodPackage);
