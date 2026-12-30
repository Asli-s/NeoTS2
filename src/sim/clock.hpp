#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace ts2::sim {

// The simulator globals the engine reads or sets by name.
namespace global {
constexpr std::size_t kHour = 0x00;
constexpr std::size_t kDayOfMonth = 0x01;
constexpr std::size_t kSelectedPerson = 0x03;
constexpr std::size_t kTimeOfDay = 0x04;
constexpr std::size_t kMinute = 0x05;
constexpr std::size_t kSecond = 0x06;
constexpr std::size_t kMonth = 0x07;
constexpr std::size_t kYear = 0x08;
// Named "Unused" in the game's list. Camera Control sets it, and the tick that finds it set is the frame's last,
// so the picture is drawn before the camera moves.
constexpr std::size_t kCameraStarted = 0x0B;
constexpr std::size_t kBudgetLow = 0x0D;   // funds % 10000
constexpr std::size_t kBudgetHigh = 0x0E;  // funds / 10000
constexpr std::size_t kSpeed = 0x10;
constexpr std::size_t kPaused = 0x11;
constexpr std::size_t kHeldSpeed = 0x12;  // the speed to go back to once a playable Sim is awake, -1 for none
// The mode as scripts test it (0 Live or Create a Sim, 1 Build, 2 Buy or the Rewards panel, 3 loading
// or Options) and the game's own number for the screen it shows. The game sets both together (see
// LotSimulation::setMode), and scripts can't write either.
constexpr std::size_t kMode = 0x13;
constexpr std::size_t kScreenMode = 0x37;
constexpr std::size_t kGameEdition = 0x14;  // the installed packs, one bit each (see setGameEdition)
constexpr std::size_t kNoPuppyKittenAging = 0x38;  // 1 when puppies and kittens don't grow older
constexpr std::size_t kBugJarDecay = 0x39;  // 0 when bugs in a jar live forever
constexpr std::size_t kGameEditionHigh = 0x3A;  // the installed packs past the first 16
constexpr std::size_t kLotHasHouse = 0x16;
constexpr std::size_t kLotSize = 0x17;  // the lot's width in tiles
constexpr std::size_t kDayCount = 0x1C;  // days played, its remainder by 7 the day of the week
constexpr std::size_t kDaysPerMonth = 0x1D;
constexpr std::size_t kFreeWill = 0x1E;  // 0 when the player turned Free Will off for the lot
constexpr std::size_t kDayOfWeek = 0x22;  // 0 Monday
constexpr std::size_t kAging = 0x2A;  // 0 when nobody on the lot grows older
constexpr std::size_t kEventCameras = 0x2D;  // the Special Event Cameras option. At 0 no cutscene plays
constexpr std::size_t kLotValueHigh = 0x2E;  // the land's value / 1000, the rest in the next global
constexpr std::size_t kLotValueLow = 0x2F;
constexpr std::size_t kObjectsValueHigh = 0x30;  // the objects' value the same way
constexpr std::size_t kObjectsValueLow = 0x31;
constexpr std::size_t kScriptSwitches = 0x33;  // flag 1 raises the step limit, flag 2 stops the clock (Freeze Time)
constexpr std::size_t kCameraBusy = 0x34;  // the ticks until Camera Control works again, one less each tick
} // namespace global

// Game speeds as the Speed global holds them.
enum class Speed : std::int16_t { Normal = 2, High = 3, Ultra = 4 };

// A held speed changes with it.
void setSpeed(std::span<std::int16_t> globals, std::int16_t speed);

// A held value that is no speed, as in older saves, counts as none.
void checkHeldSpeed(std::span<std::int16_t> globals);

// Each tick moves the clock on two Sim seconds.
constexpr int kSecondsPerTick = 2;

// The Time Of Day global's values.
enum class TimeOfDay : std::int16_t { Day = 0, Evening = 1, Night = 2, Morning = 3 };

// The time of day an hour (0..23) falls in: night before 6, morning from 6, day from 7, evening
// from 18 and night again from 19.
TimeOfDay timeOfDay(int hour);

// Whether a witch has frozen time. Only the clock stands still.
bool timeFrozen(std::span<const std::int16_t> globals);

// Moves the clock in `globals` on one tick, unless time is frozen. The Time Of Day global follows the hour.
// Every month has 30 days. `midnight` is called with the new day set but the month not yet carried over.
void advanceClock(std::span<std::int16_t> globals, const std::function<void()>& midnight = {});

// Sets the clock as Generic Sims Call 0x40 does, from temps 0-5: the hour (0-23), minute (0-59),
// day of the week (0-6, the day count moving on to the next day that falls on it), day of the
// month (from 1, held to 30), month (1-12) and year (from 1). A value out of range leaves its
// global as it was. The days per month become 30, and the Time Of Day follows a new hour.
void setClock(std::span<std::int16_t> globals, int hour, int minute, int dayOfWeek, int dayOfMonth, int month, int year);

// Sets the Time Of Day global from the Hour global (as the game does when a lot loads).
void updateTimeOfDay(std::span<std::int16_t> globals);

// The day of the week, 0 for Monday: the Day Of Week global, which need not match the date's
// (the game shows it). It is the date's when the global is out of range.
int weekday(std::span<const std::int16_t> globals);

// The clock as the live panel shows it: the day's short name from `days` (Monday first), a space
// and the time in the game's language, e.g. "Mon 3:22 pm".
std::string clockText(std::span<const std::int16_t> globals, std::span<const std::string> days);

// Sets the Game Edition global to the low 16 bits of the installed packs (content::installedPacksMask)
// and global 0x3A to the high 16 bits, as the game does each time a lot opens, after the lot's saved
// globals are read. So a value saved with other packs never stays.
void setGameEdition(std::span<std::int16_t> globals, std::uint32_t installedPacks);
// The installed packs those two globals hold.
std::uint32_t gameEdition(std::span<const std::int16_t> globals);

// The funds the Budget globals hold, and setting them, held to what the globals can hold. Below 0 is debt.
std::int32_t funds(std::span<const std::int16_t> globals);
void setFunds(std::span<std::int16_t> globals, std::int64_t funds);

} // namespace ts2::sim
