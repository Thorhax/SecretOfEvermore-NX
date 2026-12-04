#ifndef SOE_QOL_H
#define SOE_QOL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Snes;

typedef struct SoeQolConfig {
    bool coop_2p;          /* Player 2 controls inactive companion (Dog by default) */
    bool auto_sprint;      /* Hold D-pad to sprint automatically (hold Sprint btn to walk) */
    int  fast_charge;      /* 0=Off, 1=2x Speed, 2=Instant Max */
    int  quick_cast_slot1; /* -1=Off, 0..8 = Equipped Alchemy slot (L+X) */
    int  quick_cast_slot2; /* -1=Off, 0..8 = Equipped Alchemy slot (L+Y) */
    bool hud_widget;       /* Compact Alchemy & Sniff-Spot HUD Widget */
} SoeQolConfig;

typedef struct SoeFormulaInfo {
    bool        valid;
    uint8_t     id;        /* 0..34 */
    const char *name;
    uint16_t    level;     /* 0..9 */
    uint16_t    exp;       /* 0..99 */
} SoeFormulaInfo;

typedef struct SoeHudData {
    bool           in_gameplay;
    SoeFormulaInfo active_qc1;
    SoeFormulaInfo active_qc2;
    SoeFormulaInfo first_equipped;
    bool           sniff_active;   /* true if locked or nearby sniff spot found */
    bool           sniff_locked;   /* true if Dog's nose locked ($1459 != 0) */
    int            sniff_dist_px;  /* distance in pixels from Dog */
    const char    *sniff_dir;      /* "HERE!", "N", "NE", ..., or "None" */
    uint16_t       boy_hp, boy_max_hp;
    uint16_t       dog_hp, dog_max_hp;
    bool           dog_is_p1;      /* true if P1 currently controls Dog */
} SoeHudData;

extern SoeQolConfig g_soe_qol;

void SoeQol_Init(void);
void SoeQol_SaveConfig(void);
void SoeQol_InstallHooks(void);
void SoeQol_OnReset(void);

/* Setters (persist to soe_qol.ini). */
void SoeQol_SetCoop2P(bool enable);
void SoeQol_SetAutoSprint(bool enable);
void SoeQol_SetFastCharge(int mode);
void SoeQol_SetQuickCastSlot1(int slot);
void SoeQol_SetQuickCastSlot2(int slot);
void SoeQol_SetHudWidget(bool enable);

/* One-shot Quick-Cast trigger for equipped slot 0..8 (e.g. from Quick Menu or L+X / L+Y). */
bool SoeQol_TriggerQuickCast(int equipped_slot);

/* Input filter called from overlay_filter_input (handles Auto-Sprint & L+X/L+Y Quick-Cast). */
uint32_t SoeQol_FilterInput(uint32_t human_pad);

/* Per-frame lifecycle hooks called around RtlRunFrame. */
void SoeQol_BeforeFrame(struct Snes *snes);
void SoeQol_AfterFrame(struct Snes *snes);

/* Read-only queries for Quick Menu & Compact HUD Widget. */
const char *SoeQol_GetFormulaName(uint8_t formula_id);
bool SoeQol_GetEquippedFormula(int equipped_slot, SoeFormulaInfo *out);
void SoeQol_GetHudData(SoeHudData *out);

#ifdef __cplusplus
}
#endif

#endif /* SOE_QOL_H */
