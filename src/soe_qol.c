#include "soe_qol.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "host_main.h"
#include "snes/interp_bridge.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "snes_overlay_draw.h"
#include "soe_cheats.h"

SoeQolConfig g_soe_qol = {
    .coop_2p          = false,
    .auto_sprint      = false,
    .fast_charge      = 0,
    .quick_cast_slot1 = -1,
    .quick_cast_slot2 = -1,
    .hud_widget       = false,
};

/* Verified 35 USA Alchemy formula names from ROM table $C4:5D09 (IDs 0..34).
 * Equipped slots $7E:0AD2..$7E:0ADA store (formula_id * 2), or 0xFF if empty. */
static const char *const kFormulaNames[35] = {
    "Acid Rain",       /*  0 */
    "Atlas",           /*  1 */
    "Barrier",         /*  2 */
    "Call Up",         /*  3 */
    "Corrosion",       /*  4 */
    "Crush",           /*  5 */
    "Cure",            /*  6 */
    "Defend",          /*  7 */
    "Double Drain",    /*  8 */
    "Drain",           /*  9 */
    "Energize",        /* 10 */
    "Escape",          /* 11 */
    "Explosion",       /* 12 */
    "Fireball",        /* 13 */
    "Fire Power",      /* 14 */
    "Flash",           /* 15 */
    "Force Field",     /* 16 */
    "Hard Ball",       /* 17 */
    "Heal",            /* 18 */
    "Lance",           /* 19 */
    "Laser",           /* 20 */
    "Levitate",        /* 21 */
    "Lightning Storm", /* 22 */
    "Miracle Cure",    /* 23 */
    "Nitro",           /* 24 */
    "One Up",          /* 25 */
    "Reflect",         /* 26 */
    "Regrowth",        /* 27 */
    "Revealer",        /* 28 */
    "Revive",          /* 29 */
    "Slow Burn",       /* 30 */
    "Speed",           /* 31 */
    "Sting",           /* 32 */
    "Stop",            /* 33 */
    "Super Heal",      /* 34 */
};

static inline uint16_t rd16(const uint8_t *ram, uint32_t addr) {
    return (uint16_t)ram[addr] | ((uint16_t)ram[addr + 1u] << 8);
}

static inline void wr16(uint8_t *ram, uint32_t addr, uint16_t v) {
    ram[addr]      = (uint8_t)(v & 0xFFu);
    ram[addr + 1u] = (uint8_t)(v >> 8);
}

/* Convert runner 12-bit pad word (snes_pad_bits.h) to native SNES $4218/$0EC6 16-bit mask. */
static uint16_t runner_pad_to_snes16(uint32_t pad) {
    uint16_t s = 0;
    if (pad & SNES_PAD_B)      s |= 0x8000u;
    if (pad & SNES_PAD_Y)      s |= 0x4000u;
    if (pad & SNES_PAD_SELECT) s |= 0x2000u;
    if (pad & SNES_PAD_START)  s |= 0x1000u;
    if (pad & SNES_PAD_UP)     s |= 0x0800u;
    if (pad & SNES_PAD_DOWN)   s |= 0x0400u;
    if (pad & SNES_PAD_LEFT)   s |= 0x0200u;
    if (pad & SNES_PAD_RIGHT)  s |= 0x0100u;
    if (pad & SNES_PAD_A)      s |= 0x0080u;
    if (pad & SNES_PAD_X)      s |= 0x0040u;
    if (pad & SNES_PAD_L)      s |= 0x0020u;
    if (pad & SNES_PAD_R)      s |= 0x0010u;
    return s;
}

static uint32_t snes16_bit_to_runner(uint16_t mask) {
    uint32_t r = 0;
    if (mask & 0x8000u) r |= SNES_PAD_B;
    if (mask & 0x4000u) r |= SNES_PAD_Y;
    if (mask & 0x2000u) r |= SNES_PAD_SELECT;
    if (mask & 0x1000u) r |= SNES_PAD_START;
    if (mask & 0x0800u) r |= SNES_PAD_UP;
    if (mask & 0x0400u) r |= SNES_PAD_DOWN;
    if (mask & 0x0200u) r |= SNES_PAD_LEFT;
    if (mask & 0x0100u) r |= SNES_PAD_RIGHT;
    if (mask & 0x0080u) r |= SNES_PAD_A;
    if (mask & 0x0040u) r |= SNES_PAD_X;
    if (mask & 0x0020u) r |= SNES_PAD_L;
    if (mask & 0x0010u) r |= SNES_PAD_R;
    return r;
}

static bool soe_in_gameplay(const Snes *snes) {
    if (!snes || !snes->ram) return false;
    const uint8_t *ram = snes->ram;
    if (rd16(ram, 0x0ADB) == 0x0061u) return false; /* intro/title map */
    uint16_t boy_max = rd16(ram, 0x0A35);
    if (boy_max == 0 || boy_max > 999u) return false;
    return rd16(ram, 0x4E89) != 0;
}

/* True only when player has free movement control (not in menu, ring, or cutscene).
 * Verified from live Omnitopia/Junkyard WRAM dumps:
 *   $7E:0B4B != 0 -> cutscene / dialog / script lock
 *   $7E:143A != 0 -> Ring Menu open ($4E89 Boy's ring, $4F37 Dog's ring; 0 when closed) */
static bool soe_in_active_gameplay(const Snes *snes) {
    if (!soe_in_gameplay(snes)) return false;
    if (g_ppu && ((g_ppu->bgmode & 7) != 1 || (g_ppu->inidisp & 0x80) != 0))
        return false;
    const uint8_t *ram = snes->ram;
    if (rd16(ram, 0x0B4B) != 0) return false; /* cutscene / script lock */
    if (rd16(ram, 0x143A) != 0) return false; /* ring menu open */
    return true;
}

/* True when the bottom gameplay HUD is genuinely active (excludes credits/demo
 * flyovers, intro cutscenes, and Mode 4 Alchemy Setup / Equipment sub-screens). */
