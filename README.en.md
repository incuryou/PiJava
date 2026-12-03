# Pi Java emulator

<img src="assets/icon.png" width="128" alt="Pi Java emulator icon">

Pi Java is a J2ME / MIDP emulator for Nintendo Switch homebrew. It runs Java mobile game JARs with instant snapshots, per-game controls and display settings, and selected M3G, MascotCapsule Micro3D, and vendor APIs.

The main branch contains **0.2.130-R53-f3d-V8-input**. The 30 and 60 FPS modes include long-press and double-tap timing corrections. [Input timing notes in Chinese](docs/V8-INPUT-WINDOWS-CN.md)

[Latest release](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fix) · [中文](README.md) · [Usage](docs/USAGE.md) · [Build](docs/BUILDING.md) · [Project status](docs/STATUS.md)

## Download and play

**0.2.130-R53-fix** provides a Switch GPU NRO, a standalone NSP, and a public source archive. Open the NRO from the Homebrew Menu, or launch the installed NSP. The NSP keeps title ID `05004A324D450000`. [Download R53-fix](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fix)

1. Put game JARs you may use in `switch/j2me/games/` on the SD card.
2. Press **A** to start a game, **X** to resume its snapshot, **Y** to switch between favorites and all games, **−** to toggle a favorite, and **+** for more options.
3. In a game, press **L3** for the menu and use **L / R** to switch between save and exit, per-game settings, controls, and the integer editor.
4. Instant snapshots are stored in `switch/j2me/state/`. Resume with the JAR that matches the snapshot. Chapter import copies in-game RMS data. After importing, start the target game with **A**. [Usage details in Chinese](docs/USAGE.md)

## R53-fix

- The build derives the API fingerprint and M3G class hashes from the same Java compiler output. `--frozen-java` verifies and reuses the bundled classes.
- The restore path accepts compatible older snapshots and checks saved execution frames before applying state.
- Four older game snapshots restored and resumed drawing in the Windows host VM. A Fit22 fixture also passed restore, resave, and restore again. The Switch NRO and NSP passed build and package-content checks. Physical Switch testing remains pending. [Release and validation notes in Chinese](docs/R53-fix.md)

## Features

- Favorites, search, aliases, sorting, and play history. An alias changes the display name while saves continue to use the JAR identity.
- Per-game display masks, filters, rotation, speed targets, frame-rate display, and control mapping.
- Five deko3d display filters with CPU fallback. The dedicated M3G GPU path depends on the configuration and game.
- Canvas and GameCanvas, 2D graphics and text, selected 3D APIs, MIDI and WAV, and FFmpeg-based compressed audio.
- Native, 30, and 60 speed settings. Actual frame rates depend on the game and scene. [Architecture and roadmap](docs/ROADMAP.md)

## Build from source

```sh
DEVKITPRO=/opt/devkitpro python3 -B tools/build.py --switch --frozen-java
```

The GPU build uses devkitA64, libnx, Switch portlibs and tools, deko3d, and UAM. For a Java rebuild, supply JDK 17 and omit `--frozen-java`. [Build and package verification](docs/BUILDING.md)

## Previews and earlier releases

| Fit41 launcher | Fit41 more options |
|---|---|
| ![Fit41 host launcher preview](docs/screenshots/fit41/main-menu.png) | ![Fit41 host more options preview](docs/screenshots/fit41/more-settings.png) |

The images are Fit41 host UI previews. [Fit30 replay and video image provenance](docs/screenshots/fit30/README.md)

[R51](docs/R51.md) · [Fit41-menu7](docs/FIT41.md) · [Fit30](docs/FIT30.md) · [KeyUI6 / GPUF5 / Save1](https://github.com/incuryou/PiJava/releases/tag/v0.2.114-keyui6-gpuf5-save1) · [All releases](https://github.com/incuryou/PiJava/releases)

Project-owned code is GPL-3.0-or-later. Third-party code, fonts, and artwork retain their original terms. [License](LICENSE) · [Third-party notices](THIRD_PARTY.md) · [Dependency sources](docs/DEPENDENCY-SOURCES.md) · [Contributing](CONTRIBUTING.md)
