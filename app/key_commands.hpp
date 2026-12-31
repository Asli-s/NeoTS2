#pragma once

#include <cstdint>

// The commands the game's key tables bind keys to (ui/accelerators.hpp), by the numbers the tables
// give them. The comments are the names the tables give.
namespace app::command {

// The table shared by most game modes.
constexpr std::uint32_t kCancel = 0x8CA297E2;
constexpr std::uint32_t kUndo = 0x0CA297F4, kRedo = 0x6CA297FC;
constexpr std::uint32_t kQuit = 0x4BEB45BB;  // "Quit Game (with save / interactive)"
constexpr std::uint32_t kZoomIn = 0xCCA298C4, kZoomOut = 0x2CA298E9;
constexpr std::uint32_t kStartRotateLeft = 0x0CA29915, kStartRotateRight = 0x4CA2991E;
constexpr std::uint32_t kStopRotateLeft = 0x0CA29916, kStopRotateRight = 0x4CA2991F;
// Held = and -, which zoom until the key comes up.
constexpr std::uint32_t kStartZoomIn = 0x6D41F7AB, kStartZoomOut = 0xAD41F8D8;
constexpr std::uint32_t kStopZoomIn = 0xED409660, kStopZoomOut = 0xED40965A;
constexpr std::uint32_t kHidePanels = 0x6CB3EAEF;  // F10, only on a lot
constexpr std::uint32_t kToggleCheatWindow = 0x6818C3C7;
// The saved camera angles, with the parameter 0 to 5 for the keys 4 to 9. Restore eases there, Snap jumps.
constexpr std::uint32_t kSaveCamera = 0xACA2982A, kRestoreCamera = 0xCCA29895, kSnapToCamera = 0x6DD2FA03;

// Both the neighborhood's table and the lot's.
constexpr std::uint32_t kCycleCameraController = 0x0CA8D3F3;
constexpr std::uint32_t kStoryEditor = 0x2CBFCCEF;
constexpr std::uint32_t kTakeSnapshot = 0xCCBF5043;  // the Camera Snapshot button and C
constexpr std::uint32_t kHandTool = 0x2CEDE590, kEyedropperTool = 0x0CEDE592;

// The neighborhood's table.
constexpr std::uint32_t kHoodTab = 0x6D1ABE6F;  // parameter 1 families, 2 lots and houses, 3 options, 5 decorations
constexpr std::uint32_t kHoodDayNight = 0x0FE3CF23;
constexpr std::uint32_t kNeighborhoodStory = 0xAD0CFDA4;  // the puck's story button and F4

// The lot's table.
constexpr std::uint32_t kSetMode = 0x6CA29ABA;  // parameter 0 Live, 1 Buy, 2 Build, 4 Options
constexpr std::uint32_t kPause = 0x6CA29B13;
constexpr std::uint32_t kSpeed = 0x6CA29B2D;      // parameter 0 Medium, 1 Fast, 2 Ultra
constexpr std::uint32_t kBusinessTab = 0x3099B5F2;  // parameter 1 information, 2 cash flow, 3 employees, 4 customers
constexpr std::uint32_t kCollapseBusiness = 0x3099B7DB;
constexpr std::uint32_t kForSaleTool = 0x109A8D0E;
constexpr std::uint32_t kNextSim = 0x4CA29B60, kCenterOnSim = 0xACECA4EE;
constexpr std::uint32_t kNextFloor = 0x6CA29B91;  // parameter +1 up, -1 down
constexpr std::uint32_t kNextWallMode = 0x4CB22952;  // parameter +1 Home, -1 End
constexpr std::uint32_t kDesignTool = 0xCCEDE8DA, kSledgehammer = 0x91A3ECC5;
constexpr std::uint32_t kLotDayNight = 0x2CEE011E;
constexpr std::uint32_t kTopDownView = 0x2CEE0269, kCeilingView = 0x2CEE0270;
constexpr std::uint32_t kInsertInInventory = 0x918C559D;
constexpr std::uint32_t kDeleteObject = 0xECB3FB43;
constexpr std::uint32_t kQuarterTileToggle = 0xB1265EF3;
constexpr std::uint32_t kDecreaseOctagon = 0x51462721, kIncreaseOctagon = 0x9146274C;
constexpr std::uint32_t kOctagonRoom = 0x314798AC, kDiagonalRoom = 0x714798EE;  // Ctrl+E and Ctrl+D
constexpr std::uint32_t kCatalogPage = 0x8CA29B6B;  // parameter +1 next ("]"), -1 previous ("[")
constexpr std::uint32_t kXRayCursor = 0xD25C46DD;  // U
constexpr std::uint32_t kNextSlot = 0x7075D7EB;  // "M" tries the next container slot for a held object

// The object tools' table: "," turns a held object clockwise (+1) and "." counterclockwise (-1).
constexpr std::uint32_t kRotateObject = 0xACB3A629, kRotateObjectStop = 0x2FE3C0CE;
// "[" and "]".
constexpr std::uint32_t kRaiseObject = 0x751487E9, kLowerObject = 0x751487F5;

}  // namespace app::command
