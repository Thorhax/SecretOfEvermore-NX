# Secret of Evermore Recomp

A native desktop and Nintendo Switch recompilation of **Secret of Evermore** (USA), built on
[snesrecomp](https://github.com/RetroPortingToolKit/snesrecomp).

> **You must legally own a copy of the game.** No ROM data or personal saves are distributed with
> this project, in the repository, or in any release package. The recompiled C is generated locally
> from your own legally dumped ROM and is never committed.

## Status (`v1.0.0`)

**Hardware-verified desktop & Nintendo Switch port** — locked `60.0 fps` on **stock un-overclocked `1020 MHz` Nintendo Switch clocks** (`dropped=0`, `audio_wait=0.00 ms`, `6.0+ ms/frame` VSync headroom), native `1920×1080` docked / `1280×720` handheld dynamic switching, full `16:9` widescreen with full-margin sprite extension and corner-anchored HUD, HOME/Sleep audio & SRAM safety, unified Quick Menu overlay, and bit-exact AOT vs. Pure LLE verification (`0` byte diff across VRAM, OAM, CGRAM, WRAM, and framebuffer) across all four eras (Prehistoria, Antiqua, Gothica, and Omnitopia).

### Features
- **AOT 65816 Recompilation & Stock-Clock Switch Optimizations**:
  - 669 ahead-of-time recompiled routines across 8 banks (`recomp/tier2_coverage.json`) with exact 65816 hardware semantics (`x_flag=1` X/Y high-byte zeroing on `SEP`/`PLP`/`RTI`, hardware `I=1`/`D=0`/`PB=0` interrupt entry).
  - O(1) 256-entry HiROM bank pointer table, O(1) epoch-based interpreter ring invalidation, batched APU synchronization, 2 KB bitplane expand LUT + pre-multiplied `cgramRgb[256]`, tiled 8-pixel Mode 1 & Mode 4 PPU fast paths, and `-O3 -flto` on Switch hot paths.
- **16:9 Widescreen (`384×224`) + Full-Margin Sprites + Corner-Anchored HUD**:
  - Expands scrolling Mode 1 gameplay maps to `16:9` with off-screen BG1/BG2 tile pre-streaming (`$7F:0000`) clamped to each room's authored bounds (`$7E:08F2`/`$7E:08F6`).
  - Non-invasive `$80:9040` pre/post OAM hooks extend Boy, Dog, enemies, NPCs, spells, and projectiles across the full `[-64..+319]` 16:9 span without 4:3 edge pop-out.
  - Corner-anchored Boy/Dog HUD portraits & gauges that automatically re-center for dialog boxes, ring menus, Mode 4 menus, and Mode 7 screens.
- **Full Mode 4 PPU Support**: Optimized tiled Mode 4 renderer so File Select, Naming, Alchemy Setup, and in-game Stats screens render cleanly at full speed with widescreen enabled.
- **Nintendo Switch Native Polish (`SecretOfEvermore.nro`)**:
  - **Dynamic Native Resolution**: Renders at native `1920×1080` docked and `1280×720` handheld with automatic live dock/undock resizing via `AppletHookType_OnOperationMode`.
  - **HOME / Sleep / Exit Safety**: Uses `AppletFocusHandlingMode_NoSuspend` + `appletHook` (`OnFocusState`, `OnResume`, `OnOperationMode`, `OnExitRequest`) to immediately pause audio, atomically flush battery SRAM (`save.srm`), idle cleanly in the background, and reset audio/pacing clocks on wake with zero stutter or audio glitches.
  - **Built-In Launcher & UX**: Custom Thraxx `256×256` NRO icon, custom launcher boxart, SD card ROM browser, single-`A` instant `PLAY`/`RESUME`, enlarged audio cushion, and full Joy-Con / Pro Controller support.
- **In-Game Quick Menu Overlay (Switch + Desktop Parity)**: Native-resolution Dear ImGui overlay (`SDL_Renderer` on Switch SDL2 & desktop SDL3; OpenGL 3.3 on desktop) with zero per-frame overhead when closed:
  - **Save States (Slots 1–10)** with live screenshot preview thumbnails (captured on save) and timestamps, plus **Rewind Filmstrip**
  - **Display Options**: 16:9 Widescreen, Tile Pre-Streaming, Corner-Anchored HUD, Aspect Ratio (`4:3` / `8:7` / `1:1` / `Stretch`), **Integer Scaling**, **Scanlines** (`Off` / `Light` / `Medium` / `Strong`), Image Filtering (`Sharp` / `Smooth`), and **Show FPS**
  - **Controls & Speed**: **Fast-Forward** toggle & hold (`ZR` / `Tab`, `2x` / `3x` / `Max`) with status badge, plus **Boy/Dog Swap Shortcut** (`ZL` / `L3` / `R3` mirroring SNES `Select` without triggering menu chords)
  - **Cheats & Quality of Life** (all off by default, live WRAM toggles):
    - **Infinite Stamina (Attack & Sprint)** (Boy & Dog gauges stay at 100%)
    - **Full Health (God Mode)** (continuously refills Boy & Dog HP to current max)
    - **Fast Alchemy Leveling** (levels equipped formulas rapidly on cast)
    - **99 Alchemy Ingredients** (maintains 99 of all 22 ingredients)
    - **All Weapons & Spells** (unlocks all 14 weapons and all 35 Alchemy formulas)
    - **Infinite Currency** (999,999 Talons, Jewels, Gold Coins, and Credits)
    - **Quick Level Up** (keeps Boy & Dog 1 XP below next level)
  - **Reset Game** and **Return to Launcher** (`QUIT GAME` + `▶ RESUME` mid-session)

### Controls & Shortcuts

| Action | Nintendo Switch | Desktop (Keyboard / Pad) |
| --- | --- | --- |
| **Quick Menu** | `Minus + Plus` | `F7` or `Select + Start` |
| **Save States (Direct)** | `Minus + R` | `Select + R` |
| **Fast-Forward (Hold)** | `ZR` (configurable in Controls & Speed) | `Tab` or `ZR / R2` |
| **Boy / Dog Swap** | `Minus` or `ZL` (configurable: `Off`/`ZL`/`L3`/`R3`) | `Right Shift` / `Select` |
| **Rewind Filmstrip** | Quick Menu → Rewind (`Select + R3`) | `F8` or `Select + R3` |

## ROM Identity

| | |
|---|---|
| File | `Secret of Evermore (U) [!].smc` |
| Publisher | Square Soft |
| Developer | Square USA |
| Year | 1995 |
| Mapping | HiROM |
| Region | USA (North America) |
| Coprocessor | None |
| CRC32 | `a5c0045e` |
| SHA-256 | `17c864a76d498feb6479eee8e7d6807b951c66225033228622bb66754baab1db` |

Both `tools/regen.sh` and the runtime launcher verify the ROM against these digests before executing.

## Desktop Build

```sh
git submodule update --init --recursive
bash tools/regen.sh --rom "/path/to/Secret of Evermore (U) [!].smc"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Run:
```sh
./build/SecretOfEvermoreSNESRecomp
# or pass the ROM directly:
./build/SecretOfEvermoreSNESRecomp "/path/to/Secret of Evermore (U) [!].smc"
```

## Nintendo Switch Build & Packaging

Requires devkitPro (`devkitA64` / `libnx`, either installed natively or via the `devkitpro/devkita64` Docker image).

```sh
# 1. Generate AOT C sources from your ROM (if not already done):
bash tools/regen.sh --rom "/path/to/Secret of Evermore (U) [!].smc"

# 2. Build build-switch/SecretOfEvermore.nro (with -O3 and LTO on hot files):
bash switch/build.sh

# 3. Package ROM-free release zip at dist/SecretOfEvermore-NX.zip:
bash switch/package.sh
```

Copy the extracted `switch/SecretOfEvermore/` folder to your Switch SD card and place your own verified `Secret of Evermore (U) [!].smc` inside `sdmc:/switch/SecretOfEvermore/`.

## Layout

| Path | What lives there |
|---|---|
| `recomp/` | Analysis config (`bank*.cfg`, `symbols.toml`, `tier2_coverage.json`, generated `funcs.h`) |
| `rom_identity.txt` | ROM digests checked by the build and `tools/regen.sh` |
| `src/` | Game-specific runtime glue, widescreen (`soe_widescreen.c`), Quick Menu (`soe_quick_menu.cpp`), cheats (`soe_cheats.c`), and mod plugin registration |
| `src/gen/` | Generated AOT C code (never committed — regenerate locally with `tools/regen.sh`) |
| `mods/preloaded/` | Preloaded enhancements & cheats manifest and default feature state |
| `switch/` | Switch CMake toolchain/rules (`switch.cmake`), build/package scripts, custom `icon.jpg`, and submodule patches |
| `snesrecomp/` | Framework submodule |
| `recomp-ui/` | Launcher UI submodule |

## License

This project's own source is under the license in `LICENSE`. The framework carries its own terms —
see `snesrecomp/LICENSE` and `snesrecomp/THIRD_PARTY_ATTRIBUTION.md`. Neither covers the game
data, which is not distributed here.