static bool soe_hud_visible(const Snes *snes) {
    if (!soe_in_gameplay(snes)) return false;
    if (!g_ppu) return false;
    if ((g_ppu->bgmode & 7) != 1 || (g_ppu->inidisp & 0x80) != 0) return false;
    if ((g_ppu->screenEnabled[0] & 0x04u) == 0) return false; /* BG3 HUD layer disabled */
    const uint8_t *ram = snes->ram;
    if (rd16(ram, 0x0B4B) != 0) return false;   /* intro / credits / cutscene */
    /* Require Boy or Dog 16x16 HUD portrait OAM (tile 0x80 / 0x82, y in 190..220). */
    for (int s = 0; s < 128; ++s) {
        uint8_t hi = g_ppu->highOam[s >> 2];
        uint8_t sh = (uint8_t)((s & 3) * 2);
        if ((hi >> sh) & 1u) continue;
        if (((hi >> (sh + 1)) & 1u) == 0u) continue;
        uint16_t xy = g_ppu->oam[(size_t)s * 2u];
        uint8_t x = (uint8_t)(xy & 0xFFu);
        uint8_t y = (uint8_t)(xy >> 8);
        if (y < 190u || y > 220u) continue;
        uint16_t ta = g_ppu->oam[(size_t)s * 2u + 1u];
        uint8_t tile = (uint8_t)(ta & 0xFFu);
        uint8_t attr = (uint8_t)(ta >> 8);
        if ((attr & 0x30u) == 0x30u &&
            ((tile == 0x80u && x <= 48u) || (tile == 0x82u && x >= 200u))) {
            return true;
        }
    }
    return false;
}

/* ── Persistence (soe_qol.ini) ───────────────────────────────────────────── */
static const char *kQolIniPath = "soe_qol.ini";

static void SoeQol_LoadConfig(void) {
    FILE *f = fopen(kQolIniPath, "rb");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        char *v = eq + 1;
        while (*k == ' ' || *k == '\t') ++k;
        while (*v == ' ' || *v == '\t') ++v;
        char *ke = k + strlen(k);
        while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t' || ke[-1] == '\r' || ke[-1] == '\n'))
            *--ke = '\0';
        int val = atoi(v);
        if (strcmp(k, "Coop2P") == 0) g_soe_qol.coop_2p = (val != 0);
        else if (strcmp(k, "AutoSprint") == 0) g_soe_qol.auto_sprint = (val != 0);
        else if (strcmp(k, "FastCharge") == 0) g_soe_qol.fast_charge = (val < 0 ? 0 : val > 2 ? 2 : val);
        else if (strcmp(k, "QuickCastSlot1") == 0) g_soe_qol.quick_cast_slot1 = (val < -1 || val > 8) ? -1 : val;
        else if (strcmp(k, "QuickCastSlot2") == 0) g_soe_qol.quick_cast_slot2 = (val < -1 || val > 8) ? -1 : val;
        else if (strcmp(k, "HudWidget") == 0) g_soe_qol.hud_widget = (val != 0);
    }
    fclose(f);
}

void SoeQol_SaveConfig(void) {
    FILE *f = fopen(kQolIniPath, "wb");
    if (!f) return;
    fprintf(f, "[QoL]\n");
    fprintf(f, "Coop2P = %d\n", g_soe_qol.coop_2p ? 1 : 0);
    fprintf(f, "AutoSprint = %d\n", g_soe_qol.auto_sprint ? 1 : 0);
    fprintf(f, "FastCharge = %d\n", g_soe_qol.fast_charge);
    fprintf(f, "QuickCastSlot1 = %d\n", g_soe_qol.quick_cast_slot1);
    fprintf(f, "QuickCastSlot2 = %d\n", g_soe_qol.quick_cast_slot2);
    fprintf(f, "HudWidget = %d\n", g_soe_qol.hud_widget ? 1 : 0);
    fclose(f);
}

/* ── 2-Player Co-op (Player 2 controls Dog / inactive companion) ─────────── */
static bool     s_coop_hooks_installed = false;
static bool     s_p2_swapped = false;
static uint16_t s_saved_0ec6 = 0;
static uint16_t s_saved_0104 = 0;
static uint16_t s_p2_prev_held = 0;
static uint16_t s_p2_active = 0;

static void SoeQol_CoopRestoreP1(void) {
    if (!s_p2_swapped || !g_snes || !g_snes->ram) {
        s_p2_swapped = false;
        return;
    }
    uint8_t *ram = g_snes->ram;
    /* Persist TRB $0104 consumption of P2's Attack press across frames. */
    s_p2_active = rd16(ram, 0x0104);
    wr16(ram, 0x0EC6, s_saved_0ec6);
    wr16(ram, 0x0104, s_saved_0104);
    s_p2_swapped = false;
}

static void SoeQol_CoopExitHook(CpuState *cpu, uint32_t pc24) {
    (void)cpu;
    (void)pc24;
    if (s_p2_swapped) {
        SoeQol_CoopRestoreP1();
    }
}

