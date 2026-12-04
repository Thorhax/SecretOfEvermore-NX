# Secret of Evermore Recomp — Release Notes

## v1.1.0 (2026-12-04)

Major **Quality-of-Life, 2-Player Co-op, Handheld UX, Audio/DSP, and Switch-Native Polish** release for both **Desktop** and **Nintendo Switch**.

### New in `v1.1.0`
- **2-Player Co-op (`P2 = Dog`)**:
  - Toggleable live in **Quick Menu → Gameplay & Controls** (`src/soe_qol.c`, `.num_players = 2`).
  - Hooks `$8F:D0A8` (Dog dispatch) and `$8F:D05E` (Boy dispatch) to redirect Player 2 directly into the game's native player-control routines (`$8F:CECC` / `$8F:CD88`) with full walking, sprinting, attacking/charging, and sniffing — zero ROM mutation and zero overhead when disabled.
- **Handheld-Readable Quick Menu + Touchscreen UI**:
  - Upgraded Quick Menu typography (`LatoLatin-Bold.ttf` loaded at `34px`, expanded `88% × 90%` panel with scrollable sub-pages and `Menu Text Size: Large [default] / Normal`) — **+60% larger text** at Switch handheld `1280×720` for effortless readability.
  - Full touchscreen & desktop mouse pointer support (`SDL_FINGERDOWN`/`MOTION`/`UP` & click hit-testing) with row tapping, `< Value >` cycling, header `< Back` touch chip, and tap-outside-to-close.
- **Secret of Evermore Gameplay QoL (`src/soe_qol.{h,c}`, persisted in `soe_qol.ini`)**:
  - **Auto-Sprint**: Automatically engages the game's configured Sprint button (`$7E:0B23`) while moving in active gameplay (hold Sprint to walk slowly).
  - **Faster Weapon Charge**: `Off`, `2x Speed`, or `Instant Max` (`$7E:4EB7` / `$7E:0A52` / `$7E:0A54`).
  - **Quick-Cast Alchemy Shortcuts**: Bind any equipped formula (`$7E:0AD2..$7E:0ADA`, all 35 USA names verified from `$C4:5D09`) to `L + X` / `L + Y` or 1-tap cast from Quick Menu using native Ring Menu casting, ingredient checks, and authentic Alchemy XP.
  - **Compact Alchemy & Sniff-Spot HUD Widget**: Optional top-right translucent pill showing active Alchemy level/XP and real-time Dog sniff-spot distance & 8-way compass direction (`$7E:1453/$1455/$1459` + `$7F:0000` tile radar).
- **Switch-Native Hardware Polish**:
  - **HD Rumble Feedback**: `Off` / `Light` / `Strong` haptic impulses via `libnx` (`hidInitializeVibrationDevices` / `hidSendVibrationValues`) on Switch and `SDL_GameControllerRumble`/`SDL_RumbleGamepad` on desktop for damage, swings, and charged releases.
  - **Auto-Save Slot on Exit (`Slot 0`) + Slot Management**: Automatically captures `saves/save0.sav` + thumbnail on clean exit / Return to Launcher (toggleable in Save States), plus two-step confirmed **Delete Slot**.
  - **Independent Docked / Handheld Display Profiles**: Automatically saves and swaps separate Docked (`Docked*`) and Handheld (`Handheld*`) display preferences (`Widescreen`, `Aspect`, `IntegerScale`, `Scanlines`, `LinearFiltering`) on live dock/undock (`AppletHookType_OnOperationMode`), displayed as `[Docked Profile]` / `[Handheld Profile]` in Display Options.
- **Audio & DSP Controls (`Audio & DSP` Quick Menu Page)**:
  - **Master Volume** (`0–100%` in 5% steps), **DSP Interpolation** (`SNES Gaussian` [bit-exact default], `Linear`, `Catmull-Rom Cubic` in `snesrecomp/runner/src/snes/dsp.c`), and **Stereo Width** (`Mono` / `Narrow` / `Normal` / `Wide` integer Mid/Side mix in `host_main.c`).
