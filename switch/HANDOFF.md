# Secret of Evermore (SNES) — Session Handoff (2026-12-04, `v1.1.0`)

## Current Status
Everything is **built (`v1.1.0`), verified on desktop & real docked Nintendo Switch hardware (`192.168.1.203`) at stock `1020 MHz` clocks, synced to `/switch/SecretOfEvermore/`, packaged into a ROM-free zip, and committed**.

- Desktop build: `build/SecretOfEvermoreSNESRecomp` (`1.1.0`, SDL3 `SDL_Renderer` + OpenGL 3.3 Quick Menu verified)
- Switch NRO: `build-switch/SecretOfEvermore.nro` (`1.1.0`, `12.7 MB`, custom `256×256` baseline Thraxx `switch/icon.jpg` — synced & hardware-verified in Sphaira)
- ROM-free Switch release zip: `dist/SecretOfEvermore-NX.zip` (audited: zero ROMs, saves, states, or credentials)
- Release notes: `RELEASE_NOTES.md`
- Submodule patches (in sync & reverse-apply verified):
  - `switch/patches/snesrecomp-switch.patch`
  - `switch/patches/recomp-ui-switch.patch`

## What Was Added in `v1.1.0` (Hardware-Verified)
1. **Gameplay & QoL (`src/soe_qol.{h,c}`)**: 2-Player Co-op (`P2 = Dog` via `$8F:D0A8`/`$8F:D05E` pre-opcode redirect into native `$8F:CECC`/`$8F:CD88`, P1+P2 Switch controllers auto-assigned), Auto-Sprint (`$7E:0B23`), Faster Weapon Charge (`Off`/`2x`/`Instant Max` via `$4EB7`/`$0A52`/`$0A54`), Quick-Cast Alchemy (`L+X`/`L+Y` + 1-tap menu cast across all 35 USA formulas `$C4:5D09`), and Compact Alchemy & Sniff-Spot HUD Widget (verified live on Switch showing `Alch: Energize Lv.0 (0%)` + Sniff Spot radar).
2. **Handheld-Readable Quick Menu + Touchscreen (`src/soe_quick_menu.{h,cpp}`)**: `34px` `LatoLatin-Bold.ttf` typography (`Menu Text Size: Large / Normal`), `88% × 90%` scrollable panel, full touch/click hit-testing (`overlay_pointer`), `< Back` touch chip, and new `Audio & DSP` & `Gameplay & Controls` pages — visually verified on Switch hardware.
3. **Switch-Native Polish (`host_main.{h,c}`, `mmx_config.c`, `config.h`)**: HD Rumble (`Off`/`Light`/`Strong` via `libnx` vibration devices & desktop SDL rumble), Auto-Save Slot `0` (`saves/save0.sav` + `save0.sav.thumb`, verified written on Return to Launcher) + confirmed Delete Slot, and independent Docked / Handheld Display Profiles (`[Docked Profile]` / `[Handheld Profile]`) auto-swapped in `SwitchApplyOperationMode()`.
4. **Audio/DSP & Widescreen Audit (`dsp.{h,c}`, `soe_widescreen.c`, `interp_bridge.c`)**: `Master Volume`, `DSP Interpolation` (`SNES Gaussian`/`Linear`/`Cubic`), `Stereo Width` (`Mono`/`Narrow`/`Normal`/`Wide`), Boss-Arena BG1/BG2 scroll-lock prestream protection + fade/mosaic/HDMA-window guards, and O(1) 64-bit bloom-mask fast path for `s_pre_opcode_hooks`.

