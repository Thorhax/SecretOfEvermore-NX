# Secret of Evermore Recomp — Release Notes

> ☕ **Support the project on Ko-fi:** [**https://ko-fi.com/thorhax**](https://ko-fi.com/thorhax)
>
> If you're enjoying *Secret of Evermore* in true 16:9 at 60 FPS on Nintendo Switch and want to support ongoing ports and updates, every coffee helps!

## v1.1.2 (2026-12-13)

**Weapon Skill-Up & Fast Weapon Power Charge Cheats** update for **Nintendo Switch** and **Desktop**.

### Highlights in `v1.1.2`
- **Fast Weapon Charge & Stamina (Quick Menu → Cheats)**:
  - **Fast Stamina Replenishment**: Rapidly refills Boy (`$7E:4EB7`) and Dog (`$7E:4F65`) stamina from `0% → 100%` in ~`0.18s` while respecting sprinting/action-lock flags and letting the game cross `0x0400` naturally for the authentic 100%-ready chime/flash.
  - **Fast Weapon Power Charging**: Holding Attack behaves identically to normal—smoothly sweeping through Level 2 and Level 3 charge tiers with zero mid-swing gauge jump so you can still release at any tier—just ~`9×` faster (~`0.21s` per tier) for both Boy and Dog.
- **Fast Weapon Skill Up (1 Hit) (Quick Menu → Cheats)**:
  - Keeps XP at `0xFE` for all 12 levelable Boy weapons (`$7E:0ADD..$7E:0AF5`) and Dog's Attack Skill (`$7E:0B07`) below Level 3 (`0x0300`), so every enemy hit triggers the authentic `"<Weapon> / Dog attack is now level N!"` banner and updates max charge caps (`$0A52` / `$0A9C`).
- **Save State & Charge Polish**:
  - Reset widescreen OAM shift/hint state immediately on save state load (`GameOnStateLoaded`), preventing any 1-frame stale OAM carry-over when hopping between maps/modes.
  - Guarded both `Fast Weapon Charge & Stamina` and QoL `Faster Weapon Charge` against active swing/lunge lock flags (`entity + 0x16 & $0018`) for rock-steady HUD gauge behavior.

## v1.1.1 (2026-12-13)

**Mode 7 16:9 Widescreen Flight, Soft Horizon, Mode 7 HDMA Fix & Expanded Cheats** update for **Nintendo Switch** and **Desktop**.

### Highlights in `v1.1.1`
- **Full `16:9` Widescreen Mode 7 Flying (`384×224`)**:
  - Windwalker top-down world-map flight and 3D horizon flying now render edge-to-edge in true `16:9` widescreen instead of dropping back to `4:3`.
  - Extends the 4 curved horizon cloud/fog sprite rows smoothly across both `64px` side margins with live edge-slope tracking and an automatic sky-blue banking cap above Row 0 when rolling left or right.
- **Mode 7 Soft Horizon (Quick Menu → Display Options)**:
  - New optional toggle (enabled by default, works in both `16:9` and `4:3`) that gently attenuates the harsh additive white glare on the SNES Mode 7 horizon fog sprites while preserving yellow fire-pit landing markers and leaving guest CGRAM untouched.
- **Mode 7 3D Horizon Split-Write Fix**:
  - Fixed a PPU raster replay bug where write-twice register pairs (`$210D–$2114`, `$211B–$2120`) straddling the `H=340→0` scanline boundary could have their latch overwritten by HDMA mid-pair — eliminating radial terrain stretching during banked Mode 7 turns.
- **Expanded Cheats Menu (11 Live Toggles)**:
  - Added **No Ingredient Usage** (free alchemy casts that never decrease ingredient counts), **All Armor** (all 36 Boy vests, helms, and gauntlets), and **All Dog Collars** (all 4 collars), and split **Learn All Alchemy Spells** (all 35 formulas) and **All Weapons** (all 14 weapons) into independent toggles alongside **99 Alchemy Ingredients**, **Fast Alchemy Leveling**, **Infinite Stamina**, **Full Health**, **Infinite Currency**, and **Quick Level Up**.

## v1.1.0 (2026-12-08)

Major **True 16:9 Widescreen, 2-Player Co-op, Instant Quick-Cast Alchemy, Handheld UX, Audio/DSP, and Switch-Native Polish** release for **Nintendo Switch** and **Desktop**.

### Highlights in `v1.1.0`
- **True Edge-Locked `16:9` Widescreen (`384×224`) + Full-Margin Sprites & Parallax Canopies**:
  - Edge-locked `16:9` viewport clamping strictly honors authored room bounds (`$7E:23E9` / `$7E:23ED`)—eliminating sliding edge black bars, jagged/notched off-map borders (Desert of Doom), and shared interior sheet bleed (Nobilia Inn).
  - Per-layer BG1/BG2 tile pre-streaming from `$7F:0000` streams both `1:1` ground layers and `1.25×` parallax overhead leaf canopies (Jungle/Swamp) wall-to-wall across all `384px`, while automatically protecting giant BG1 boss arenas (Thraxx, Megataur, Mungola, Aquagoth, Vigor, Carltron's Robot).
  - Non-invasive `$80:9040` OAM hooks + lag-frame-safe shift context + strict right-margin hints (`PpuWsSetOamRightHints`) + widened `$8F` enemy wake-up/spawn bounds keep Boy, Dog, NPCs, enemies, and spells smooth across the entire `16:9` frame with zero pop-in or edge clipping.
  - Corner-anchored Boy/Dog HUD frames (persisting cleanly in Ring Menus) and centered Solo-Boy HP bar tracking; automatic re-centering for dialog boxes, Mode 4 menus, and Mode 7 screens.
  - Cycle-exact raster IRQ/NMI latch timing in `beam_frame_driver.c` eliminates horizontal scanline tearing on multi-band parallax skyboxes (Volcano Crater clouds, Mode 7 flight).
- **2-Player Co-op (`P2 = Dog`)**:
  - Toggleable live in **Quick Menu → Gameplay & Controls** (`src/soe_qol.c`, `.num_players = 2`).
  - Hooks `$8F:D0A8` (Dog dispatch) and `$8F:D05E` (Boy dispatch) to redirect Player 2 directly into the game's native player-control routines (`$8F:CECC` / `$8F:CD88`) with full walking, sprinting, attacking/charging, and sniffing — zero ROM mutation and zero overhead when disabled.
- **Instant Quick-Cast Alchemy Shortcuts + All-Enemies Targeting (`L + X` / `L + Y`)**:
  - Bind any equipped formula (`$7E:0AD2..$7E:0ADA`, all 35 USA names verified from `$C4:5D09`) to `L + X` / `L + Y` (or cast directly from the Quick Menu) for instant targeting and casting across all visible enemies with a 1.5-second spell name banner, authentic ingredient consumption, and Alchemy XP.
- **Secret of Evermore Gameplay QoL (`src/soe_qol.{h,c}`, persisted in `soe_qol.ini`)**:
  - **Auto-Sprint** (also activates Infinite Stamina automatically and persists cleanly across sessions).
  - **Faster Weapon Charge**: `Off`, `2x Speed`, or `Instant Max` (`$7E:4EB7` / `$7E:0A52` / `$7E:0A54`).
  - **Compact Alchemy & Sniff-Spot HUD Widget**: Optional top-right translucent pill showing Quick-Cast / equipped formula level & XP plus real-time Dog sniff-spot distance & 8-way compass direction (`$7E:1453/$1455/$1459` + `$7F:0000` tile radar).
- **Handheld-Readable Quick Menu + Touchscreen UI**:
  - Upgraded Quick Menu typography (`LatoLatin-Bold.ttf` loaded at `34px`, expanded `88% × 90%` panel with scrollable sub-pages and `Menu Text Size: Large [default] / Normal`) — **+60% larger text** at Switch handheld `1280×720`.
  - Full touchscreen & desktop mouse pointer support (`SDL_FINGERDOWN`/`MOTION`/`UP` & click hit-testing) with row tapping, `< Value >` cycling, header `< Back` touch chip, and tap-outside-to-close.
- **Switch-Native Hardware Polish**:
  - **Per-Player HD Rumble Feedback**: `Off` / `Light` / `Strong` haptic impulses via `libnx` vibration devices on Switch (and SDL rumble on desktop) that fire on damage taken and alchemy spell hits, routed specifically to the active controller for Boy or Dog in 2-Player Co-op.
  - **Pitch-Normal Fast-Forward Audio + Toggle/Hold**: `ZR` / `Tab` fast-forward (`2x` / `3x` / `Max`) with clean, non-chipmunk, static-free audio and smooth resume.
  - **Auto-Save Slot on Exit (`Slot 0`) + Instant Audio Resume + Slot Management**: Automatically saves `saves/save0.sav` + preview thumbnail on clean exit / Return to Launcher with immediate DSP/BGM audio activation on load, plus two-step confirmed **Delete Slot**.
  - **Independent Docked / Handheld Display Profiles**: Automatically saves and swaps separate Docked (`1920×1080`) and Handheld (`1280×720`) display settings (`Widescreen`, `Aspect`, `IntegerScale`, `Scanlines`, `LinearFiltering`) on live dock/undock (`AppletHookType_OnOperationMode`).
  - **SNES Box Art NRO Icon**: Custom `256×256` SNES box art launcher icon (`switch/icon.jpg`).
  - **Thorhax Startup Intro Video**: Hardware-smooth embedded MPEG-1/PCM cold-boot intro (`-` + `+` skips anytime; any face/shoulder button skips after 3 seconds).
- **Audio & DSP Controls (`Audio & DSP` Quick Menu Page)**:
  - **Master Volume** (`0–100%` in 5% steps), **DSP Interpolation** (`SNES Gaussian` [bit-exact default], `Linear`, `Catmull-Rom Cubic`), and **Stereo Width** (`Mono` / `Narrow` / `Normal` / `Wide`).
- **Locked `60.0 fps` at Stock `1020 MHz` Switch Clocks**:
  - O(1) 64-bit bloom-mask fast path for pre-opcode hooks, O(1) HiROM bank table, tiled Mode 1 & Mode 4 PPU fast paths, and `-O3 -flto` hot-path compilation.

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
