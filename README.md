# I Wanna Be The Guy: Remastered v1.5.3 — Native PSP Port

An unofficial native C++14 PlayStation Portable (`pspsdk` / `pspgu` / `pspaudio`) port of **I Wanna Be The Guy: Remastered v1.5.3**, targeting PSP-1000/2000/3000 hardware and **PPSSPP**, plus a Windows PSP-accurate preview build (`480×272 @ 50 FPS`).

## Download & Play (Prebuilt `EBOOT.PBP`)

Grab the latest ready-to-play **`IWBTGR-PSP.zip`** from the **[Releases](https://github.com/melowmolly2/iwbtgr-psp/releases)** page:

1. Extract **`IWBTGR-PSP.zip`** so `EBOOT.PBP`, `assets/`, and `data/` sit together inside `IWBTGR/`.
2. **PPSSPP**: Open `IWBTGR/EBOOT.PBP` directly (or drop the `IWBTGR/` folder into `memstick/PSP/GAME/`).
3. **Real PSP (CFW)**: Copy `IWBTGR/` to `ms0:/PSP/GAME/IWBTGR/` and launch from **Game → Memory Stick**.

## Features

- **All 22 Main Rooms & Ending Sequence**: `rGuy1` through `rGuyBoss`, plus `rBossRush`, `rEnding`, and `rCredits` compiled from the GM8.2 source (`222` sprites, `656` frames, 1-bit pixel-perfect collision masks).
- **PSP-1000 Friendly Memory**: Lazy per-room texture streaming frees unused textures before loading new ones, keeping peak texture RAM at **11.49 MB** across all 22 rooms (well under the 16 MB PSP-1000 budget).
- **Faithful 50 FPS Kid Physics & Saves**: Exact jump (`-8.5`), variable jump release (`×0.45`), double-jump (`-7.0`), wall-sliding/wall-jumping, 4-bullet shooting, pixel-perfect spike/cherry hitboxes, blood/gibs, and `save.dat` persistence (room + boss orbs).
- **All 8 Playable Bosses** (plus Boss Rush shortcut in the Title & Pause menus):
  - **Mike Tyson** (`rGuy1`), **Dracula** (`rDraculaBoss`), **Mecha Birdo** (`rMechaBirdoBoss`), **Bowser / Clown Car** (`rBowserBoss`), **Kraidgief** (`rKraidgiefBoss`), **Mother Brain** (`rMetroid`), **Mecha Dragon** (`rGuyRoad`), and **The Guy** (`rGuyBoss`).
- **Threaded PSP Audio Mixer**: Streams looping `.ogg` background music via `libvorbisfile` and mixes up to 8 simultaneous 44.1 kHz `.wav` SFX voices via `pspaudio`.
- **PSP GU Renderer**: 333 MHz clock, double-buffered `512×272` RGBA8888 eDRAM framebuffers, 64px-sliced `GU_SPRITES`, and live **Letterbox (`358×272`) ↔ Stretch (`480×272`)** toggle.

## Controls

| Action | PSP | Windows Preview |
| :--- | :--- | :--- |
| Move | D-Pad / Analog Stick | Arrow Keys |
| Jump / Confirm | `×` (Cross) | `Z` or `Shift` |
| Shoot | `□` (Square) | `X` |
| Retry from Save | `△` (Triangle) or `L` | `R` |
| Skip Boss Intro | `○` (Circle) | `S` |
| Pause / Menu | `START` | `Esc` or `Enter` |
| Toggle Aspect (358×272 / 480×272) | `SELECT` | `F2` |
| Toggle Debug HUD | `R` | `F3` |

## Building from Source

### GitHub Actions (No Local Toolchain Needed)
Pushing to `main` or a `v*` tag automatically builds `EBOOT.PBP` inside `pspdev/pspdev:latest` via `.github/workflows/build-psp.yml` and publishes `IWBTGR-PSP.zip` to Releases.

### Local PSP Build (Docker or WSL2)
```bash
# Docker
docker run --rm -v "$(pwd)":/src -w /src pspdev/pspdev:latest bash -c "./build_psp.sh"

# WSL2 / Linux with PSPDEV installed
chmod +x build_psp.sh && ./build_psp.sh
```

### Local Windows Preview & Headless Tests (MinGW `g++`)
```bat
build_win32.bat
iwbtgr_psp_preview.exe
iwbtgr_psp_preview.exe --headless-test
```

## Credits & Disclaimer

This is an unofficial, non-commercial fan port to the PlayStation Portable. All original game design, artwork, audio, and level content belong to their respective creators:

- **I Wanna Be The Guy** — created by **Kayin (Michael O'Reilly)**.
- **I Wanna Be The Guy: Remastered v1.5.3** — created by **Cherry Treehouse** ([Discord](https://discord.gg/CQjEKR6ExN)).
- **Remaster Base & Tooling** — built on the **Yuuutu Engine** in GameMaker 8.2 and `gm8x_fix` by **skyfloogle** ([github.com/skyfloogle/gm8x_fix](https://github.com/skyfloogle/gm8x_fix)).
- **PSP Toolchain & Libraries** — built with **pspdev / pspsdk** and **Xiph.Org libogg / libvorbis**.
