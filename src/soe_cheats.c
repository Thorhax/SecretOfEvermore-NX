#include "soe_cheats.h"

#include <string.h>

#include "snes/snes.h"

SoeCheatsConfig g_soe_cheats = {
    .instant_charge     = false,
    .fast_weapon_charge = false,
    .fast_weapon_skill  = false,
    .god_mode           = false,
    .fast_alchemy       = false,
    .max_ingredients    = false,
    .no_ingredient_cost = false,
    .unlock_all_weapons = false,
    .unlock_all_magic   = false,
    .unlock_all_armor   = false,
    .unlock_all_collars = false,
    .max_currency       = false,
    .quick_level_up     = false,
};

static bool    s_ing_baseline_valid = false;
static uint8_t s_ing_baseline[22];

static inline uint16_t rd_u16(const uint8_t *ram, uint32_t addr) {
    return (uint16_t)ram[addr] | ((uint16_t)ram[addr + 1] << 8);
}

static inline void wr_u16(uint8_t *ram, uint32_t addr, uint16_t v) {
    ram[addr]     = (uint8_t)(v & 0xFF);
    ram[addr + 1] = (uint8_t)(v >> 8);
}

static inline uint32_t rd_u32(const uint8_t *ram, uint32_t addr) {
    return (uint32_t)ram[addr] |
           ((uint32_t)ram[addr + 1] << 8) |
           ((uint32_t)ram[addr + 2] << 16) |
           ((uint32_t)ram[addr + 3] << 24);
}

static inline void wr_u32(uint8_t *ram, uint32_t addr, uint32_t v) {
    ram[addr]     = (uint8_t)(v & 0xFF);
    ram[addr + 1] = (uint8_t)((v >> 8) & 0xFF);
    ram[addr + 2] = (uint8_t)((v >> 16) & 0xFF);
    ram[addr + 3] = (uint8_t)((v >> 24) & 0xFF);
}

static inline void wr_u24(uint8_t *ram, uint32_t addr, uint32_t v) {
    ram[addr]     = (uint8_t)(v & 0xFF);
    ram[addr + 1] = (uint8_t)((v >> 8) & 0xFF);
    ram[addr + 2] = (uint8_t)((v >> 16) & 0xFF);
}

/* Only mutate gameplay WRAM once an actual game session is loaded (not on
 * cold boot, intro/title map 0x0061, or file select / naming screen). */
static bool soe_cheats_in_gameplay(const Snes *snes) {
    if (!snes || !snes->ram) return false;
    uint16_t map_id = rd_u16(snes->ram, 0x0ADB);
    if (map_id == 0x0061) return false;
    uint16_t boy_max = rd_u16(snes->ram, 0x0A35);
    if (boy_max == 0 || boy_max > 999) return false;
    return rd_u16(snes->ram, 0x4E89) != 0;
}

void SoeCheats_Init(void) {
    /* All cheats default to disabled; activated via Quick Menu or mod toggles. */
    s_ing_baseline_valid = false;
}

void SoeCheats_OnReset(void) {
    s_ing_baseline_valid = false;
}

void SoeCheats_SetInstantCharge(bool enable) { g_soe_cheats.instant_charge = enable; }
void SoeCheats_SetFastWeaponCharge(bool enable) { g_soe_cheats.fast_weapon_charge = enable; }
void SoeCheats_SetFastWeaponSkill(bool enable) { g_soe_cheats.fast_weapon_skill = enable; }
void SoeCheats_SetGodMode(bool enable) { g_soe_cheats.god_mode = enable; }
void SoeCheats_SetFastAlchemy(bool enable) { g_soe_cheats.fast_alchemy = enable; }
void SoeCheats_SetMaxIngredients(bool enable) { g_soe_cheats.max_ingredients = enable; }
void SoeCheats_SetNoIngredientCost(bool enable) {
    g_soe_cheats.no_ingredient_cost = enable;
    if (!enable) s_ing_baseline_valid = false;
}
void SoeCheats_SetUnlockWeapons(bool enable) { g_soe_cheats.unlock_all_weapons = enable; }
void SoeCheats_SetUnlockMagic(bool enable) { g_soe_cheats.unlock_all_magic = enable; }
void SoeCheats_SetUnlockArmor(bool enable) { g_soe_cheats.unlock_all_armor = enable; }
void SoeCheats_SetUnlockCollars(bool enable) { g_soe_cheats.unlock_all_collars = enable; }
void SoeCheats_SetMaxCurrency(bool enable) { g_soe_cheats.max_currency = enable; }
void SoeCheats_SetQuickLevelUp(bool enable) { g_soe_cheats.quick_level_up = enable; }

