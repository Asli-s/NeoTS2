#pragma once

// simrun <install> --hood-objects <neighborhood package> [new package]: runs the neighborhood view's global
// objects. The neighborhood is only read. The new package is never written over a file.
int checkHoodObjects(const char* install, const char* package, const char* newPackage);