## Hardware-Verified Performance & Stability (Stock `1020 MHz` Clocks, Native Docked `1920×1080`)
Verified on real docked Switch hardware at **stock un-overclocked `1020 MHz` CPU** across Launcher → Boot → Native `1080p` Quick Menu → Save-State Slot 1 (`16:9` Omnitopia) → Live `HOME`-button suspend/resume → Post-resume gameplay:
- **Framerate**: Locked `60.0 fps` (`dropped=0`, `audio_wait=0.00 ms`, `vsync pauses=0`)
- **Native Output**: Docked `1920×1080` (`window=1920x1080 renderer=1920x1080`, `GPU 5% @ 768 MHz`), automatic dynamic switching to `1280×720` in handheld via `AppletHookType_OnOperationMode` + `SDL_WINDOW_RESIZABLE`
- **Guest CPU + APU (`guest`)**: `4.29–6.78 ms/frame` (stock `1020 MHz`)
- **PPU Raster (`raster`)**: `1.50–3.03 ms/frame` (stock `1020 MHz`)
- **VSync Headroom (`present`)**: `6.59–8.49 ms/frame` (`CPU Core 0 34–63% @ 1018 MHz`, `38–39°C`)
- **HOME / Sleep Lifecycle**: `AppletFocusHandlingMode_NoSuspend` + `appletHook` (`OnFocusState` / `OnResume` / `OnOperationMode` / `OnExitRequest`) + wall-clock gap fallback — verified live in `soe-switch-err.log`:
  - `switch: suspend (HOME/sleep) - audio paused, SRAM flushed`
  - `switch: resumed - audio timeline & clock reset`
- **Stability**: `0` `[brk]` crashes across all 8 verified maps (Prehistoria, Antiqua, Gothica/Ivor Tower, Omnitopia) and full suspend/resume cycles

## Completed Work
1. **Stock `1020 MHz` Switch Performance & Audio** (`dd00ed3` + earlier): 669 exact AOT variants across 8 banks (`src/gen/`), O(1) epoch `qring` invalidation, batched `bridge_apu_flush` (`2048` master cycles), unified fast WRAM/HiROM bus paths, 2 KB bitplane expand LUT + pre-multiplied `cgramRgb[256]` + 8-pixel tiled Mode 4 fast path, fixed-point `snes_rewind` skipping non-snapshot frames (`Interval = 12` default on Switch), `-O3 -flto` on hot files, enlarged Switch audio buffer (`4272` frames / ~133 ms, `high_water=6320`).
2. **Switch Applet Lifecycle, Docked `1080p` & Custom Icon**:
   - `AppletFocusHandlingMode_NoSuspend` + `appletHook` (`OnFocusState`, `OnResume`, `OnOperationMode`, `OnExitRequest`) + wall-clock gap fallback in `snesrecomp/runner/src/desktop/host_main.c`: immediate audio pause and atomic `RtlTryWriteSram()` on HOME/Sleep/exit, background idle loop (`SDL_Delay(50)`), clean audio/pacing timeline reset + stuck-button clear on resume.
   - Native `1920×1080` docked / `1280×720` handheld window creation and live dock/undock resizing (`SDL_WINDOW_RESIZABLE`, `SDL_SetWindowSize`, `SdlRenderer_RecomputePresentRect`, `SDL_WINDOWEVENT_SIZE_CHANGED`).
   - Replaced `switch/icon.jpg` with `256×256` baseline JPEG Thraxx cover art and verified live in Sphaira.
