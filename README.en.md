# Pi Java emulator

<img src="assets/icon.png" width="128" alt="Pi Java emulator icon">

Pi Java is a J2ME / MIDP emulator for Nintendo Switch homebrew. It runs Java mobile game JARs with instant snapshots, per-game controls and display settings, and selected M3G, MascotCapsule Micro3D, and vendor APIs.

**R53-fit12** (`0.2.130-R53-f3d-V8-menu-r4-fit12`) restores the pause state of a saved game and prevents a held key or a button combination from resuming it unintentionally. [Release checks](docs/STATUS.md)

[Download R53-fit12](https://github.com/incuryou/PiJava/releases/tag/v0.2.130-R53-fit12) · [中文](README.md) · [Usage](docs/USAGE.md) · [Build](docs/BUILDING.md) · [Project status](docs/STATUS.md)

## Download and play

The release includes a standalone homebrew NSP and the corresponding public source ZIP. No external NRO is required. **Back up your old package, game JARs and the entire `/switch/j2me/` directory first.** Earlier builds use the same title ID, `05004A324D450000`. Installing this build can replace an older one. Fit10 cannot load a snapshot with the new pause record. For rollback, use a pre-upgrade backup.

1. Put game JARs you may use in `switch/j2me/games/` on the SD card.
2. Press **A** to start a game, **X** to resume its snapshot, **Y** to switch between favorites and all games, **−** to toggle a favorite, and **+** for more options.
3. In a game, press **L3** for the menu and use **L / R** to switch between save and exit, per-game settings, controls, and the integer editor.
4. Instant snapshots are stored in `switch/j2me/state/`. Resume with the JAR that matches the snapshot. Chapter import copies in-game RMS data. After importing, start the target game with **A**. [Usage details in Chinese](docs/USAGE.md)

## Resuming a snapshot

- Use **X** in the game list or load from **L3 → Save and Exit**. A game that paused itself stays paused until it requests a resume.
- If the menu offers **X** to release a host pause, lift your fingers from the screen and release all buttons, including L3. Then press **X** by itself. Holding X while releasing another button does not count.
- The host tests use a synthetic MIDlet. They do not verify installation, controller behavior or frame rates on a physical Switch. [Build and verification](docs/BUILDING.md) · [Previous R53-fix notes](docs/R53-fix.md)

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
