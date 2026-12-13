#include "mod_runtime.h"
#include "soe_cheats.h"
#include "soe_widescreen.h"

static void soe_mods_reset(void) {
    SoeWidescreen_SetEnabled(false);
    SoeCheats_SetInstantCharge(false);
    SoeCheats_SetFastWeaponCharge(false);
    SoeCheats_SetFastWeaponSkill(false);
    SoeCheats_SetGodMode(false);
    SoeCheats_SetFastAlchemy(false);
    SoeCheats_SetMaxIngredients(false);
    SoeCheats_SetNoIngredientCost(false);
    SoeCheats_SetUnlockWeapons(false);
    SoeCheats_SetUnlockMagic(false);
    SoeCheats_SetUnlockArmor(false);
    SoeCheats_SetUnlockCollars(false);
    SoeCheats_SetMaxCurrency(false);
    SoeCheats_SetQuickLevelUp(false);
}

static void activate_widescreen(void) { SoeWidescreen_SetEnabled(true); }
static void activate_instant_charge(void) { SoeCheats_SetInstantCharge(true); }
static void activate_fast_weapon_charge(void) { SoeCheats_SetFastWeaponCharge(true); }
static void activate_fast_weapon_skill(void) { SoeCheats_SetFastWeaponSkill(true); }
static void activate_god_mode(void) { SoeCheats_SetGodMode(true); }
static void activate_fast_alchemy(void) { SoeCheats_SetFastAlchemy(true); }
static void activate_alchemy_mastery(void) { SoeCheats_SetMaxIngredients(true); }
static void activate_no_ingredient_cost(void) { SoeCheats_SetNoIngredientCost(true); }
static void activate_unlock_weapons(void) { SoeCheats_SetUnlockWeapons(true); }
static void activate_unlock_magic(void) { SoeCheats_SetUnlockMagic(true); }
static void activate_unlock_armor(void) { SoeCheats_SetUnlockArmor(true); }
static void activate_unlock_collars(void) { SoeCheats_SetUnlockCollars(true); }
static void activate_unlock_weapons_magic(void) {
    SoeCheats_SetUnlockWeapons(true);
    SoeCheats_SetUnlockMagic(true);
}
static void activate_max_currency(void) { SoeCheats_SetMaxCurrency(true); }
static void activate_quick_level_up(void) { SoeCheats_SetQuickLevelUp(true); }

SNES_MOD_CONSTRUCTOR(soe_register_mod_plugins) {
    (void)snes_mod_register_reset_callback(soe_mods_reset);
    (void)snes_mod_register_activation_plugin("soe.widescreen", activate_widescreen);
    (void)snes_mod_register_activation_plugin("soe.instant_charge", activate_instant_charge);
    (void)snes_mod_register_activation_plugin("soe.fast_weapon_charge", activate_fast_weapon_charge);
    (void)snes_mod_register_activation_plugin("soe.fast_weapon_skill", activate_fast_weapon_skill);
    (void)snes_mod_register_activation_plugin("soe.god_mode", activate_god_mode);
    (void)snes_mod_register_activation_plugin("soe.fast_alchemy", activate_fast_alchemy);
    (void)snes_mod_register_activation_plugin("soe.alchemy_mastery", activate_alchemy_mastery);
    (void)snes_mod_register_activation_plugin("soe.no_ingredient_cost", activate_no_ingredient_cost);
    (void)snes_mod_register_activation_plugin("soe.unlock_weapons", activate_unlock_weapons);
    (void)snes_mod_register_activation_plugin("soe.unlock_magic", activate_unlock_magic);
    (void)snes_mod_register_activation_plugin("soe.unlock_armor", activate_unlock_armor);
    (void)snes_mod_register_activation_plugin("soe.unlock_collars", activate_unlock_collars);
    (void)snes_mod_register_activation_plugin("soe.unlock_weapons_magic", activate_unlock_weapons_magic);
    (void)snes_mod_register_activation_plugin("soe.max_currency", activate_max_currency);
    (void)snes_mod_register_activation_plugin("soe.quick_level_up", activate_quick_level_up);
}
