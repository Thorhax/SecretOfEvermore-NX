# Secret of Evermore Recomp — Release Notes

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
