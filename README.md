<h1><img src="app/icon/neots2.svg" alt="" height="28"> NeoTS2</h1>

**A new, open-source, 64-bit engine for The Sims 2.**

[![Download NeoTS2](https://img.shields.io/github/v/release/Asli-s/NeoTS2?include_prereleases&label=Download&color=brightgreen&style=for-the-badge)](https://github.com/Asli-s/NeoTS2/releases)

NeoTS2 is a reimplementation of the Sims 2 engine. It loads the game data from your existing
installation and runs it on new code.

> **You need your own copy of The Sims 2** (Ultimate Collection, Legacy Collection, Super Collection
> for Mac, or the base game with its packs). NeoTS2 does not include any game files.

## Goals

- Run natively as a 64-bit application on Direct3D 12, Metal or Vulkan
- Improve performance and eliminate crashes
- Match the original game's look and behavior by default
- Offer improvements as optional settings
- Make deeper modding possible through open code

## Status

NeoTS2 is in early development. You can already play it, but expect bugs and missing features.

What works:

- **Neighborhoods:** terrain, water, lighting, roads with cars and story albums
- **Lots:** houses and objects by day and night, with snow and changing seasons
- **Live mode:** needs, wants, the game's panels and cutscenes
- **Buy and Build mode:** most of the tools
- **Create a Sim:** new Sims and families
- **Custom content** from the Downloads folder
- **Saving** lots and neighborhoods. Back up your saves first.

What is missing or unfinished:

- Some of what Sims do is wrong or missing
- Expansion packs are still rough

| Main menu | Neighborhood |
| :---: | :---: |
| ![The main menu](assets/screenshots/main-menu.webp) | ![Veronaville with its families bin](assets/screenshots/neighborhood.webp) |
| **Lot** | **Sims** |
| ![A lot at night with its live panel](assets/screenshots/lot.webp) | ![The Smiths at home](assets/screenshots/sims.webp) |

## Getting started

1. Back up your save folder in Documents\EA Games, or create a new one from the launcher.
2. Download the latest release from the [Releases page](https://github.com/Asli-s/NeoTS2/releases):
   - **Windows:** extract the zip and run `neots2-launcher.exe`.
   - **Mac with Apple Silicon (M1 or newer):** get the `macos-arm64` zip.
   - **Mac with Intel:** get the `macos-x86_64` zip.
   - **Linux (x86_64):** extract the archive and run `./neots2-launcher`. A Vulkan driver is required.

   Both Mac versions need macOS 13.3 or newer. Move `NeoTS2.app` to Applications and open it from there.
3. Select your game installation and save folder, then click **Play**.

The macOS and Linux builds have had little testing, the Intel Mac one least of all. Bug reports are
welcome.

NeoTS2 is not code-signed yet. On Windows, click **More info** and then **Run anyway**. On macOS,
Control-click the app and choose **Open**. On macOS 15 and newer, open it once, then click
**Open Anyway** in System Settings > Privacy & Security.

The launcher does not change save folders that already contain files. It only sets up new or
empty folders, and asks before adding the default neighborhoods. Saving in the game writes to the
save folder you chose.

## Crash and problem reports

Nothing is sent unless you choose to.

- **After a crash or freeze:** click **Send a report**.
- **For anything else:** click **Report a problem** in the launcher.

Reports include the game's log, a crash dump if there is one, and the screenshots and text files you
add. These can contain file and folder names. Your user name is hidden in them, but not in
screenshots. Reports go to [BugSplat](https://www.bugsplat.com), are
deleted after a month and are only used to fix problems. An email or name is optional, and only used
to reply.

## Building

On Windows with Visual Studio 2022:

```
cmake -S . -B build -A x64 -DSDL3_DIR=<SDL3>/cmake -Dfreetype_DIR=<FreeType>/lib/cmake/freetype
cmake --build build --config Release
```

See [BUILDING.md](BUILDING.md) for requirements, macOS, Linux and the OpenGL 2 renderer.

## How NeoTS2 is made

Much of the code is written together with AI, and I direct the work. File formats and behavior come 
from studying the game itself, but only tested cases are verified. If you use NeoTS2 as a reference 
for the game's file formats, verify anything important against the game.

## Credits

- [SimPE](https://sourceforge.net/projects/simpe/) was used as a reference. None of its code is used.
- The AI has likely learned from public community work such as
  [OpenTS2](https://github.com/LazyDuchess/OpenTS2). None of OpenTS2's code is used.
- [LazyDuchess](https://github.com/LazyDuchess): the idea for Smooth Camera Turn, from the camera in
  [TS2 Extender](https://github.com/LazyDuchess/TS2-Extender)
- [kouta-kun](https://github.com/kouta-kun): Linux build, Vulkan support, OpenGL 2 renderer and Mac
  OS X PowerPC port
- [VHSMODDING](https://github.com/VHSMODDING): native macOS build for Apple Silicon
- [alexjyong](https://github.com/alexjyong): sound playback, Sim voices and the Audio Options panel
- [Renkoto](https://github.com/Renkoto): FreeBSD support and release build
- Libraries: [SDL 3](https://www.libsdl.org/), [FreeType](https://freetype.org/),
  [stb_image and stb_dxt](https://github.com/nothings/stb), [Lua](https://www.lua.org/) 5.0.3,
  [Speex](https://www.speex.org/), [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and the
  [Noto Sans](https://fonts.google.com/noto/specimen/Noto+Sans) font (SIL Open Font License 1.1)
- App and launcher icons drawn by me

## Contributing

Please read [CONTRIBUTING.md](CONTRIBUTING.md) first. Do not submit game files, anything exported
from them, or code you don't have the right to share.

## License

NeoTS2 is licensed under [MIT with the Commons Clause](LICENSE). You can use, modify and share it,
and build mods, tools and other projects on it. You may sell what you make for NeoTS2, but not
NeoTS2 itself or a product that is essentially NeoTS2.

NeoTS2 is an independent fan project and is not affiliated with or endorsed by Electronic Arts or
Maxis. The Sims and the plumbob are trademarks of Electronic Arts Inc. Portions of this software are
copyright © 2024 The FreeType Project (www.freetype.org). All rights reserved.