void SoeCheats_ApplyFrame(Snes *snes) {
    if (!soe_cheats_in_gameplay(snes)) {
        s_ing_baseline_valid = false;
        return;
    }
    uint8_t *ram = snes->ram;

    /* 1. Instant Weapon Stamina / 100% Attack Gauge
     * Entity +0x2E stores attack stamina in fixed-point where 0x0400 = 100%.
     * Boy entity base = $7E:4E89 -> $7E:4EB7; Dog base = $7E:4F37 -> $7E:4F65.
     * Only raise values below 0x0400 so holding Attack to charge Level 1-3 works. */
    if (g_soe_cheats.instant_charge) {
        if (rd_u16(ram, 0x4EB7) < 0x0400) {
            wr_u16(ram, 0x4EB7, 0x0400);
        }
        if (rd_u16(ram, 0x4F65) < 0x0400) {
            wr_u16(ram, 0x4F65, 0x0400);
        }
    }

    /* 1b. Fast Weapon Charge & Stamina Replenishment
     * Verified from $8F:CC4C..CC74 (stamina refill), $8F:CD91..CDBC (Boy charge),
     * $8F:CECC..CEEF (Dog charge), and $90:82A8..82D5 (sprint flag $0016 & $0008):
     *   - Fast Stamina Replenishment (0x0000..0x03FF): when alive and the game's
     *     own regen lock bits ($0016 & $0018: sprinting/action-locked) are clear,
     *     boosts gauge by +0x0048/frame up to 0x03FF so the game itself crosses
     *     0x0400 and triggers the authentic 100%-ready ping/flash (~0.18s refill).
     *   - Fast Weapon Power Charging (0x0400..cap): while holding Attack
     *     (entity +0x12 bit $0800 set, and Attack held for P1), boosts charge
     *     by +0x0048/frame (~9x normal speed, ~0.21s per charge tier) up to cap
     *     ($0A52 Boy / $0A9C Dog) so holding Attack behaves authentically and
     *     smoothly sweeps through Level 2 -> Level 3 just much faster. */
    if (g_soe_cheats.fast_weapon_charge &&
        rd_u16(ram, 0x0B4B) == 0 && rd_u16(ram, 0x143A) == 0) {
        const uint16_t active = rd_u16(ram, 0x0F42);
        const uint16_t atk    = rd_u16(ram, 0x0B25);
        const uint16_t joy1   = rd_u16(ram, 0x0EC6);
        const bool p1_atk_held = (atk != 0 && (joy1 & atk) != 0);

        /* Boy ($4E89): HP=$4EB3, +0x12=$4E9B, +0x16=$4E9F, gauge=$4EB7, cap=$0A52 */
        if (rd_u16(ram, 0x4EB3) > 0) {
            uint16_t cur = rd_u16(ram, 0x4EB7);
            if (cur < 0x0400u) {
                if ((rd_u16(ram, 0x4E9F) & 0x0018u) == 0u) {
                    uint32_t next = (uint32_t)cur + 0x0048u;
                    wr_u16(ram, 0x4EB7, next > 0x03FFu ? 0x03FFu : (uint16_t)next);
                }
            } else if ((rd_u16(ram, 0x4E9B) & 0x0800u) != 0u &&
                       (active != 0x4E89u || p1_atk_held)) {
                uint16_t cap = rd_u16(ram, 0x0A52);
                if (cap > 0x0400u && cap <= 0x1000u && cur < cap) {
                    uint32_t next = (uint32_t)cur + 0x0048u;
                    wr_u16(ram, 0x4EB7, next > cap ? cap : (uint16_t)next);
                }
            }
        }

        /* Dog ($4F37): HP=$4F61, +0x12=$4F49, +0x16=$4F4D, gauge=$4F65, cap=$0A9C */
        if (rd_u16(ram, 0x4F61) > 0) {
            uint16_t cur = rd_u16(ram, 0x4F65);
            if (cur < 0x0400u) {
                if ((rd_u16(ram, 0x4F4D) & 0x0018u) == 0u) {
                    uint32_t next = (uint32_t)cur + 0x0048u;
                    wr_u16(ram, 0x4F65, next > 0x03FFu ? 0x03FFu : (uint16_t)next);
                }
            } else if ((rd_u16(ram, 0x4F49) & 0x0800u) != 0u &&
                       (active != 0x4F37u || p1_atk_held)) {
                uint16_t cap = rd_u16(ram, 0x0A9C);
                if (cap > 0x0400u && cap <= 0x1000u && cur < cap) {
                    uint32_t next = (uint32_t)cur + 0x0048u;
                    wr_u16(ram, 0x4F65, next > cap ? cap : (uint16_t)next);
                }
            }
        }
    }

    /* 1c. Fast Weapon Skill Up (Boy 12 levelable weapons + Dog Attack Skill)
     * Verified at $8F:973E..9770 (Boy) and $8F:97C0..97E0 (Dog):
     *   $7E:0ADD..$7E:0AF5 (13 x u16; indices 1..12 = Bone Crusher..Laser Lance)
     *   $7E:0B07 (u16) = Dog Attack Skill
     *   High byte = skill level (1..3, initialized to 0x0100, max 0x0300).
     *   Low byte  = skill XP (0x00..0xFF; Boy adds +4 at Lv1, +2 at Lv2; Dog +2).
     * Keeping low byte at 0xFE makes every enemy hit authentically roll over to
     * the next level, trigger the "<Weapon>/Dog attack is now level N!" banner,
     * and update max charge caps ($0A52 / $0A9C). */
    if (g_soe_cheats.fast_weapon_skill) {
        for (uint32_t i = 0; i < 13u; ++i) {
            uint32_t addr = 0x0ADDu + i * 2u;
            uint16_t val  = rd_u16(ram, addr);
            if (val >= 0x0100u && val < 0x0300u && (val & 0x00FFu) < 0x00FEu) {
                wr_u16(ram, addr, (uint16_t)((val & 0xFF00u) | 0x00FEu));
            }
        }
        uint16_t dog_skill = rd_u16(ram, 0x0B07u);
        if (dog_skill >= 0x0100u && dog_skill < 0x0300u && (dog_skill & 0x00FFu) < 0x00FEu) {
            wr_u16(ram, 0x0B07u, (uint16_t)((dog_skill & 0xFF00u) | 0x00FEu));
        }
    }

    /* 2. God Mode (Maintain Full Boy & Dog HP)
     * Boy Current HP = $7E:4EB3, Boy Max HP = $7E:0A35 (verified at CF:8327..832A).
     * Dog Current HP = $7E:4F61, Dog Max HP = $7E:0A7F (verified at CF:850C..850F). */
    if (g_soe_cheats.god_mode) {
        uint16_t boy_max = rd_u16(ram, 0x0A35);
        if (boy_max > 0 && boy_max <= 999) {
            wr_u16(ram, 0x4EB3, boy_max);
        }
        uint16_t dog_max = rd_u16(ram, 0x0A7F);
        if (dog_max > 0 && dog_max <= 999) {
            wr_u16(ram, 0x4F61, dog_max);
        }
    }

    /* 3. 99 of All 22 Alchemy Ingredients ($7E:22FF..$7E:2314: Wax..Acorn) */
    if (g_soe_cheats.max_ingredients) {
        for (uint32_t a = 0x22FF; a <= 0x2314; ++a) {
            if (ram[a] < 99) ram[a] = 99;
        }
    }

    /* 3b. No Ingredient Usage (prevent Alchemy casts from decrementing counts)
     * Tracks a live per-ingredient high-water mark across $7E:22FF..$7E:2314
     * (reset on state load, reset, or File Select). Buying/sniffing still raises
     * counts normally, while casting restores any decrease on the next frame. */
    if (g_soe_cheats.no_ingredient_cost) {
        if (!s_ing_baseline_valid) {
            memcpy(s_ing_baseline, ram + 0x22FF, sizeof(s_ing_baseline));
            s_ing_baseline_valid = true;
        } else {
            for (uint32_t i = 0; i < 22u; ++i) {
                uint8_t cur = ram[0x22FFu + i];
                if (cur < s_ing_baseline[i]) {
                    ram[0x22FFu + i] = s_ing_baseline[i];
                } else {
                    s_ing_baseline[i] = cur;
                }
            }
        }
    }

    /* 4. Unlock All 14 Weapons ($7E:22DA..$7E:22DB bitmask 0x7FFE, bits 1..14) */
    if (g_soe_cheats.unlock_all_weapons) {
        ram[0x22DA] |= 0xFE;
        ram[0x22DB] |= 0x7F;
    }

    /* 4b. Unlock All Boy Armor ($7E:231D..$7E:2340: 12 Vests, 12 Helms, 12 Arms).
     * Verified at $8E:xxxx (LDX #$231D / LDA $7E231D,X). Only fills zero slots
     * so existing counts > 1 are preserved. */
    if (g_soe_cheats.unlock_all_armor) {
        for (uint32_t a = 0x231Du; a <= 0x2340u; ++a) {
            if (ram[a] == 0) ram[a] = 1;
        }
    }

    /* 4c. Unlock All 4 Dog Collars ($7E:2341..$7E:2344: Leather..Spot's Collar).
     * Verified at $8E:xxxx (LDX #$2341). */
    if (g_soe_cheats.unlock_all_collars) {
        for (uint32_t a = 0x2341u; a <= 0x2344u; ++a) {
            if (ram[a] == 0) ram[a] = 1;
        }
    }

    /* 5. Unlock All 35 Alchemy Formulas ($7E:2258..$7E:225C, bits 0..34).
     * Verified at D1:CC5E (LDX #$0023). Preserve top flag bits 3..7 of $225C,
     * and do NOT touch $0AD2..$0ADA (those are the 9 equipped formula slots). */
    if (g_soe_cheats.unlock_all_magic) {
        ram[0x2258] = 0xFF;
        ram[0x2259] = 0xFF;
        ram[0x225A] = 0xFF;
        ram[0x225B] = 0xFF;
        ram[0x225C] |= 0x07;
    }

    /* 6. Max Currency (999,999 = 0x0F423F in all 4 real 24-bit counters)
     * Verified at CD:A323..CD:A3B8:
     *   Talons = $0AC6, Jewels = $0AC9, Gold Coins = $0ACC, Credits = $0ACF. */
    if (g_soe_cheats.max_currency) {
        wr_u24(ram, 0x0AC6, 999999u);
        wr_u24(ram, 0x0AC9, 999999u);
        wr_u24(ram, 0x0ACC, 999999u);
        wr_u24(ram, 0x0ACF, 999999u);
    }

    /* 7. Quick Level Up
     * Verified at CF:8280..CF:8310:
     *   Boy: Level=$0A50 (<99), XP=$0A49 (u32), NextLevelXP=$4F1D (u32).
     *   Dog: Level=$0A9A (<99), XP=$0A93 (u32), NextLevelXP=$4FCB (u32).
     * Keep XP at NextLevelXP - 1 so every enemy defeated triggers an authentic
     * level-up with stat gains and HP refill. */
    if (g_soe_cheats.quick_level_up) {
        uint16_t boy_lv = rd_u16(ram, 0x0A50);
        uint32_t boy_next = rd_u32(ram, 0x4F1D);
        if (boy_lv > 0 && boy_lv < 99 && boy_next > 1 && boy_next < 0x01000000u) {
            uint32_t boy_xp = rd_u32(ram, 0x0A49);
            if (boy_xp < boy_next - 1u) {
                wr_u32(ram, 0x0A49, boy_next - 1u);
            }
        }
        uint16_t dog_lv = rd_u16(ram, 0x0A9A);
        uint32_t dog_next = rd_u32(ram, 0x4FCB);
        if (dog_lv > 0 && dog_lv < 99 && dog_next > 1 && dog_next < 0x01000000u) {
            uint32_t dog_xp = rd_u32(ram, 0x0A93);
            if (dog_xp < dog_next - 1u) {
                wr_u32(ram, 0x0A93, dog_next - 1u);
            }
        }
    }

    /* 8. Fast Alchemy Leveling
     * Verified at CD:C75D & CD:C789:
     *   $7E:2F98..$7E:2FDD (35 x u16) = Formula levels (0..9).
     *   $7E:2F52..$7E:2F97 (35 x u16) = Formula exp (0..99; >=100 triggers Lv+1).
     * Keeping exp at 99 for formulas below Lv 9 makes every cast level up by 1. */
    if (g_soe_cheats.fast_alchemy) {
        for (uint32_t i = 0; i < 35u; ++i) {
            uint16_t lv = rd_u16(ram, 0x2F98u + i * 2u);
            if (lv < 9u) {
                uint32_t exp_addr = 0x2F52u + i * 2u;
                if (rd_u16(ram, exp_addr) < 99u) {
                    wr_u16(ram, exp_addr, 99u);
                }
            }
        }
    }
}
