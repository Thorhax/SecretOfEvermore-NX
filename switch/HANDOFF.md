# Secret of Evermore (SNES) — Session Handoff (2026-12-03)

## Current Status
Everything is **built, optimized, verified on real Nintendo Switch hardware (`192.168.1.203`), synced to `/switch/SecretOfEvermore/`, and packaged** cleanly. Stale duplicate `/switch/SecretOfEvermore.nro` has been removed from the SD card.

- Desktop build: `build/SecretOfEvermoreSNESRecomp` (SDL3 `SDL_Renderer` + OpenGL 3.3 Quick Menu verified; `+65%` faster desktop benchmark `148.5 -> 245.1 fps`)
- Switch NRO: `build-switch/SecretOfEvermore.nro` (12.6 MB — synced & hardware-verified)
- ROM-free Switch release zip: `dist/SecretOfEvermore-NX.zip` (6.2 MB — audited: zero ROMs, saves, states, or credentials)
- Submodule patches (in sync & reverse-apply verified):
  - `switch/patches/snesrecomp-switch.patch`
  - `switch/patches/recomp-ui-switch.patch`
- Working tree has uncommitted changes ready for review/commit whenever desired.

## Hardware-Verified Performance & Stability
Verified on real Switch hardware across Launcher (single-`A` `PLAY`) → Title → File Select → Junkyard 16:9 → `Select` Boy/Dog switch → Quick Menu `Show FPS` → `Return to Launcher` (`QUIT GAME` / `▶ RESUME`) → single-`A` `RESUME` → Resumed gameplay:
- **Framerate**: Locked `60.0 fps` (`dropped=0`, `audio_wait=0.00 ms`, `vsync pauses=0`)
- **PPU Raster (`raster-capture`)**: `2.12–2.47 ms/frame` (down **57%** from `5.27–5.71 ms` via tiled 8-pixel 4bpp `PpuDrawBackgroundBig` + `PpuDrawWholeLine` fast path)
- **Guest CPU + APU (`guest`)**: `6.07–7.19 ms/frame` (down **22–25%** from `8.14–9.23 ms` via 256-entry HiROM bank pointer table + `bridge_bus_read`/`cpu_read8`/`cpu_read16` fast paths eliminating `% 0x300000` division)
- **Switch Core 0 Load**: `54–60%` @ `1783 MHz` (down from `86–90%`, `6.8–8.2 ms/frame` VSync headroom — 3.5× more thermal & battery headroom)
- **Stability**: `0` `[brk]` crashes across all tested paths

## Completed Work
1. **Performance & Audio**: 669 exact AOT variants across 8 banks (`src/gen/`), `PollHeadState` quiescent VBlank parking, `-O3 -flto` on hot files in `switch/switch.cmake`, enlarged Switch audio buffer (`4272` frames / ~133 ms, `high_water=6320`).
2. **Shaolin Monks Quick Menu Overlay — Switch + Desktop Parity** (`src/soe_quick_menu.{h,cpp}`, `snesrecomp/runner/src/desktop/host_main.{h,c}`, `snesrecomp/runner/src/desktop/opengl.{h,c}`): Native-resolution Dear ImGui over `SDL_Renderer` (Switch SDL2 via `imgui_impl_sdlrenderer2`; desktop SDL3 via `SDL_RenderGeometryRaw`) AND desktop OpenGL 3.3 (`imgui_impl_opengl3`). `Minus + Plus` / `F7` toggles Quick Menu (`Select + R` -> Save States), Main / Save States (Slots 1–10 + timestamps + top-center toast) / Display Options / Cheats & QoL / Rewind / Show FPS / Reset / Return to Launcher, drift-safe per-bit release capture (`g_capture_mask`), zero per-frame cost when closed.
3. **16:9 Widescreen + Mode 4 PPU** (`src/soe_widescreen.{h,c}`, `snesrecomp/runner/src/snes/ppu.c`): Mode 4 renderer (`PpuDrawBackground_mode4_opt`), full-width 16:9 BG1/BG2 tile pre-streaming from WRAM bank `$7F:0000` (`$08EE`/`$08F0`), corner-anchored 16:9 Boy/Dog HUD (`PpuApplyLayerAnchorBand` wired into `PpuDrawBackground_2bpp`, auto-centered on solo-Boy HUD, bottom BG3 dialog boxes, and Ring Menu).
4. **Verified WRAM Cheats & QoL** (`src/soe_cheats.{h,c}`, `src/soe_mod_plugin.c`, `mods/preloaded/`): All 7 verified live in WRAM & gameplay screenshots — Infinite Stamina (Attack & Sprint), Full Health, Fast Alchemy Leveling (`Heal` cast verified `Lv 5 -> 6`), 99 Alchemy Ingredients, All 14 Weapons & 35 Spells, Infinite Currency (`999,999` x 4), Quick Level Up (`Needed: 1`).
5. **Launcher & Switch UX**: Custom `recomp/launcher/boxart.tga`, single clean `Browse For ROM` button on `__SWITCH__` (`prefer_builtin_file_picker()` returns `true`), Switch `A` = Confirm / `B` = Back mapping in `imgui_impl_sdl2.cpp`, and single-`A` frame-1 `PLAY` activation (`s_pad_nav_armed = true` + `io.ConfigNavCursorVisibleAlways = true` on `__SWITCH__`).
6. **Critical Stability & AOT Accuracy Fixes**:
   - Excluded `$80:9040` and direct AOT caller `$80:96BB` in `src/game_rtl.c` (fixed sprite VRAM tile-slot allocator miscompilation that collapsed 16x16 OAM sprites in the Lab/Omnitopia intro; verified bit-exact OAM match against pure LLE across 28,311-frame New Game stress run).
   - Excluded `$8C:F121` (Select/character-switch AOT crash) alongside `$80:8507` and `$80:8523` in `src/game_rtl.c`.
   - Fixed `RtlReset()` (`cpu_state_init(&g_cpu, g_ram)` + `kGameInfo.hardware_reset`).
   - Serialized `beam_frame_driver` (`s_resume_pc`, `s_wai_halted`) + `RtlSaveExecutionState`/`RtlLoadExecutionState` in `state_save_extra`/`state_load_extra`/`on_state_loaded`.
   - Added `ppu_rasterReset()` on save-state load and reset (fixes cross-screen Mode 4 -> Mode 1 flicker).
   - Fixed `RunRewindLoop` `prev_pad = OverlayNavInputs()` (prevents instant frame-1 commit).

## Quick Resume Commands
```bash
cmake --build build -j$(nproc)                                      # Desktop
git -C snesrecomp diff > switch/patches/snesrecomp-switch.patch     # Refresh patches
git -C recomp-ui  diff > switch/patches/recomp-ui-switch.patch
bash switch/build.sh && bash switch/package.sh                      # Switch NRO + zip
python3 switch/soe_rig.py sync                                      # Upload to Switch
python3 switch/soe_rig.py logs switch_logs                          # Fetch logs (exit app first)
```

## Good Next Steps Once You Have Physical Switch Access
- Verify stock un-overclocked handheld (`1020 MHz`) and docked (`1080p`) performance.
- Test Switch Sleep Mode / HOME-button suspend & audio wake recovery (and optionally hook `AppletHookType_OnFocusState` to auto-flush SRAM/resume snapshot on sleep).