3. **Shaolin Monks Quick Menu Overlay — Switch + Desktop Parity** (`src/soe_quick_menu.{h,cpp}`, `host_main.{h,c}`, `opengl.{h,c}`): Native-resolution Dear ImGui over `SDL_Renderer` (Switch SDL2 / desktop SDL3) & desktop OpenGL 3.3, Save-State Preview Thumbnails (`saves/saveN.sav.thumb`), Fast-Forward / Turbo (`ZR` hold + `2x`/`3x`/`Max`), Boy/Dog Swap Shortcut (`ZL` default on Switch), Integer Scaling, CRT Scanlines (`Off`/`Light`/`Medium`/`Strong`), 7 verified WRAM Cheats, Rewind Filmstrip, Show FPS, Reset, Return to Launcher.
4. **16:9 Widescreen + Mode 4 PPU + Full 16:9 Sprite Extension** (`src/soe_widescreen.{h,c}`, `src/game_rtl.c`, `snesrecomp/runner/src/snes/ppu.c`): Mode 4 renderer (`PpuDrawBackground_mode4_opt`), full-width 16:9 BG1/BG2 tile pre-streaming from WRAM bank `$7F:0000` (`$08EE`/`$08F0`), corner-anchored 16:9 Boy/Dog HUD, non-invasive `$80:9040` pre/post OAM hooks extending all sprites (Boy, Dog, enemies, NPCs, spells, projectiles) seamlessly across `[-64..+319]` without 4:3 edge pop-out, verified across Prehistoria, Antiqua, Gothica (Ivor Tower `0/57,344` pixel diff vs LLE), and Omnitopia (including Map `0x00` guard fix).
5. **Launcher & Switch UX**: Custom `recomp/launcher/boxart.tga`, single clean `Browse For ROM` button on `__SWITCH__`, Switch `A` = Confirm / `B` = Back mapping, and single-`A` frame-1 `PLAY`/`RESUME` activation.
6. **Critical Stability & AOT Accuracy Fixes**:
   - **65816 `x_flag=1` X/Y high-byte zeroing in `cpu_p_to_mirrors()`** (`snesrecomp/runner/src/cpu_state.h`, reflected in `switch/patches/snesrecomp-switch.patch`): zero `cpu->X &= 0xFFu` and `cpu->Y &= 0xFFu` whenever `SEP`/`PLP`/`RTI` sets `x_flag = 1`, matching real 65816 hardware and `interp816_setFlags()`. Fixes out-of-bounds WRAM LRU indexing in `bank_80_9033_M0X0` (and all other AOT routines performing 16-bit index loads followed by `SEP #$10`/`#$30`) that corrupted the 8×8/16×16 sprite VRAM caches (Boy HUD portrait top-right 8×8 quadrant `VRAM $6810`, damage numbers, hit sparks, and enemy sprites).
   - **65816 hardware interrupt entry state in `cpu_push_interrupt_frame_at()`** (`snesrecomp/runner/src/cpu_state.h`, reflected in `switch/patches/snesrecomp-switch.patch`): set `I = 1`, clear `D = 0`, and clear `PB = 0` after pushing `P` (matching `interp816_doInterrupt()`). Prevents NMI DMA-queue infinite loops (`$80:8411 ADC #$0008` executing in BCD mode) whenever an NMI preempts a `SED` decimal-formatting routine (e.g. opening Equipment/Stats menus).
   - **Multi-Era Bit-Exact AOT vs. Pure LLE Verification**: `0 / 65,536` VRAM diff, `0 / 544` OAM diff, `0 / 512` CGRAM diff, `0 / 131,072` WRAM diff, and `0 / 57,344` pixel diff (`0` `[brk]`s) across Prehistoria (New Game / Mode 4 Naming / Podunk 1965 Intro), Antiqua (Crustacia / Boy-Dog swap / Ring Menu / Equip submenu), Gothica (Ivor Tower), and Omnitopia (Junkyard combat / Ring Menu / Equipment submenu).
   - Excluded `$80:9040` (also hosts widescreen OAM pre/post hooks), `$80:96BB`, `$8C:F121`, `$80:8507`, `$80:8523` in `src/game_rtl.c`, fixed `RtlReset()`, serialized `beam_frame_driver`, added `ppu_rasterReset()` on load/reset, fixed `RunRewindLoop` initial pad snapshot.

## Quick Resume Commands
```bash
cmake --build build -j$(nproc)                                      # Desktop
git -C snesrecomp diff > switch/patches/snesrecomp-switch.patch     # Refresh patches BEFORE build.sh
git -C recomp-ui  diff > switch/patches/recomp-ui-switch.patch
bash switch/build.sh && bash switch/package.sh                      # Switch NRO + zip
python3 switch/soe_rig.py sync                                      # Upload to Switch
python3 switch/soe_rig.py logs switch_logs                          # Fetch logs (exit app first)
```

## Ready for Hands-On Playtest & Release
- Ready for your hands-on docked/handheld/sleep playtest; once you give the thumbs-up, we can tag `v1.0.0`!
