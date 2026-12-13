/*
 * Secret of Evermore — per-game runtime glue.
 */

#include "game_rtl.h"

#include "beam_frame_driver.h"
#include "soe_cheats.h"
#include "soe_qol.h"
#include "soe_widescreen.h"
#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "snes/interp_bridge.h"

static void GameInitialize(void)
{
    /* Bounce exclusions (run via cycle-accurate byte interpreter):
     * - $80:8507 (DisableIrqHandler), $80:8523 (SetIrqHandler), and $80:8552
     *   (SetIrqHandler2): toggle $4200/$4207-$4209 under PHP/SEI/PLP; prevents
     *   mid-frame IRQ/OAM-DMA skew (Stats "[R] OTHER PLAYER", HUD portraits,
     *   and Volcano Crater / Mode 7 skybox parallax splits).
     * - $80:9040 and its direct AOT caller $80:96BB: kept in the interpreter so
     *   SoeWidescreen's non-invasive pre/post OAM hooks extend all 16:9 sprites
     *   across [-64..+319] without mutating ROM or generated AOT code.
     * - $8C:F121: Select / input-history handler (0.1% cycles); kept in the
     *   interpreter for bit-exact 0-byte AOT vs. LLE frame parity. */
    static const uint32_t kLleBounceExclusions[] = {
        0x808507u,
        0x808523u,
        0x808552u,
        0x809040u,
        0x8096BBu,
        0x8CF121u,
    };
    interp_bridge_set_lle_bounce_exclusions(
        kLleBounceExclusions,
        sizeof(kLleBounceExclusions) / sizeof(kLleBounceExclusions[0]));
    SoeWidescreen_InstallOamHooks();
    SoeQol_InstallHooks();
}

void GameRunOneFrame(void)
{
    SoeCheats_ApplyFrame(g_snes);
    SoeQol_BeforeFrame(g_snes);
    SoeWidescreen_BeginFrame(g_snes);
    snes_beam_frame_driver_run_frame();
    SoeQol_AfterFrame(g_snes);
}

void GameDrawPpuFrame(void)
{
    SoeWidescreen_ApplyPpu(g_ppu, g_snes);
    snes_beam_frame_driver_draw_ppu_frame();
}

void GameSessionReset(void)
{
    GameInitialize();
    SoeWidescreen_ResetOamHooks();
    SoeCheats_OnReset();
    SoeQol_OnReset();
    snes_beam_frame_driver_reset();
}

static void GameStateSaveExtra(struct SaveLoadInfo *sli)
{
    RtlSaveExecutionState(sli);
    snes_beam_frame_driver_save_state(sli);
}

static void GameStateLoadExtra(struct SaveLoadInfo *sli, uint32 version)
{
    (void)version;
    if (RtlLoadExecutionState(sli)) {
        snes_beam_frame_driver_load_state(sli);
    }
}

static void GameOnStateLoaded(uint32 version)
{
    (void)version;
    RtlApplyExecutionState();
    GameInitialize();
    SoeWidescreen_ResetOamHooks();
    SoeCheats_OnReset();
    SoeQol_OnReset();
}

const RtlGameInfo kGameInfo = {
    .title = "secretofevermore",
    .initialize = &GameInitialize,
    .run_frame = &GameRunOneFrame,
    .draw_ppu_frame = &GameDrawPpuFrame,
    .save_name_prefix = "save",
    .state_save_extra = &GameStateSaveExtra,
    .state_load_extra = &GameStateLoadExtra,
    .on_state_loaded = &GameOnStateLoaded,
    .hardware_reset = &GameSessionReset,
    .session_reset = &GameSessionReset,
};