static void SoeQol_CoopEnterHook(CpuState *cpu, uint32_t pc24) {
    if (!g_soe_qol.coop_2p || !cpu || !g_snes || !g_snes->ram) return;
    if (s_p2_swapped) return;
    if (!soe_in_active_gameplay(g_snes)) return;

    uint8_t *ram = g_snes->ram;
    uint16_t active_ent = rd16(ram, 0x0F42);
    uint32_t target_pc = 0;

    /* $8F:D0A8 is Dog's dispatch (Y=$4F37); take over when Boy ($4E89) is P1.
     * $8F:D05E is Boy's dispatch (Y=$4E89); take over when Dog ($4F37) is P1. */
    if (pc24 == 0x8FD0A8u && active_ent == 0x4E89u && cpu->Y == 0x4F37u) {
        target_pc = 0x8FCECCu; /* Dog native player-control routine */
    } else if (pc24 == 0x8FD05Eu && active_ent == 0x4F37u && cpu->Y == 0x4E89u) {
        target_pc = 0x8FCD88u; /* Boy native player-control routine */
    } else {
        return;
    }

    /* Read Player 2's raw controller state and mask out menu/system buttons so
     * P2 controls movement, sprint, attack/charge, and sniff cleanly. */
    uint16_t p2_held = runner_pad_to_snes16(snesrecomp_host_get_p2_pad());
    uint16_t sprint_mask = rd16(ram, 0x0B23);
    uint16_t atk_mask    = rd16(ram, 0x0B25);
    if (sprint_mask == 0) sprint_mask = 0x0080u; /* A */
    if (atk_mask == 0)    atk_mask    = 0x8000u; /* B */

    /* Allow D-pad (0x0F00), L/R sniff (0x0030), Sprint ($0B23), Attack ($0B25). */
    uint16_t allowed = (uint16_t)(0x0F30u | sprint_mask | atk_mask);
    p2_held &= allowed;

    /* Optional Auto-Sprint for P2 too when moving without holding Attack. */
    if (g_soe_qol.auto_sprint && (p2_held & 0x0F00u) && !(p2_held & atk_mask)) {
        p2_held ^= sprint_mask;
    }

    /* Build authentic $0104 active/unconsumed button mask for P2:
     * - D-pad + L/R + Sprint remain active while held.
     * - Attack is edge-triggered so TRB $0104 consumes each swing cleanly. */
    uint16_t p2_newly_pressed = (uint16_t)(p2_held & ~s_p2_prev_held);
    s_p2_prev_held = p2_held;
    s_p2_active = (uint16_t)((s_p2_active & p2_held) | p2_newly_pressed |
                             (p2_held & (0x0F30u | sprint_mask)));

    s_saved_0ec6 = rd16(ram, 0x0EC6);
    s_saved_0104 = rd16(ram, 0x0104);
    wr16(ram, 0x0EC6, p2_held);
    wr16(ram, 0x0104, s_p2_active);
    s_p2_swapped = true;

    interp_bridge_pre_opcode_redirect(target_pc);
}

void SoeQol_InstallHooks(void) {
    if (!g_soe_qol.coop_2p || s_coop_hooks_installed) return;
    /* Entry hooks for Dog ($8F:D0A8) and Boy ($8F:D05E) AI/Player dispatch */
    interp_bridge_add_pre_opcode_hook(0x8FD0A8u, SoeQol_CoopEnterHook);
    interp_bridge_add_pre_opcode_hook(0x8FD05Eu, SoeQol_CoopEnterHook);
    /* Native JML exit sites from Dog ($8F:CECC..D05A) & Boy ($8F:CD88..CEC8) */
    static const uint32_t kExitSites[] = {
        0x8FCE81u, 0x8FCE85u, 0x8FCE98u, 0x8FCEA7u, 0x8FCEC1u, 0x8FCEC8u,
        0x8FCFBAu, 0x8FCFBEu, 0x8FCFC2u, 0x8FCFD6u, 0x8FCFE2u, 0x8FCFECu,
        0x8FD014u, 0x8FD050u, 0x8FD05Au,
    };
    for (size_t i = 0; i < sizeof(kExitSites) / sizeof(kExitSites[0]); ++i) {
        interp_bridge_add_pre_opcode_hook(kExitSites[i], SoeQol_CoopExitHook);
    }
    s_coop_hooks_installed = true;
}

/* ── Quick-Cast Alchemy State Machine ──────────────────────────────────────
 * Verified from bank 8E ($8E:998C / $8E:9920 / $8E:9B3A / $8E:A100):
 *   - Boy entity +0x90 ($7E:4F19) selects Boy's active ring:
 *       0x0000 = Status/Equip, 0x0002 = ALCHEMY ($07EC), 0x0004 = Weapons,
 *       0x0006 = Items, 0x0008 = Charms.
 *   - $8E:9B3A builds the Alchemy Ring ($07EC) by scanning $0AD2+8 DOWN to
 *     $0AD2+0 (skipping 0xFF empty slots), and $7E:07EE holds the cursor index.
 *   - $7E:143A holds the currently open Ring owner ($4E89 Boy, $4F37 Dog, 0 closed).
 *   - Pressing Y opens Boy's Ring when controlling Boy ($0F42==$4E89);
 *     pressing X opens Boy's Ring when controlling Dog ($0F42==$4F37). */
typedef struct QuickCastState {
    int      phase;       /* 0=idle, 1=open ring, 2=wait settle, 3=cast B, 4=check target, 5=confirm target */
    uint16_t ring_idx;
    uint32_t open_btn;    /* SNES_PAD_Y (Boy active) or SNES_PAD_X (Dog active) */
    uint32_t start_ing;
    uint32_t start_xp;
    int      timer;
} QuickCastState;

static QuickCastState s_qc = { 0 };
static uint32_t s_prev_human_pad = 0;
static bool     s_sprint_toggled = true; /* persistent Run(true)/Walk(false) state when Auto-Sprint is ON */

static void SoeQol_SampleAlchemyTotals(const uint8_t *ram,
                                       uint32_t *out_ing,
                                       uint32_t *out_xp,
                                       uint32_t *out_lv);

