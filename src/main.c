/*
 * Secret of Evermore — desktop and Switch host shim.
 */

#include "host_main.h"
#include "game_rtl.h"
#include "soe_cheats.h"
#include "soe_qol.h"
#include "soe_quick_menu.h"
#include "soe_widescreen.h"
#include "snesrecomp_rom_identity.h"  /* generated from rom_identity.txt */

#ifndef __ANDROID__
#define SDL_MAIN_HANDLED 1
#endif
#include "desktop/sdl_compat.h"
#ifdef __ANDROID__
/* SDLActivity loads libmain.so and dlsyms its SDL_main. */
#define main SDL_main
#endif

#ifndef SNES_GAME_VERSION
#define SNES_GAME_VERSION "dev"
#endif

static void SoePrepareFrame(int dw, int dh, int *w, int *h)
{
    int host_ws = snesrecomp_desktop_get_widescreen();
    if ((host_ws != 0) != g_soe_widescreen.enabled)
        SoeWidescreen_SetEnabled(host_ws != 0);
    SoeWidescreen_PrepareFrame(dw, dh, w, h);
}

static uint32_t SoeFilterGuestInput(uint32_t pad)
{
    pad = SoeQuickMenu_FilterInput(pad);
    return SoeQol_FilterInput(pad);
}

static const SnesDesktopHostGame kGameHost = {
    .display_name             = "Secret of Evermore",
    .window_title             = "Secret of Evermore",
    .region                   = SNESRECOMP_ROM_REGION,
    .rom_file                 = SNESRECOMP_ROM_FILE,
    .expected_sha256_hex      = SNESRECOMP_ROM_EXPECTED_SHA256,
    .expected_crc32_hex       = SNESRECOMP_ROM_EXPECTED_CRC32,
    .game_id                  = SNESRECOMP_ROM_GAME_ID,
    .build_version            = SNES_GAME_VERSION,
    .game_info                = &kGameInfo,
    .num_players              = 2,
    .sram_path                = "saves/save.srm",
    .widescreen_supported     = 1,
    .native_widescreen        = 1,
    .display_aspect_supported = 1,
    .state_menu_hotkeys       = 1,
    .rewind_settings          = 1,
    .in_game_launcher         = 1,
    .prepare_frame            = &SoePrepareFrame,
    .on_sdl_renderer_init     = &SoeQuickMenu_OnSdlRendererInit,
    .on_sdl_renderer_destroy  = &SoeQuickMenu_OnSdlRendererDestroy,
    .on_sdl_present           = &SoeQuickMenu_OnSdlPresent,
    .on_gl_init               = &SoeQuickMenu_OnGlInit,
    .on_gl_destroy            = &SoeQuickMenu_OnGlDestroy,
    .on_gl_present            = &SoeQuickMenu_OnGlPresent,
    .overlay_poll_open        = &SoeQuickMenu_PollOpen,
    .overlay_filter_input     = &SoeFilterGuestInput,
    .overlay_update           = &SoeQuickMenu_Update,
    .overlay_is_open          = &SoeQuickMenu_IsOpen,
    .overlay_close            = &SoeQuickMenu_Close,
    .overlay_pointer          = &SoeQuickMenu_HandlePointer,
};

#ifndef SOE_DESKTOP_ENTRY
#define SOE_DESKTOP_ENTRY main
#endif

#if !defined(__ANDROID__) && !defined(__SWITCH__)
#undef main   /* desktop: keep plain main() even if SDL_main.h remapped it */
#endif
int SOE_DESKTOP_ENTRY(int argc, char **argv)
{
    SoeCheats_Init();
    SoeQol_Init();
    SoeWidescreen_Init();
    return snesrecomp_desktop_main(&kGameHost, argc, argv);
}
