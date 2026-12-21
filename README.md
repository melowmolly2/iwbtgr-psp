# IWBTGR 1.5.3 Native C++ PSP Port — Milestone 5 (All 22 Rooms + All 8 Bosses + PSP-1000 Streaming)

A native C++14 port of **I Wanna Be The Guy: Remastered v1.5.3** targeting the Sony PlayStation Portable (`pspsdk` / `pspgu`), with a built-in Windows PSP-accurate preview build (`480×272 @ 50 FPS`) so you can play and test immediately without installing `pspdev` first.

---

## What's Working in Milestone 5
- **Full-Game Asset & Level Compiler (`tools/convert_assets.py`)**
  - Converts **221 sprites** (654 frames, 193.7 KB 1-bit pixel-perfect collision masks), backgrounds, and **all 22 playable/ending rooms** (`rGuy1` → `rGuyBoss`, plus `rBossRush`, `rEnding`, `rCredits`) into PSP GU–compliant binary assets.
  - **Lazy Per-Room Texture Streaming**: Only textures used by the active room + core Kid/FX/boss sprites are resident in RAM at any time (old textures are freed before new ones load), cutting peak texture RAM across all 19 rooms from 16.20 MB down to **10.11 MB** (4.70–8.22 MB in most rooms — fully **PSP-1000 32 MB RAM** friendly!).
- **Core C++14 Engine (`src/core/`)**
  - Faithful 50 FPS Kid movement, jump (`-8.5`), variable jump release (`×0.45`), double-jump (`-7.0`), wall-sliding/wall-jumping (`WalljumpL`/`R` & `WeirdYellowWallL`/`R`), shooting (4 active bullets), pixel-perfect spike/cherry hitboxes, `bloodEmitter` + gibs + `gameOver` overlay, `cameraHard` screen transitions, and `save.dat` v3 persistence (`room_id` + `boss_orbs` bitmask).
  - Working cross-room, intra-room, offset (`warpXhoff`/`warpYvoff`), and orb-gated `BossTeleporter` warps across all 19 rooms.
  - **All 8 playable boss fights** with HP bars, bullet damage, phase transitions, orb unlocks, and exit warps:
    - **Mike Tyson** (`rGuy1`, 3 phases, uppercut/floor-smash/fireball volley, `ORB_TYSON`)
    - **Dracula** (`rDraculaBoss`, 39 HP, 7-column teleport, apple volley, fireball rain, aimed fan, `ORB_DRACULA`)
    - **Mecha Birdo** (`rMechaBirdoBoss`, 3 phases / 15 HP, vertical oscillation, projectile/laser/aimed fan, `ORB_BIRDO`)
    - **Bowser / Clown Car** (`rBowserBoss`, 2 phases / 24 HP, horizontal sweep, fireballs + 3-way spread, `ORB_BOWSER`)
    - **Kraidgief** (`rKraidgiefBoss`, 25 HP, dynamic pit-rise intro, arena floor patrol, debris volleys, `ORB_KRAIDGIEF`)
    - **Mother Brain** (`rMetroid`, 35 HP, aimed Rinkas/fireballs + phase-2 3-way spread, `ORB_MOTHER`)
    - **Mecha Dragon** (`rGuyRoad`, 28 HP, swoop-in intro, sine-wave hover patrol, 3-way `sprDragonFire` volleys, `ORB_DRAGON`)
    - **The Guy** (`rGuyBoss`, Phase 1 `GuyFirst` 18 HP → floor drop → Phase 2 `GuyHead` 24 HP, `ORB_GUY` → `rEnding`)
  - All 5 overworld skyboxes (`GuySkybox`, `KraidSkybox`, `GraveyardSkybox`, `FactorySkybox`, `CastlevaniaSkybox`) and stage gimmicks (`FirstRoomSpike`/`Barrier`/`SpikeWall`, `FallingSpike`/`10frame`/`10frameUp`, `CycleSpikeUp`/`Down`, `GuyPlatform`, `KumoPlatform`, `movingPlatform`, `RealYoku`/`Controller`, `SnifitCannon` + enemy bullets, `blockTrapDestructible` tile removal, `deliciousFruit`, `objWater2`).
  - Live **Letterbox (`358×272`) ↔ Stretch (`480×272`)** display toggle and **Boss Rush** shortcut on the Title and Pause menus.
  - **Audio Backend (`pspaudio` / Win32 `winmm`)**: Ready-to-use SFX (`jump`, `djump`, `shoot`, `death`, `save`, `tysonhitted`) and per-room BGM hooks; silently no-ops when `data/` is absent and plays automatically when `data/sounds/*.wav` and `data/music/*.wav/.mp3/.ogg` are placed next to the executable.