bool SoeQol_TriggerQuickCast(int equipped_slot) {
    if (equipped_slot < 0 || equipped_slot > 8) return false;
    if (!g_snes || !g_snes->ram) return false;
    if (!soe_in_active_gameplay(g_snes)) return false;
    if (s_qc.phase != 0) return false;

    uint8_t *ram = g_snes->ram;
    uint8_t val = ram[0x0AD2u + (uint32_t)equipped_slot];
    if (val == 0xFFu || (val >> 1) >= 35u) return false;

    /* Compute exact cursor index in $8E:9B3A's reverse-scanned Alchemy Ring. */
    uint16_t ring_idx = 0;
    for (int i = 8; i > equipped_slot; --i) {
        uint8_t v = ram[0x0AD2u + (uint32_t)i];
        if (v != 0xFFu && (v >> 1) < 35u) ring_idx++;
    }

    /* Aim Boy's Ring straight at the Alchemy Ring (0x0002) and target spell cursor. */
    wr16(ram, 0x4F19u, 0x0002u);
    wr16(ram, 0x07EEu, ring_idx);

    uint32_t dummy_lv = 0;
    SoeQol_SampleAlchemyTotals(ram, &s_qc.start_ing, &s_qc.start_xp, &dummy_lv);
    s_qc.ring_idx = ring_idx;
    s_qc.open_btn = (rd16(ram, 0x0F42u) == 0x4F37u) ? SNES_PAD_X : SNES_PAD_Y;
    s_qc.phase    = 1;
    s_qc.timer    = 0;
    return true;
}

/* ── HD Rumble Read-Only State Watcher ─────────────────────────────────────
 * Fires ONLY on:
 *   1. Boy taking damage -> Boy's controller ONLY
 *   2. Dog taking damage -> Dog's controller ONLY
 *   3. Offensive Alchemy spell landing on an enemy -> Boy's controller ONLY
 * Walks Secret of Evermore's real active entity linked list ($7E:3DDF ->
 * ent+0x5E -> ... -> $0000, enemies at < $4E89, HP at +0x2A) so non-entity
 * WRAM timers/particles never cause false spell-cast rumble spam.
 * Independent cooldowns ensure Boy/Dog damage is never blocked by spell hits. */
#define SOE_RUMBLE_MAX_ENEMIES 48

static bool SoeQol_IsOffensiveFormula(uint32_t id) {
    /* True for formulas that damage/debuff enemies (excludes heals/buffs/utility). */
    switch (id) {
        case 0:  /* Acid Rain */
        case 3:  /* Call Up */
        case 4:  /* Corrosion */
        case 5:  /* Crush */
        case 8:  /* Double Drain */
        case 9:  /* Drain */
        case 12: /* Explosion */
        case 13: /* Fireball */
        case 14: /* Fire Power */
        case 15: /* Flash */
        case 17: /* Hard Ball */
        case 19: /* Lance */
        case 20: /* Laser */
        case 22: /* Lightning Storm */
        case 24: /* Nitro */
        case 30: /* Slow Burn */
        case 32: /* Sting */
        case 33: /* Stop */
            return true;
        default:
            return false;
    }
}

static bool SoeQol_IsSelectedRingFormulaOffensive(const uint8_t *ram) {
    uint16_t ring_idx = rd16(ram, 0x07EEu);
    uint16_t cur = 0;
    for (int i = 8; i >= 0; --i) {
        uint8_t v = ram[0x0AD2u + (uint32_t)i];
        if (v != 0xFFu && (v >> 1) < 35u) {
            if (cur == ring_idx) {
                return SoeQol_IsOffensiveFormula((uint32_t)(v >> 1));
            }
            cur++;
        }
    }
    return false;
}

typedef struct RumbleMonitor {
    bool     primed;
    bool     pre_valid;
    uint16_t map_id;
    uint16_t pre_boy_hp;
    uint16_t pre_dog_hp;
    uint32_t pre_ing_sum;
    uint16_t pre_formula_xp[35];
    uint16_t pre_formula_lv[35];
    int      pre_enemy_count;
    uint16_t pre_enemy_addr[SOE_RUMBLE_MAX_ENEMIES];
    uint16_t pre_enemy_hp[SOE_RUMBLE_MAX_ENEMIES];
    uint32_t spell_window_frames; /* >0 after offensive spell cast, awaiting enemy impact */
    uint32_t cd_boy_hit;          /* independent Boy damage cooldown */
    uint32_t cd_dog_hit;          /* independent Dog damage cooldown */
    uint32_t cd_spell_hit;        /* independent offensive spell-hit cooldown */
} RumbleMonitor;

static RumbleMonitor s_rumble = { 0 };

static void SoeQol_SampleAlchemyTotals(const uint8_t *ram,
                                       uint32_t *out_ing,
                                       uint32_t *out_xp,
                                       uint32_t *out_lv) {
    uint32_t ing = 0, xp = 0, lv = 0;
    for (uint32_t a = 0x22FFu; a <= 0x2314u; ++a) ing += ram[a];
    for (uint32_t i = 0; i < 35u; ++i) {
        xp += rd16(ram, 0x2F52u + i * 2u);
        lv += rd16(ram, 0x2F98u + i * 2u);
    }
    *out_ing = ing;
    *out_xp  = xp;
    *out_lv  = lv;
}

void SoeQol_OnReset(void) {
    SoeQol_CoopRestoreP1();
    s_qc.phase = 0;
    s_p2_prev_held = 0;
    s_p2_active = 0;
    s_prev_human_pad = 0;
    s_sprint_toggled = true;
    s_rumble.primed = false;
    s_rumble.pre_valid = false;
    s_rumble.pre_enemy_count = 0;
    s_rumble.spell_window_frames = 0;
    s_rumble.cd_boy_hit = 0;
    s_rumble.cd_dog_hit = 0;
    s_rumble.cd_spell_hit = 0;
    s_coop_hooks_installed = false;
    SoeQol_InstallHooks();
}

void SoeQol_Init(void) {
    SoeQol_LoadConfig();
    if (g_soe_qol.auto_sprint) {
        SoeCheats_SetInstantCharge(true);
    }
    SoeQol_OnReset();
}

void SoeQol_SetCoop2P(bool enable) {
    g_soe_qol.coop_2p = enable;
    if (!enable) SoeQol_CoopRestoreP1();
    else SoeQol_InstallHooks();
    SoeQol_SaveConfig();
}

