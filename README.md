# Secret of Evermore Recomp (`SecretOfEvermore-NX`)

[![Support on Ko-fi](https://img.shields.io/badge/Support%20on-Ko--fi-FF5E5B?logo=ko-fi&logoColor=white&style=for-the-badge)](https://ko-fi.com/thorhax)

If you enjoy this port and want to support future Nintendo Switch & retro recompilation work, consider buying me a coffee at **[ko-fi.com/thorhax](https://ko-fi.com/thorhax)**!

A native desktop and Nintendo Switch recompilation of **Secret of Evermore** (USA), built on
[snesrecomp](https://github.com/RetroPortingToolKit/snesrecomp).

> **You must legally own a copy of the game.** No ROM data or personal saves are distributed with
> this project, in the repository, or in any release package. The recompiled C is generated locally
> from your own legally dumped ROM and is never committed.

## Status (`v1.1.2`)

**Hardware-verified desktop & Nintendo Switch port** — locked `60.0 fps` on **stock un-overclocked `1020 MHz` Nintendo Switch clocks**, native `1920×1080` docked / `1280×720` handheld dynamic switching with independent display profiles, full `16:9` widescreen across scrolling Mode 1 maps and **Mode 7 Windwalker flying** (with optional **Mode 7 Soft Horizon**), boss-arena BG1 protection and full-margin sprite extension, **2-Player Co-op (Player 2 controls the Dog)**, Auto-Sprint, Faster Weapon Charge, Quick-Cast Alchemy shortcuts, Compact Alchemy & Sniff-Spot HUD Widget, HD Rumble, touchscreen Quick Menu UI with large handheld-readable text, Auto-Save Slot on Exit + Slot Management, Audio & DSP controls, 13 live cheats, HOME/Sleep SRAM safety, and bit-exact AOT vs. Pure LLE verification.

### Features
- **Gameplay & Secret of Evermore Quality of Life (`src/soe_qol.{h,c}`)**:
  - **2-Player Co-op (`P2 = Dog`)**: Toggleable live from the Quick Menu (`Gameplay & Controls`). Player 2 directly moves, sprints, attacks/charges, and sniffs with the Dog (or seamlessly swaps to Boy if Player 1 switches via `Select`), using the game's native `$8F:CECC` / `$8F:CD88` player-control routines with zero ROM mutation when disabled.
  - **Auto-Sprint**: Automatically holds the game's configured Sprint button (`$7E:0B23`) while moving in active gameplay (hold the sprint button to walk slowly).
  - **Faster Weapon Charge**: Choose `Off`, `2x Speed`, or `Instant Max` while charging weapons (`$7E:4EB7` / `$7E:0A52` / `$7E:0A54`).
  - **Quick-Cast Alchemy Shortcuts**: Assign any equipped formula (`$7E:0AD2..$7E:0ADA`) to `L + X` (Slot 1) or `L + Y` (Slot 2), or cast directly from the Quick Menu using authentic ingredient checks, animations, and Alchemy XP.
  - **Compact Alchemy & Sniff-Spot HUD Widget**: Optional top-right translucent pill showing Quick-Cast / equipped formula level & XP plus live Dog sniff-spot proximity and 8-way compass direction (`$7E:1453/$1455/$1459` + `$7F:0000` tile radar).
- **AOT 65816 Recompilation & Stock-Clock Switch Optimizations**:
  - 669 ahead-of-time recompiled routines across 8 banks (`recomp/tier2_coverage.json`) with exact 65816 hardware semantics (`x_flag=1` X/Y high-byte zeroing on `SEP`/`PLP`/`RTI`, hardware `I=1`/`D=0`/`PB=0` interrupt entry).
  - O(1) 64-bit bloom-masked pre-opcode hook dispatch in `interp_bridge.c`, O(1) 256-entry HiROM bank pointer table, O(1) epoch-based interpreter ring invalidation, batched APU synchronization, 2 KB bitplane expand LUT + pre-multiplied `cgramRgb[256]`, tiled 8-pixel Mode 1 & Mode 4 PPU fast paths, and `-O3 -flto` on Switch hot paths.
- **16:9 Widescreen (`384×224`) + Boss Arena / Mode 7 Audit + Full-Margin Sprites**:
  - Expands scrolling Mode 1 gameplay maps to `16:9` with off-screen BG1/BG2 tile pre-streaming (`$7F:0000`) clamped to each room's authored bounds (`$7E:08F2`/`$7E:08F6`).
  - **Mode 7 Widescreen Flight & Soft Horizon**: Full edge-to-edge `16:9` (`384×224`) Mode 7 world-map & 3D horizon flying with live curved horizon fog extension across side margins, banking sky-cap, atomic cross-scanline HDMA write-twice register replay, and an optional **Mode 7 Soft Horizon** toggle in Display Options to tame the bright additive SNES horizon glare without affecting fire-pit markers.
  - **Boss Arena & Window Hardening**: Per-layer scroll-lock verification protects giant BG1 boss VRAM tilemaps (Thraxx, Megataur, Mungola, Aquagoth, Vigor, Carltron's Robot), plus clean centering guards for Mode 4, fade-to-black (`inidisp`), mosaic warps, and HDMA circle-wipe / torchlight spotlight windows.
  - Non-invasive `$80:9040` pre/post OAM hooks extend Boy, Dog, enemies, NPCs, spells, and projectiles across the full `[-64..+319]` 16:9 span without 4:3 edge pop-out.
  - Corner-anchored Boy/Dog HUD portraits & gauges that automatically re-center for dialog boxes, ring menus, Mode 4 menus, and Mode 7 screens.
- **Full Mode 4 PPU Support**: Optimized tiled Mode 4 renderer so File Select, Naming, Alchemy Setup, and in-game Stats screens render cleanly at full speed with widescreen enabled.
- **Nintendo Switch Native Polish (`SecretOfEvermore.nro`)**:
  - **Dynamic Native Resolution + Independent Docked / Handheld Display Profiles**: Renders at native `1920×1080` docked and `1280×720` handheld with automatic live dock/undock resizing via `AppletHookType_OnOperationMode`, automatically persisting and swapping separate Docked and Handheld display settings (`Widescreen`, `Aspect`, `Integer Scaling`, `Scanlines`, `Filtering`).
  - **HD Rumble Feedback**: Tactile haptic feedback (`Off` / `Light` / `Strong`) via `libnx` vibration devices on Switch (and `SDL_GameControllerRumble` / `SDL_RumbleGamepad` on desktop) for taking damage, weapon swings, and charged releases.
  - **Handheld Touchscreen UI & Large Readable Text**: Full finger-tap navigation in the in-game Quick Menu (row selection, `< Value >` cycling, `< Back` chip, tap-outside close) with `34px` bold typography (`Large` default / `Normal` toggle) sized for comfortable handheld readability at `1280×720`.
  - **HOME / Sleep / Exit Safety**: Uses `AppletFocusHandlingMode_NoSuspend` + `appletHook` (`OnFocusState`, `OnResume`, `OnOperationMode`, `OnExitRequest`) to immediately pause audio, stop rumble, atomically flush battery SRAM (`save.srm`), idle cleanly in the background, and reset audio/pacing clocks on wake with zero stutter or audio glitches.
  - **Built-In Launcher & UX**: Custom Thraxx `256×256` NRO icon, custom launcher boxart, SD card ROM browser, single-`A` instant `PLAY`/`RESUME`, enlarged audio cushion, and full Joy-Con / Pro Controller support (auto-assigns P1 & P2 controllers).
- **In-Game Quick Menu Overlay (Switch + Desktop Parity)**: Native-resolution Dear ImGui overlay (`SDL_Renderer` on Switch SDL2 & desktop SDL3; OpenGL 3.3 on desktop) with zero per-frame overhead when closed:
  - **Save States (`Auto (Exit)` Slot 0 + Slots 1–10)** with live screenshot preview thumbnails, timestamps, **Delete Slot** with two-step confirmation, **Auto-Save on Exit** toggle, and **Rewind Filmstrip**
  - **Display Options** (with live `[Handheld Profile]` / `[Docked Profile]` indicator on Switch): 16:9 Widescreen, Tile Pre-Streaming, Corner-Anchored HUD, **Mode 7 Soft Horizon**, Aspect Ratio (`4:3` / `8:7` / `1:1` / `Stretch`), **Integer Scaling**, **Scanlines** (`Off` / `Light` / `Medium` / `Strong`), Image Filtering (`Sharp` / `Smooth`), **Show FPS**, **Menu Text Size** (`Large` / `Normal`), and **Alchemy & Sniff HUD Widget**
  - **Audio & DSP**: **Master Volume** (`0–100%`), **DSP Interpolation** (`SNES Gaussian` / `Linear` / `Cubic`), and **Stereo Width** (`Mono` / `Narrow` / `Normal` / `Wide`)
  - **Gameplay & Controls**: **2-Player Co-op (`P2 = Dog`)**, **HD Rumble**, **Auto-Sprint**, **Faster Weapon Charge**, **Quick-Cast 1 (`L+X`) & Quick-Cast 2 (`L+Y`)**, **Fast-Forward** toggle & hold (`ZR` / `Tab`, `2x` / `3x` / `Max`), and **Boy/Dog Swap Shortcut** (`ZL` / `L3` / `R3`)
  - **Cheats & Enhancements** (13 live WRAM toggles, all off by default):
    - **Infinite Stamina (Attack & Sprint)** (Boy & Dog gauges stay at 100%)
    - **Fast Weapon Charge & Stamina** (rapid `0% → 100%` stamina replenishment + ~9× faster smooth weapon power charging when holding Attack, for both Boy & Dog)
    - **Fast Weapon Skill Up (1 Hit)** (keeps all 12 Boy weapons & Dog attack skill XP at `0xFE` so every enemy hit authentically levels up `1 → 2 → 3`)
    - **Full Health (God Mode)** (continuously refills Boy & Dog HP to current max)
    - **Fast Alchemy Leveling** (levels equipped formulas rapidly on cast)
    - **Learn All Alchemy Spells** (unlocks all 35 Alchemy formulas)
    - **99 Alchemy Ingredients** (maintains 99 of all 22 ingredients)
    - **No Ingredient Usage** (casting alchemy does not decrease ingredient counts)
    - **All Weapons** (unlocks all 14 weapons)
    - **All Armor** (unlocks all 36 Boy armors: vests, helms, gauntlets)
    - **All Dog Collars** (unlocks all 4 Dog collars)
    - **Infinite Currency** (999,999 Talons, Jewels, Gold Coins, and Credits)
    - **Quick Level Up** (keeps Boy & Dog 1 XP below next level)
  - **Reset Game** and **Return to Launcher** (automatically saves `Auto (Exit)` Slot 0 when enabled)

### Controls & Shortcuts

| Action | Nintendo Switch | Desktop (Keyboard / Pad) |
| --- | --- | --- |
| **Quick Menu** | `Minus + Plus` | `F7` or `Select + Start` |
| **Save States (Direct)** | `Minus + R` | `Select + R` |
| **Quick-Cast Alchemy 1 / 2** | `L + X` / `L + Y` | `L + X` / `L + Y` |
| **Fast-Forward (Hold)** | `ZR` (configurable in Gameplay & Controls) | `Tab` or `ZR / R2` |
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
