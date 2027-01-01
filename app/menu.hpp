#pragma once

#include "paths/save_folders.hpp"
#include "render/make_renderer.hpp"
#include "settings/screen_choice.hpp"
#include "sim/clock.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

struct MenuOptions {
    int width = ts2::settings::kFirstScreenWidth, height = ts2::settings::kFirstScreenHeight;
    bool fitScreen = false;      // the window fills the screen's free area instead (see WindowOptions::fitScreen)
    std::filesystem::path shot;  // draw one frame to this file and stop
    std::filesystem::path user;  // the game's user folder (Neighborhoods, Downloads, ...)
    bool addNeighborhoods = false;  // add the install's neighborhoods to a user folder with none
    int preview = -1;            // open this neighborhood's preview first
    int play = -1;               // open this neighborhood straight away
    std::string college;         // or this college of it, by its package file name
    std::string bin;             // and open its "families" or "lots" bin
    int lot = 0;                 // or enter this lot of it
    bool createSim = false;      // or open Create a Sim
    int clickX = -1, clickY = -1;  // or the lot under this point of the screen
    int cardX = -1, cardY = -1;    // or open the card of the lot under this point
    int hoverX = -1, hoverY = -1;  // the mouse rests here (for a picture with a tooltip)
    // Points of the lot's panels clicked before its picture: x, y and the kind (0 left click, 1 right
    // click, 2 the mouse resting there).
    std::vector<std::array<int, 3>> uiClicks;
    // Left clicks on the lot's panels while it runs: seconds into the run, x and y, in time order.
    std::vector<std::array<double, 3>> timedClicks;
    // Mouse events on the lot while it runs, as the window gets them: seconds into the run, the kind
    // (0 left button down, 1 a move, 2 left button up), x and y, in time order. Kind 3 types the
    // character whose code x gives. 4 and 5 are the right button down and up.
    std::vector<std::array<double, 4>> timedMouse;
    std::optional<std::array<float, 3>> view;  // the picture's camera: yaw, pitch (radians), distance
    // A point of the lot clicked before its picture (x, y) and the menu choice made (-1: left open).
    std::optional<std::array<int, 3>> groundClick;
    // An object's menu choice made for the selected Sim once the lot comes to life: object id and the
    // choice's place in its menu.
    std::optional<std::array<int, 2>> choose;
    double runSeconds = 0;       // the lot plays on this long after the clicks before its picture
    bool unpaused = false;       // the lot starts with time running (the game opens lots paused)
    std::optional<ts2::sim::Speed> speed;  // the lot's game speed once it runs, Normal when not given
    bool noGameTips = false;     // the Game Tips question is answered No (see World::setDeclinesGameTips)
    bool gamepad = false;        // game controllers work (see game_gamepad.cpp)
    bool smoothFollow = false;   // the camera glides after a followed Sim (see Orbit::smoothFollow)
    // Realistic ponds and sea whatever the Graphics options keep (see
    // SceneBuilder::setPoolStylePonds and setPoolStyleSea).
    bool poolStylePonds = false;
    bool poolStyleSea = false;
    bool smoothLotSkirts = false; // lots joined to the ground around them without seams (see SceneBuilder::setSmoothLotSkirts)
    bool softSkinLight = false;   // Sims' skin lit softly (see IRenderer::setSoftSkinLight)
    bool snowShimmer = false;     // glints in the snow (see IRenderer::setSnowShimmer)
    bool colourWheel = false;     // the Design tool's brush opens Create a Recolor
    // The UI drawn this much larger, in percent: one of content::kUiScales. The game has 100 only.
    // A window too small for it gets less, so the whole UI still fits.
    int uiScale = 100;
    bool uiScaleGiven = false;   // --ui-scale was given, so the UI doesn't take the saved size
    bool bumpMapping = true;     // normal maps on everything that has one
    bool wallBumps = true;       // and of floors and walls (High Lighting Quality)
    bool sizeGiven = false;      // --size was given, so the window doesn't take the saved one
    ts2::render::Backend backend = ts2::render::defaultBackend();  // what draws (--renderer)
    bool timings = false;        // write the timing report (diag/timing.hpp) to the log every 10 seconds
    std::string playSound;       // play this track by name at start (--play-sound), for checking audio
    bool noAudio = false;        // --no-audio: no device is opened and nothing is decoded
    bool mute = false;           // --mute: the mixer runs at the options' levels, but silent
    std::optional<std::uint32_t> seed;  // fixes a neighborhood's ground variants, so its pictures repeat
    // Asked once a frame: a warning about the install's files found by a check running beside the
    // game, given once, or nothing yet.
    std::function<std::string()> takeInstallWarning;
    // The save folder's lock, while the game holds it. Without one the game saves nothing.
    const ts2::paths::SaveFolderLock* lock = nullptr;
    bool saveLot = false;        // save the lot once it has run, for checking saves
};

// Shows the game's main menu until it is closed.
int runMenu(const std::filesystem::path& install, const std::filesystem::path& shaders, const MenuOptions& options);
