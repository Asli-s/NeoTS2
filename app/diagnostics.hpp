#pragma once

namespace app {

// Starts the log and crash reports before anything else runs, and takes their options out of the arguments:
//   --log-folder <folder>  where logs and crash reports go, by default "logs" beside the program
//                          when it can write there (a portable copy), else the user's app data folder
//   --no-crash-dialog      write crash reports without asking anything, and ask nothing as the game starts (for tests)
//   --gpu-debug            turn on the GPU's own checks and log what they find (slower)
//   --crash-test <kind>    crash on purpose, to check reports (see crash::test)
//   --send-report <folder> only send that saved crash report, then end (see report_upload.hpp)
void startDiagnostics(int& argc, char** argv);

// False for a run started with --no-crash-dialog.
bool questionsAllowed();

// The build's version, e.g. "0.1.0-dev.42+8c5f11b976" (see docs/code-guide.md).
const char* buildVersion();
// Whether this is a release build (configured with NEOTS2_RELEASE=ON).
bool releaseBuild();

} // namespace app