- **Boss Arena & Mode 7 Widescreen Audit (`src/soe_widescreen.c`)**:
  - Per-layer BG1/BG2 scroll-lock verification before tile pre-streaming protects giant BG1 boss VRAM tilemaps (Thraxx, Megataur, Mungola, Aquagoth, Vigor, Carltron's Robot) and parallax rooms.
  - Added clean centering guards for full fade-to-black transitions (`inidisp & 0x0F == 0`), mosaic warps, and partial HDMA circle-wipe / torchlight spotlight windows.
- **Switch Handheld Efficiency**:
  - Added an O(1) 64-bit bloom-mask fast path for `s_pre_opcode_hooks` in `snesrecomp/runner/src/snes/interp_bridge.c`, eliminating per-opcode linear hook scanning across interpreted 65816 instructions; zero extra hook overhead when 2P Co-op is disabled.

## v1.0.0 (2026-12-04)

First full release of the native **Desktop** and **Nintendo Switch** recompilation of *Secret of Evermore* (USA).

### Highlights
- **Locked `60.0 fps` at Stock Nintendo Switch Clocks (`1020 MHz`)**:
  - 669 AOT 65816 routines across 8 banks, O(1) 256-entry HiROM bank pointer table, O(1) epoch-based interpreter ring invalidation, batched APU sync, 2 KB bitplane expand LUT + pre-multiplied `cgramRgb[256]`, tiled 8-pixel Mode 1 & Mode 4 PPU fast paths, lightweight Switch rewind (`Interval = 12`), and `-O3 -flto` hot-path compilation.
  - Verified on real docked Switch hardware at stock `1020 MHz`: `60.0 fps`, `dropped=0`, `audio_wait=0.00 ms`, `vsync pauses=0`, `guest=6.7–6.9 ms`, `raster=3.4–3.5 ms`, `6.0+ ms/frame` VSync headroom.
- **Full `16:9` Widescreen (`384×224`) + Full-Margin Sprites + Mode 4**:
  - Off-screen BG1/BG2 tile pre-streaming from WRAM `$7F:0000` clamped to authored room bounds (`$7E:08F2`/`$7E:08F6`).
  - Non-invasive `$80:9040` pre/post OAM hooks extend Boy, Dog, enemies, NPCs, spells, and projectiles across the full `[-64..+319]` 16:9 span with no 4:3 edge culling.
  - Corner-anchored Boy/Dog HUD that automatically re-centers for dialog boxes, Ring Menus, Mode 4 menus (File Select, Naming, Alchemy Setup, Stats), and Mode 7 screens.
- **Nintendo Switch Native Polish**:
  - Native `1920×1080` docked & `1280×720` handheld automatic dynamic resolution switching (`AppletHookType_OnOperationMode`).
  - Safe HOME-button / Sleep / Exit lifecycle (`AppletFocusHandlingMode_NoSuspend` + `appletHook`): immediate audio pause, atomic battery SRAM flush (`save.srm`), clean background idle, and jitter-free audio/clock reset on wake.
  - Custom `256×256` Thraxx NRO icon (`switch/icon.jpg`), custom launcher boxart, SD card ROM browser, and single-`A` instant `PLAY`/`RESUME`.
- **Unified In-Game Quick Menu Overlay (Switch + Desktop Parity)**:
  - Save States (Slots 1–10) with on-save preview thumbnails & timestamps, Rewind Filmstrip, Display Options (16:9 Widescreen, Aspect Ratio, Integer Scaling, CRT Scanlines `Off`/`Light`/`Medium`/`Strong`, Sharp/Smooth filtering, Show FPS), Fast-Forward (`ZR`/`Tab`, `2x`/`3x`/`Max`), Boy/Dog Swap Shortcut (`ZL`/`L3`/`R3`), 7 live WRAM Cheats/QoL toggles, Reset Game, and Return to Launcher.
- **65816 Hardware Accuracy & Stability**:
  - Zero `cpu->X` and `cpu->Y` high bytes whenever `SEP`/`PLP`/`RTI` sets `x_flag = 1` in `cpu_p_to_mirrors()` — eliminates sprite VRAM LRU corruption (Boy HUD portrait top-right quadrant `VRAM $6810`, damage numbers, hit sparks, and enemy tiles).
  - Set `I = 1`, clear `D = 0`, and clear `PB = 0` on hardware interrupt entry in `cpu_push_interrupt_frame_at()` — prevents rare NMI DMA-queue infinite loops (`$80:8411 ADC #$0008` executing in BCD mode) when an NMI preempts a `SED` menu stat-formatting routine.
  - Verified `0` byte differences across VRAM (`65,536 B`), OAM (`544 B`), CGRAM (`512 B`), WRAM (`131,072 B`), and framebuffer (`57,344 px`) against Pure LLE across Prehistoria (New Game / Mode 4 Naming / Podunk 1965 Intro), Antiqua (Crustacia / Boy-Dog swap / Ring Menu / Equip submenu), Gothica (Ivor Tower), and Omnitopia (Junkyard combat / Ring Menu / Equipment submenu), with `0` `[brk]` crashes.

### Packaging & Legal
- `dist/SecretOfEvermore-NX.zip` is **ROM-free** — supply your own legally dumped `Secret of Evermore (U) [!].smc` (CRC32 `a5c0045e`, SHA-256 `17c864a76d498feb6479eee8e7d6807b951c66225033228622bb66754baab1db`) in `sdmc:/switch/SecretOfEvermore/`.
