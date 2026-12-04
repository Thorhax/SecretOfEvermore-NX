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

/* True only when player has free movement control (not in menu, ring, or cutscene). */
static bool soe_in_active_gameplay(const Snes *snes) {
    if (!soe_in_gameplay(snes)) return false;
    if (g_ppu && ((g_ppu->bgmode & 7) != 1 || (g_ppu->inidisp & 0x80) != 0))
        return false;
    const uint8_t *ram = snes->ram;
    if (rd16(ram, 0x0B4B) != 0) return false; /* cutscene / script lock */
    if (rd16(ram, 0x0BF8) != 0 || rd16(ram, 0x0BFA) != 0) return false; /* ring menu open */
    if (rd16(ram, 0x0B1E) != 0 || rd16(ram, 0x0B20) != 0) return false; /* ring cursor active */
    return true;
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

/* ── Quick-Cast Alchemy State Machine ────────────────────────────────────── */
typedef struct QuickCastState {
    int     phase;         /* 0=idle, 1=open ring, 2=wait ring open, 3=confirm cast, 4=wait close */
    int     slot;          /* equipped slot 0..8 */
    int     timer;
    bool    swapped;
    uint8_t orig_slot0;
    uint8_t orig_slotN;
} QuickCastState;

static QuickCastState s_qc = { 0 };
static uint32_t s_prev_human_pad = 0;

static void QuickCastRestoreSlots(void) {
    if (!s_qc.swapped || !g_snes || !g_snes->ram) {
        s_qc.swapped = false;
        return;
    }
    g_snes->ram[0x0AD2u] = s_qc.orig_slot0;
    g_snes->ram[0x0AD2u + (uint32_t)s_qc.slot] = s_qc.orig_slotN;
    s_qc.swapped = false;
}

bool SoeQol_TriggerQuickCast(int equipped_slot) {
    if (equipped_slot < 0 || equipped_slot > 8) return false;
    if (!g_snes || !g_snes->ram) return false;
    if (!soe_in_active_gameplay(g_snes)) return false;
    if (s_qc.phase != 0) return false;

    uint8_t val = g_snes->ram[0x0AD2u + (uint32_t)equipped_slot];
    if (val == 0xFFu || (val >> 1) >= 35u) return false;

    s_qc.slot = equipped_slot;
    s_qc.phase = 1;
    s_qc.timer = 0;
    s_qc.swapped = false;
    if (equipped_slot > 0) {
        s_qc.orig_slot0 = g_snes->ram[0x0AD2u];
        s_qc.orig_slotN = val;
        g_snes->ram[0x0AD2u] = val;
        g_snes->ram[0x0AD2u + (uint32_t)equipped_slot] = s_qc.orig_slot0;
        s_qc.swapped = true;
    }
    return true;
}

/* ── HD Rumble Read-Only State Watcher ───────────────────────────────────── */
typedef struct RumbleMonitor {
    bool     primed;
    uint16_t map_id;
    uint16_t boy_hp;
    uint16_t dog_hp;
    uint16_t boy_chg;
    uint16_t dog_chg;
    uint32_t cooldown_frames;
} RumbleMonitor;

static RumbleMonitor s_rumble = { 0 };

void SoeQol_OnReset(void) {
    SoeQol_CoopRestoreP1();
    QuickCastRestoreSlots();
    s_qc.phase = 0;
    s_p2_prev_held = 0;
    s_p2_active = 0;
    s_prev_human_pad = 0;
    s_rumble.primed = false;
    s_rumble.cooldown_frames = 0;
    s_coop_hooks_installed = false;
    SoeQol_InstallHooks();
}

void SoeQol_Init(void) {
    SoeQol_LoadConfig();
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
        const uint8_t *ram = g_snes->ram;
        bool ring_open = (rd16(ram, 0x0BF8) != 0 || rd16(ram, 0x0BFA) != 0);
        uint32_t atk_btn = snes16_bit_to_runner(rd16(ram, 0x0B25));
        if (atk_btn == 0) atk_btn = SNES_PAD_B;

        s_qc.timer++;
        if (s_qc.phase == 1) {
            /* Press Y to open Boy's Alchemy Ring (slot 0 is already our spell). */
            pad = (pad & ~(SNES_PAD_X | SNES_PAD_A | SNES_PAD_B)) | SNES_PAD_Y;
            if (s_qc.timer >= 3) {
                s_qc.phase = 2;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 2) {
            /* Wait for Ring Menu open animation to settle. */
            pad &= ~(SNES_PAD_Y | SNES_PAD_X | SNES_PAD_B | SNES_PAD_A);
            if ((ring_open && s_qc.timer >= 14) || s_qc.timer >= 24) {
                s_qc.phase = 3;
                s_qc.timer = 0;
            }
        } else if (s_qc.phase == 3) {
            /* Confirm slot 0 (B = action/cast in Secret of Evermore). */
            pad = (pad & ~(SNES_PAD_Y | SNES_PAD_X)) | atk_btn;
            if (s_qc.timer >= 3) {
                QuickCastRestoreSlots();
                s_qc.phase = 0;
                s_qc.timer = 0;
            }
        }
        return pad;
    }

    /* 2. Auto-Sprint: inject configured Sprint button ($0B23) while walking. */
    if (g_soe_qol.auto_sprint && soe_in_active_gameplay(g_snes)) {
        const uint32_t dpad = SNES_PAD_UP | SNES_PAD_DOWN | SNES_PAD_LEFT | SNES_PAD_RIGHT;
        uint32_t sprint_btn = snes16_bit_to_runner(rd16(g_snes->ram, 0x0B23));
        uint32_t atk_btn    = snes16_bit_to_runner(rd16(g_snes->ram, 0x0B25));
        if (sprint_btn == 0) sprint_btn = SNES_PAD_A;
        if (atk_btn == 0)    atk_btn    = SNES_PAD_B;
        if ((pad & dpad) && !(pad & atk_btn)) {
            /* Holding Sprint button manually toggles back to walk speed. */
            pad ^= sprint_btn;
        }
    }

    return pad;
}

void SoeQol_BeforeFrame(Snes *snes) {
    if (!snes || !snes->ram) return;

    /* Safety net: ensure P1 pad is never left swapped across frame boundaries. */
    if (s_p2_swapped) SoeQol_CoopRestoreP1();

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
    if (snesrecomp_host_get_rumble_strength() <= 0) {
        s_rumble.primed = false;
        return;
    }
    if (!soe_in_gameplay(snes)) {
        s_rumble.primed = false;
        return;
    }

    const uint8_t *ram = snes->ram;
    uint16_t map_id  = rd16(ram, 0x0ADB);
    uint16_t boy_hp  = rd16(ram, 0x4EB3);
    uint16_t dog_hp  = rd16(ram, 0x4F61);
    uint16_t boy_chg = rd16(ram, 0x4EB7);
    uint16_t dog_chg = rd16(ram, 0x4F65);

    if (s_rumble.cooldown_frames > 0) s_rumble.cooldown_frames--;

    if (!s_rumble.primed || map_id != s_rumble.map_id) {
        s_rumble.primed  = true;
        s_rumble.map_id  = map_id;
        s_rumble.boy_hp  = boy_hp;
        s_rumble.dog_hp  = dog_hp;
        s_rumble.boy_chg = boy_chg;
        s_rumble.dog_chg = dog_chg;
        return;
    }

    if (s_rumble.cooldown_frames == 0 && soe_in_active_gameplay(snes)) {
        /* 1. Boy took damage */
        if (boy_hp < s_rumble.boy_hp && s_rumble.boy_hp <= 999u) {
            uint16_t dmg = (uint16_t)(s_rumble.boy_hp - boy_hp);
            float heavy = (dmg >= 25u) ? 0.95f : 0.72f;
            snesrecomp_host_trigger_rumble(heavy, 0.55f, dmg >= 25u ? 200u : 140u);
            s_rumble.cooldown_frames = 8;
        }
        /* 2. Dog took damage */
        else if (dog_hp < s_rumble.dog_hp && s_rumble.dog_hp <= 999u) {
            snesrecomp_host_trigger_rumble(0.55f, 0.45f, 120u);
            s_rumble.cooldown_frames = 8;
        }
        /* 3. Charged weapon release (Lv1 >= 0x800, Lv2 >= 0xC00, Lv3 >= 0xF00) */
        else if (s_rumble.boy_chg >= 0x0780u && boy_chg < 0x0400u) {
            bool lv3 = (s_rumble.boy_chg >= 0x0F00u);
            snesrecomp_host_trigger_rumble(lv3 ? 0.95f : 0.68f, lv3 ? 0.70f : 0.42f, lv3 ? 170u : 115u);
            s_rumble.cooldown_frames = 6;
        } else if (s_rumble.dog_chg >= 0x0780u && dog_chg < 0x0400u) {
            snesrecomp_host_trigger_rumble(0.60f, 0.40f, 110u);
            s_rumble.cooldown_frames = 6;
        }
        /* 4. Normal weapon swing / Dog bite release */
        else if ((s_rumble.boy_chg >= 0x03E0u && boy_chg < 0x0180u) ||
                 (s_rumble.dog_chg >= 0x03E0u && dog_chg < 0x0180u)) {
            snesrecomp_host_trigger_rumble(0.24f, 0.30f, 55u);
            s_rumble.cooldown_frames = 5;
        }
    }

    s_rumble.boy_hp  = boy_hp;
    s_rumble.dog_hp  = dog_hp;
    s_rumble.boy_chg = boy_chg;
    s_rumble.dog_chg = dog_chg;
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
    if (!g_snes || !g_snes->ram || !soe_in_gameplay(g_snes)) return;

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