void SoeQol_SetAutoSprint(bool enable) {
    g_soe_qol.auto_sprint = enable;
    s_sprint_toggled = true;
    /* Pairing Infinite Stamina with Auto-Sprint keeps running fluid without stalling. */
    SoeCheats_SetInstantCharge(enable);
    SoeQol_SaveConfig();
}

void SoeQol_SetFastCharge(int mode) {
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    g_soe_qol.fast_charge = mode;
    SoeQol_SaveConfig();
}

void SoeQol_SetQuickCastSlot1(int slot) {
    if (slot < -1 || slot > 8) slot = -1;
    g_soe_qol.quick_cast_slot1 = slot;
    SoeQol_SaveConfig();
}

void SoeQol_SetQuickCastSlot2(int slot) {
    if (slot < -1 || slot > 8) slot = -1;
    g_soe_qol.quick_cast_slot2 = slot;
    SoeQol_SaveConfig();
}

void SoeQol_SetHudWidget(bool enable) {
    g_soe_qol.hud_widget = enable;
    SoeQol_SaveConfig();
}

uint32_t SoeQol_FilterInput(uint32_t human_pad) {
    uint32_t pad = human_pad;
    uint32_t newly = pad & ~s_prev_human_pad;
    s_prev_human_pad = pad;

    if (!g_snes || !g_snes->ram) return pad;

    /* 1. Quick-Cast Alchemy shortcuts: L+X (Slot 1) and L+Y (Slot 2). */
    if (s_qc.phase == 0 && (pad & SNES_PAD_L)) {
        if (g_soe_qol.quick_cast_slot1 >= 0 && (newly & SNES_PAD_X)) {
            if (SoeQol_TriggerQuickCast(g_soe_qol.quick_cast_slot1)) {
                pad &= ~(SNES_PAD_L | SNES_PAD_X);
            }
        } else if (g_soe_qol.quick_cast_slot2 >= 0 && (newly & SNES_PAD_Y)) {
            if (SoeQol_TriggerQuickCast(g_soe_qol.quick_cast_slot2)) {
                pad &= ~(SNES_PAD_L | SNES_PAD_Y);
            }
        }
    }

    /* Advance active Quick-Cast sequence using native Ring Menu controls. */
    if (s_qc.phase > 0) {
        uint8_t *ram = g_snes->ram;
        bool boy_ring_open = (rd16(ram, 0x143Au) == 0x4E89u);
        uint32_t atk_btn = snes16_bit_to_runner(rd16(ram, 0x0B25u));
        if (atk_btn == 0) atk_btn = SNES_PAD_B;
        const uint32_t menu_mask = SNES_PAD_Y | SNES_PAD_X | SNES_PAD_A | SNES_PAD_B |
                                   SNES_PAD_L | SNES_PAD_R | SNES_PAD_UP | SNES_PAD_DOWN |
                                   SNES_PAD_LEFT | SNES_PAD_RIGHT;

        s_qc.timer++;
        if (s_qc.phase == 1) {
            /* Ensure Boy's Ring opens on Alchemy (0x0002) at our target spell cursor. */
            wr16(ram, 0x4F19u, 0x0002u);
            wr16(ram, 0x07EEu, s_qc.ring_idx);
            pad = (pad & ~menu_mask) | s_qc.open_btn;
            if (boy_ring_open || s_qc.timer >= 4) {
                s_qc.phase = 2;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 2) {
            /* Wait for Ring Menu open animation (~24-26f) to fully settle so
             * phase 3's B press always registers on the highlighted spell. */
            pad &= ~menu_mask;
            if (boy_ring_open && s_qc.timer >= 28) {
                s_qc.phase = 3;
                s_qc.timer = 0;
            } else if (s_qc.timer >= 52) {
                s_qc.phase = 0;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 3) {
            /* Confirm highlighted spell (B = action/cast in Secret of Evermore). */
            pad = (pad & ~menu_mask) | atk_btn;
            if (s_qc.timer >= 4) {
                s_qc.phase = 4;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 4) {
            /* Wait briefly: untargeted spells spend ingredients / grant XP right
             * away; targeted spells (Regrowth, Crush, Heal, ...) close the ring
             * and show the target-selection arrow until B is pressed once more. */
            pad &= ~menu_mask;
            uint32_t cur_ing = 0, cur_xp = 0, cur_lv = 0;
            SoeQol_SampleAlchemyTotals(ram, &cur_ing, &cur_xp, &cur_lv);
            if (cur_ing < s_qc.start_ing || cur_xp > s_qc.start_xp) {
                s_qc.phase = 0;
                s_qc.timer = 0;
            } else if (s_qc.timer >= 14) {
                s_qc.phase = 5;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 5) {
            /* Auto-confirm default target (Boy / nearest enemy) for targeted spells. */
            pad = (pad & ~menu_mask) | atk_btn;
            if (s_qc.timer >= 4) {
                s_qc.phase = 0;
                s_qc.timer = 0;
            }
        }
        return pad;
    }

    /* 2. Auto-Sprint (persistent Run/Walk toggle via Sprint button A). */
    if (g_soe_qol.auto_sprint && soe_in_active_gameplay(g_snes)) {
        const uint32_t dpad = SNES_PAD_UP | SNES_PAD_DOWN | SNES_PAD_LEFT | SNES_PAD_RIGHT;
        uint32_t sprint_btn = snes16_bit_to_runner(rd16(g_snes->ram, 0x0B23u));
        uint32_t atk_btn    = snes16_bit_to_runner(rd16(g_snes->ram, 0x0B25u));
        if (sprint_btn == 0) sprint_btn = SNES_PAD_A;
        if (atk_btn == 0)    atk_btn    = SNES_PAD_B;
        if (newly & sprint_btn) {
            s_sprint_toggled = !s_sprint_toggled;
        }
        pad &= ~sprint_btn;
        if (s_sprint_toggled && (pad & dpad) && !(pad & atk_btn)) {
            pad |= sprint_btn;
        }
    }

    return pad;
}

void SoeQol_BeforeFrame(Snes *snes) {
    if (!snes || !snes->ram) return;

    /* Safety net: ensure P1 pad is never left swapped across frame boundaries. */
    if (s_p2_swapped) SoeQol_CoopRestoreP1();

    /* Capture pre-frame rumble baseline AFTER SoeCheats_ApplyFrame() so Boy/Dog
     * hits and offensive Alchemy enemy hits are detected reliably even with
     * God Mode or 99 Ingredients cheats enabled. */
    if (snesrecomp_host_get_rumble_strength() > 0 && soe_in_gameplay(snes)) {
        const uint8_t *ram = snes->ram;
        uint16_t map_id = rd16(ram, 0x0ADBu);
        if (!s_rumble.primed || map_id != s_rumble.map_id) {
            s_rumble.primed              = true;
            s_rumble.pre_valid           = false;
            s_rumble.map_id              = map_id;
            s_rumble.spell_window_frames = 0;
        } else {
            s_rumble.pre_valid  = true;
            s_rumble.pre_boy_hp = rd16(ram, 0x4EB3u);
            s_rumble.pre_dog_hp = rd16(ram, 0x4F61u);
            uint32_t ing = 0;
            for (uint32_t a = 0x22FFu; a <= 0x2314u; ++a) ing += ram[a];
            s_rumble.pre_ing_sum = ing;
            for (uint32_t i = 0; i < 35u; ++i) {
                s_rumble.pre_formula_xp[i] = rd16(ram, 0x2F52u + i * 2u);
                s_rumble.pre_formula_lv[i] = rd16(ram, 0x2F98u + i * 2u);
            }
            /* Snapshot live enemies from the real $7E:3DDF entity linked list. */
            int ecount = 0;
            uint16_t ent = rd16(ram, 0x3DDFu);
            while (ent >= 0x3000u && ent < 0x5000u && ecount < SOE_RUMBLE_MAX_ENEMIES) {
                if (ent < 0x4E89u) {
                    bool dup = false;
                    for (int k = 0; k < ecount; ++k) {
                        if (s_rumble.pre_enemy_addr[k] == ent) { dup = true; break; }
                    }
                    if (dup) break;
                    s_rumble.pre_enemy_addr[ecount] = ent;
                    s_rumble.pre_enemy_hp[ecount]   = rd16(ram, (uint32_t)ent + 0x2Au);
                    ecount++;
                }
                uint16_t nxt = rd16(ram, (uint32_t)ent + 0x5Eu);
                if (nxt == ent) break;
                ent = nxt;
            }
            s_rumble.pre_enemy_count = ecount;
        }
    } else {
        s_rumble.primed              = false;
        s_rumble.pre_valid           = false;
        s_rumble.pre_enemy_count     = 0;
        s_rumble.spell_window_frames = 0;
    }

    /* Faster Weapon Charge (Off / 2x Speed / Instant Max).
     * Verified from $8F:CD91..CDBB (Boy) and $8F:CECC..CEEE (Dog):
     *   $0EB8 & 0x0800 = charging flag; $0EC6 & $0B25 = Attack held;
     *   Boy: $4EB7 gauge, $0A52 max cap (Lv1=0x800, Lv2=0xC00, Lv3=0x1000), $0A54 rate.
     *   Dog: $4F65 gauge, $0A9C max cap, $0A9E rate. */
    if (g_soe_qol.fast_charge > 0 && soe_in_active_gameplay(snes)) {
        uint8_t *ram = snes->ram;
        uint16_t flags = rd16(ram, 0x0EB8);
        uint16_t atk   = rd16(ram, 0x0B25);
        uint16_t joy1  = rd16(ram, 0x0EC6);
        if ((flags & 0x0800u) && (joy1 & atk)) {
            uint16_t active = rd16(ram, 0x0F42);
            if (active == 0x4E89u) {
                uint16_t cur = rd16(ram, 0x4EB7);
                uint16_t cap = rd16(ram, 0x0A52);
                if (cur >= 0x0400u && cap > 0x0400u && cap <= 0x1000u && cur < cap) {
                    if (g_soe_qol.fast_charge >= 2) {
                        wr16(ram, 0x4EB7, cap);
                    } else {
                        uint16_t rate = rd16(ram, 0x0A54);
                        uint16_t add  = (rate > 3u && rate < 0x100u) ? (uint16_t)(rate - 3u) : 7u;
                        uint32_t next = (uint32_t)cur + (uint32_t)add;
                        wr16(ram, 0x4EB7, next > cap ? cap : (uint16_t)next);
                    }
                }
            } else if (active == 0x4F37u) {
                uint16_t cur = rd16(ram, 0x4F65);
                uint16_t cap = rd16(ram, 0x0A9C);
                if (cur >= 0x0400u && cap > 0x0400u && cap <= 0x1000u && cur < cap) {
                    if (g_soe_qol.fast_charge >= 2) {
                        wr16(ram, 0x4F65, cap);
                    } else {
                        uint16_t rate = rd16(ram, 0x0A9E);
                        uint16_t add  = (rate > 3u && rate < 0x100u) ? (uint16_t)(rate - 3u) : 7u;
                        uint32_t next = (uint32_t)cur + (uint32_t)add;
                        wr16(ram, 0x4F65, next > cap ? cap : (uint16_t)next);
                    }
                }
            }
        }
    }
}

void SoeQol_AfterFrame(Snes *snes) {
    if (!snes || !snes->ram) return;

    /* Ensure P1 WRAM is restored even if a frame yielded early. */
    if (s_p2_swapped) SoeQol_CoopRestoreP1();

    /* Read-only HD Rumble watcher (zero WRAM writes; bit-exact safe). */
    if (snesrecomp_host_get_rumble_strength() <= 0 || !s_rumble.pre_valid || !soe_in_gameplay(snes)) {
        return;
    }

    const uint8_t *ram = snes->ram;
    uint16_t map_id = rd16(ram, 0x0ADBu);
    if (map_id != s_rumble.map_id) {
        s_rumble.map_id              = map_id;
        s_rumble.pre_valid           = false;
        s_rumble.pre_enemy_count     = 0;
        s_rumble.spell_window_frames = 0;
        return;
    }

    if (s_rumble.cd_boy_hit > 0)          s_rumble.cd_boy_hit--;
    if (s_rumble.cd_dog_hit > 0)          s_rumble.cd_dog_hit--;
    if (s_rumble.cd_spell_hit > 0)        s_rumble.cd_spell_hit--;
    if (s_rumble.spell_window_frames > 0) s_rumble.spell_window_frames--;

    /* Determine which physical controller owns Boy and which owns Dog.
     * In 1P mode both route to P1 (0). In 2P Co-op, each character rumbles
     * ONLY the controller currently piloting that character. */
    int boy_player = 0;
    int dog_player = 0;
    if (g_soe_qol.coop_2p) {
        bool dog_is_p1 = (rd16(ram, 0x0F42u) == 0x4F37u);
        boy_player = dog_is_p1 ? 1 : 0;
        dog_player = dog_is_p1 ? 0 : 1;
    }

    /* Detect offensive Alchemy spell cast to arm the enemy-hit impact window.
     * Never rumbles on cast itself — only waits for an enemy's HP to drop. */
    bool offensive_cast = false;
    bool any_formula_xp_changed = false;
    for (uint32_t i = 0; i < 35u; ++i) {
        uint16_t xp = rd16(ram, 0x2F52u + i * 2u);
        uint16_t lv = rd16(ram, 0x2F98u + i * 2u);
        if (xp != s_rumble.pre_formula_xp[i] || lv > s_rumble.pre_formula_lv[i]) {
            any_formula_xp_changed = true;
            if (SoeQol_IsOffensiveFormula(i)) {
                offensive_cast = true;
            }
        }
    }
    if (!any_formula_xp_changed) {
        /* Fallback for Lv9 maxed offensive spells (no XP change, only ingredients drop):
         * verify the selected Alchemy Ring formula is offensive so Lv9 heals never arm it. */
        uint32_t ing = 0;
        for (uint32_t a = 0x22FFu; a <= 0x2314u; ++a) ing += ram[a];
        if (ing < s_rumble.pre_ing_sum && SoeQol_IsSelectedRingFormulaOffensive(ram)) {
            offensive_cast = true;
        }
    }
    if (offensive_cast) {
        s_rumble.spell_window_frames = 200; /* ~3.3s covers Crush/Fireball/Nitro/Storm */
    }

    /* 1. Boy took damage -> rumble Boy's controller ONLY (independent cooldown) */
    uint16_t boy_hp = rd16(ram, 0x4EB3u);
    if (boy_hp < s_rumble.pre_boy_hp && s_rumble.pre_boy_hp <= 999u &&
        s_rumble.cd_boy_hit == 0) {
        uint16_t dmg = (uint16_t)(s_rumble.pre_boy_hp - boy_hp);
        float heavy = (dmg >= 25u) ? 0.95f : 0.80f;
        snesrecomp_host_trigger_rumble_player(boy_player, heavy, 0.62f, dmg >= 25u ? 210u : 150u);
        s_rumble.cd_boy_hit = 12;
    }

    /* 2. Dog took damage -> rumble Dog's controller ONLY (independent cooldown) */
    uint16_t dog_hp = rd16(ram, 0x4F61u);
    if (dog_hp < s_rumble.pre_dog_hp && s_rumble.pre_dog_hp <= 999u &&
        s_rumble.cd_dog_hit == 0) {
        uint16_t dmg = (uint16_t)(s_rumble.pre_dog_hp - dog_hp);
        float heavy = (dmg >= 25u) ? 0.90f : 0.72f;
        snesrecomp_host_trigger_rumble_player(dog_player, heavy, 0.55f, dmg >= 25u ? 195u : 140u);
        s_rumble.cd_dog_hit = 12;
    }

    /* 3. Offensive Alchemy spell actually hit a live enemy -> rumble Boy's controller ONLY */
    if (s_rumble.spell_window_frames > 0 && s_rumble.cd_spell_hit == 0 &&
        s_rumble.pre_enemy_count > 0) {
        bool enemy_hit = false;
        /* Walk the post-frame $7E:3DDF linked list to verify the enemy is still live
         * (prevents despawned/reallocated slots from causing false hits). */
        uint16_t cur_ent = rd16(ram, 0x3DDFu);
        int walked = 0;
        while (cur_ent >= 0x3000u && cur_ent < 0x5000u && walked < SOE_RUMBLE_MAX_ENEMIES) {
            if (cur_ent < 0x4E89u) {
                for (int i = 0; i < s_rumble.pre_enemy_count; ++i) {
                    if (s_rumble.pre_enemy_addr[i] == cur_ent) {
                        uint16_t pre_hp = s_rumble.pre_enemy_hp[i];
                        uint16_t hp     = rd16(ram, (uint32_t)cur_ent + 0x2Au);
                        if (pre_hp > 0 && pre_hp <= 30000u && hp < pre_hp) {
                            enemy_hit = true;
                        }
                        break;
                    }
                }
                if (enemy_hit) break;
            }
            uint16_t nxt = rd16(ram, (uint32_t)cur_ent + 0x5Eu);
            if (nxt == cur_ent) break;
            cur_ent = nxt;
            walked++;
        }
        if (enemy_hit) {
            snesrecomp_host_trigger_rumble_player(boy_player, 0.76f, 0.88f, 185u);
            s_rumble.cd_spell_hit = 18;
            /* Trim remaining window after first impact so single-hit spells rumble once
             * and subsequent melee hits cannot falsely trigger spell rumble, while still
             * covering staggered AoE hits (Nitro / Lightning Storm) within 0.4s. */
            if (s_rumble.spell_window_frames > 24u) {
                s_rumble.spell_window_frames = 24u;
            }
        }
    }
}

/* ── Read-Only Alchemy & Sniff-Spot Queries ──────────────────────────────── */
const char *SoeQol_GetFormulaName(uint8_t formula_id) {
    if (formula_id < 35u) return kFormulaNames[formula_id];
    return "Empty";
}

bool SoeQol_GetEquippedFormula(int equipped_slot, SoeFormulaInfo *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->name = "Empty";
    if (equipped_slot < 0 || equipped_slot > 8 || !g_snes || !g_snes->ram)
        return false;
    const uint8_t *ram = g_snes->ram;
    uint8_t raw = ram[0x0AD2u + (uint32_t)equipped_slot];
    if (raw == 0xFFu) return false;
    uint8_t id = (uint8_t)(raw >> 1);
    if (id >= 35u) return false;
    out->valid = true;
    out->id    = id;
    out->name  = kFormulaNames[id];
    out->level = rd16(ram, 0x2F98u + (uint32_t)id * 2u);
    out->exp   = rd16(ram, 0x2F52u + (uint32_t)id * 2u);
    return true;
}

static const char *ComputeCompassDir(int dx, int dy, int dist) {
    if (dist <= 22) return "HERE!";
    static const char *const kDirs[8] = { "E", "SE", "S", "SW", "W", "NW", "N", "NE" };
    double ang = atan2((double)dy, (double)dx); /* -pi..pi, 0=+X(E), +pi/2=+Y(S) */
    int sector = (int)floor((ang + 3.14159265358979323846 / 8.0) /
                            (3.14159265358979323846 / 4.0));
    sector = ((sector % 8) + 8) % 8;
    return kDirs[sector];
}

void SoeQol_GetHudData(SoeHudData *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->sniff_dir = "None";
    if (!g_snes || !g_snes->ram || !soe_hud_visible(g_snes)) return;

    const uint8_t *ram = g_snes->ram;
    out->in_gameplay = true;
    out->boy_hp      = rd16(ram, 0x4EB3);
    out->boy_max_hp  = rd16(ram, 0x0A35);
    out->dog_hp      = rd16(ram, 0x4F61);
    out->dog_max_hp  = rd16(ram, 0x0A7F);
    out->dog_is_p1   = (rd16(ram, 0x0F42) == 0x4F37u);

    if (g_soe_qol.quick_cast_slot1 >= 0)
        SoeQol_GetEquippedFormula(g_soe_qol.quick_cast_slot1, &out->active_qc1);
    if (g_soe_qol.quick_cast_slot2 >= 0)
        SoeQol_GetEquippedFormula(g_soe_qol.quick_cast_slot2, &out->active_qc2);
    for (int i = 0; i < 9; ++i) {
        if (SoeQol_GetEquippedFormula(i, &out->first_equipped)) break;
    }

    int dog_x = (int)(int16_t)rd16(ram, 0x4F51);
    int dog_y = (int)(int16_t)rd16(ram, 0x4F53);

    /* 1. Check Dog's active locked sniff target ($7E:1459 / $1453 / $1455). */
    if (rd16(ram, 0x1459) != 0) {
        int sx = (int)(int16_t)rd16(ram, 0x1453);
        int sy = (int)(int16_t)rd16(ram, 0x1455);
        int dx = sx - dog_x;
        int dy = sy - dog_y;
        int dist = (int)sqrt((double)dx * (double)dx + (double)dy * (double)dy);
        out->sniff_active  = true;
        out->sniff_locked  = true;
        out->sniff_dist_px = dist;
        out->sniff_dir     = ComputeCompassDir(dx, dy, dist);
        return;
    }

    /* 2. Scan nearby tiles (+/-12 tiles) in $7F:0000 for sniff-spot attribute
     * (verified at $8F:DD68..DD77: (attr & 0x0F00) == 0x0200). */
    uint16_t map_tw = rd16(ram, 0x08EE);
    uint16_t map_th = rd16(ram, 0x08F0);
    if (map_tw > 0 && map_tw <= 256u && map_th > 0 && map_th <= 256u &&
        (uint32_t)map_tw * (uint32_t)map_th * 2u <= 0x10000u) {
        const uint8_t *ram7f = ram + 0x10000u;
        int dtx = dog_x >> 4;
        int dty = dog_y >> 4;
        int x0 = dtx - 12; if (x0 < 0) x0 = 0;
        int x1 = dtx + 12; if (x1 >= (int)map_tw) x1 = (int)map_tw - 1;
        int y0 = dty - 12; if (y0 < 0) y0 = 0;
        int y1 = dty + 12; if (y1 >= (int)map_th) y1 = (int)map_th - 1;

        int best_d2 = 0x7FFFFFFF;
        int best_dx = 0, best_dy = 0;
        for (int ty = y0; ty <= y1; ++ty) {
            uint32_t row = (uint32_t)ty * (uint32_t)map_tw;
            for (int tx = x0; tx <= x1; ++tx) {
                uint16_t rec = rd16(ram7f, (row + (uint32_t)tx) * 2u);
                if (rec <= 0xFFF8u) {
                    uint16_t attr = rd16(ram7f, (uint32_t)rec + 4u);
                    if ((attr & 0x0F00u) == 0x0200u) {
                        int sx = tx * 16 + 8;
                        int sy = ty * 16 + 8;
                        int dx = sx - dog_x;
                        int dy = sy - dog_y;
                        int d2 = dx * dx + dy * dy;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best_dx = dx;
                            best_dy = dy;
                        }
                    }
                }
            }
        }
        if (best_d2 < 0x7FFFFFFF) {
            int dist = (int)sqrt((double)best_d2);
            out->sniff_active  = true;
            out->sniff_locked  = false;
            out->sniff_dist_px = dist;
            out->sniff_dir     = ComputeCompassDir(best_dx, best_dy, dist);
        }
    }
}