- **Native PSP GU Backend (`src/platform/psp_platform.cpp`)**
  - 333 MHz clock, double-buffered `512×272` RGBA8888 eDRAM framebuffers, `GU_PSM_T8` CLUT & `GU_PSM_8888` texture binding, `GU_SPRITES` 2D fast path, analog stick + D-pad input, HOME button exit callback.
- **Win32 PSP Preview (`iwbtgr_psp_preview.exe`)**
  - Renders the exact `480×272` PSP framebuffer scaled 2× (`960×544`) with identical viewport/letterbox math.
  - Includes `--headless-test` automated verification.

---

## Controls

| Action | PSP | Windows Preview |
| :--- | :--- | :--- |
| Move | D-Pad / Analog Stick | Arrow Keys |
| Jump / Confirm | `X` (Cross) | `Z` or `Shift` |
| Shoot | `□` (Square) | `X` |
| Retry from Save | `△` (Triangle) or `L` | `R` |
| Pause / Menu | `START` | `Esc` or `Enter` |
| Toggle Aspect (358×272 / 480×272) | `SELECT` | `F2` |
| Toggle Debug HUD | `R` | `F3` |

---

## Playing the Windows Preview Right Now
```bat
cd iwbtgr-psp
build_win32.bat
iwbtgr_psp_preview.exe
```
Run automated checks:
```bat
iwbtgr_psp_preview.exe --headless-test
```

---

## Compiling the Real PSP `EBOOT.PBP` (for PPSSPP or PSP Hardware)
`pspdev` does not ship native Windows binaries; build inside **WSL (Ubuntu)** or **Docker**:

### Option A: WSL (Ubuntu)
1. In an Administrator PowerShell:
   ```powershell
   wsl --install
   ```
   Reboot if prompted and open Ubuntu.
2. Install `pspdev` inside Ubuntu:
   ```bash
   sudo apt-get update && sudo apt-get install -y build-essential cmake pkgconf libreadline8 libusb-0.1 libgpgme11 libarchive-tools fakeroot wget python3 python3-pil
   wget https://github.com/pspdev/pspdev/releases/latest/download/pspdev-ubuntu-latest-x86_64.tar.gz
   tar -xzf pspdev-ubuntu-latest-x86_64.tar.gz -C "$HOME"
   export PSPDEV="$HOME/pspdev"
   export PATH="$PATH:$PSPDEV/bin"
   ```
3. Build `EBOOT.PBP`:
   ```bash
   cd "/mnt/d/Download/Compressed/IWBTGR Source 1.5.3 (1)/iwbtgr-psp"
   chmod +x build_psp.sh
   ./build_psp.sh
   ```
4. Copy `dist-psp/IWBTGR/` to your PSP at `ms0:/PSP/GAME/IWBTGR/` (or open `dist-psp/IWBTGR/EBOOT.PBP` in **PPSSPP**).

### Option B: Docker
```bash
docker run --rm -v "$(pwd)":/src -w /src pspdev/pspdev:latest bash -c "./build_psp.sh"
```

---

## Milestone Roadmap
- **Milestone 1 (Done):** Asset/room compiler, core engine, Kid physics, pixel masks, `rGuy1` (24 screens), triggers, saves, Win32 preview, native PSP GU backend.
- **Milestone 2 (Next):** Remaining overworld rooms (`rMegaman`, `rZelda`, `rKraidgiefLair`, `rGraveyard`, `rMetroid`, `rFactoryOutskirts`, `rCastlevania`), audio layer once `data/` `.wav`/`.ogg` files are supplied.
- **Milestone 3:** Boss fights (`Tyson`, `Bowser`, `Kraidgief`, `Dracula`, `MechaBirdo`, `Mother`, `The Guy`), extra modes, credits, and real-hardware PSP-1000/2000/3000 verification.
