#ifndef SOE_CHEATS_H
#define SOE_CHEATS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Snes;

typedef struct SoeCheatsConfig {
    bool instant_charge;       /* 100% attack & sprint stamina gauge */
    bool fast_weapon_charge;   /* Very fast weapon charging + fast stamina replenishment */
    bool fast_weapon_skill;    /* Keep weapon & dog attack skill XP at 0xFE (level up every hit) */
    bool god_mode;             /* Maintain full Boy & Dog HP */
    bool fast_alchemy;         /* Keep alchemy formula exp at 99 (level up every cast) */
    bool max_ingredients;      /* 99 of all 22 Alchemy ingredients */
    bool no_ingredient_cost;   /* Casting alchemy does not decrease ingredient counts */
    bool unlock_all_weapons;   /* Unlock all 14 weapons */
    bool unlock_all_magic;     /* Unlock all 35 Alchemy formulas */
    bool unlock_all_armor;     /* Unlock all 36 Boy armors (vests, helms, gauntlets) */
    bool unlock_all_collars;   /* Unlock all 4 Dog collars */
    bool max_currency;         /* 999,999 Talons, Jewels, Gold, Credits */
    bool quick_level_up;       /* 1 XP away from next level for Boy & Dog */
} SoeCheatsConfig;

extern SoeCheatsConfig g_soe_cheats;

void SoeCheats_Init(void);
void SoeCheats_OnReset(void);
void SoeCheats_ApplyFrame(struct Snes *snes);
void SoeCheats_SetInstantCharge(bool enable);
void SoeCheats_SetFastWeaponCharge(bool enable);
void SoeCheats_SetFastWeaponSkill(bool enable);
void SoeCheats_SetGodMode(bool enable);
void SoeCheats_SetFastAlchemy(bool enable);
void SoeCheats_SetMaxIngredients(bool enable);
void SoeCheats_SetNoIngredientCost(bool enable);
void SoeCheats_SetUnlockWeapons(bool enable);
void SoeCheats_SetUnlockMagic(bool enable);
void SoeCheats_SetUnlockArmor(bool enable);
void SoeCheats_SetUnlockCollars(bool enable);
void SoeCheats_SetMaxCurrency(bool enable);
void SoeCheats_SetQuickLevelUp(bool enable);

#ifdef __cplusplus
}
#endif

#endif /* SOE_CHEATS_H */
