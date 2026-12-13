/*
 * Secret of Evermore — In-Game Quick Menu Overlay & Compact HUD Widget.
 *
 * Rendered directly onto the gameplay renderer (SDL2 SDL_Renderer on Switch;
 * SDL3 SDL_Renderer or OpenGL 3.3 on desktop) via Dear ImGui at native output
 * resolution (720p handheld / 1080p docked / desktop drawable size) with zero
 * per-frame cost when closed and HUD/FPS/toast are inactive.
 */

#include "soe_quick_menu.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "host_main.h"
#include "snes_overlay_draw.h"
#include "soe_cheats.h"
#include "soe_qol.h"
#include "soe_widescreen.h"

#include "desktop/sdl_compat.h"

#if defined(SOE_QUICK_MENU_SDLRENDERER2)
#define SOE_QUICK_MENU_HAS_IMGUI 1
#include "imgui.h"
#include "imgui_impl_sdlrenderer2.h"
#elif defined(RECOMP_LAUNCHER) && !defined(__ANDROID__) && !defined(__SWITCH__)
#define SOE_QUICK_MENU_HAS_IMGUI 1
#define SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3 1
#include "gl_core_3_1.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <vector>
#endif

namespace {

enum class Page {
    Main,
    SaveStates,
    Display,
    Audio,
    Controls,
    Cheats,
};

constexpr uint32_t kChordOpen      = SNES_PAD_SELECT | SNES_PAD_START; /* Minus + Plus */
constexpr uint32_t kChordSaveState = SNES_PAD_SELECT | SNES_PAD_R;     /* Select + R */

constexpr uint32_t kRepeatDelayMs  = 340;
constexpr uint32_t kRepeatRateMs   = 90;

constexpr int kCheatCount = 13;

const SnesDesktopHostOverlayApi *g_api = nullptr;

bool     g_visible = false;
uint32_t g_capture_mask = 0; /* per-button release guard (immune to stick drift) */
bool     g_show_fps = false;
Page     g_page = Page::Main;
int      g_selection = 0;
int      g_save_slot = 1; /* 0 = Auto (Exit), 1..10 = Manual slots */
bool     g_confirm_delete = false;

/* Slot status cache (0..10) refreshed whenever Save States page opens/saves/deletes. */
char     g_slot_labels[11][48];
bool     g_slot_occupied[11];

/* Input edge / auto-repeat tracking. */
uint32_t g_prev_pad = 0;
uint32_t g_held_nav_dir = 0;
uint32_t g_held_since_ms = 0;
uint32_t g_last_repeat_ms = 0;

/* Toast banner (top-center cyan pill). */
char     g_toast_text[128] = "";
uint32_t g_toast_until_ms = 0;

/* Touchscreen / mouse pointer hit-testing geometry (rebuilt each drawn frame). */
struct HitRow {
    float x0, y0, x1, y1;
    float value_x0;
    int   index;
    bool  is_cycler;
};
constexpr int kMaxHitRows = 32;
HitRow g_hit_rows[kMaxHitRows];
int    g_hit_row_count = 0;
float  g_panel_x0 = 0, g_panel_y0 = 0, g_panel_x1 = 0, g_panel_y1 = 0;
float  g_back_x0 = 0, g_back_y0 = 0, g_back_x1 = 0, g_back_y1 = 0;
bool   g_has_back_chip = false;
bool   g_pointer_down = false;
int    g_pointer_down_row = -1;

#if defined(SOE_QUICK_MENU_HAS_IMGUI)
ImGuiContext *g_qm_ctx = nullptr;
bool          g_qm_sdl_ready = false;
bool          g_qm_gl_ready = false;
uint32_t      g_last_draw_ms = 0;

/* Lazy-loaded active save-slot preview thumbnail (one GPU texture max). */
int           g_thumb_loaded_slot = -1;
int           g_thumb_w = 0;
int           g_thumb_h = 0;
bool          g_thumb_has_image = false;
SDL_Texture  *g_thumb_sdl_tex = nullptr;
#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
GLuint        g_thumb_gl_tex = 0;
SDL_Texture  *g_sdl3_font_tex = nullptr;
std::vector<SDL_FColor> g_sdl3_color_scratch;
#endif
#endif

char          g_spell_banner_text[96] = {};
uint32_t      g_spell_banner_until_ms = 0;

void ShowToast(const char *msg, uint32_t duration_ms = 2400) {
    std::snprintf(g_toast_text, sizeof(g_toast_text), "%s", msg ? msg : "");
    g_toast_until_ms = SDL_GetTicks() + duration_ms;
}

bool HasActiveToast(uint32_t now_ms) {
    return g_toast_text[0] != '\0' && (int32_t)(g_toast_until_ms - now_ms) > 0;
}

bool HasActiveSpellBanner(uint32_t now_ms) {
    return g_spell_banner_text[0] != '\0' && (int32_t)(g_spell_banner_until_ms - now_ms) > 0;
}

void SlotDisplayName(int slot, char *buf, size_t cap) {
    if (slot == 0) std::snprintf(buf, cap, "Auto (Exit)");
    else std::snprintf(buf, cap, "Slot %d", slot);
}

void RefreshSlotCache() {
    for (int s = 0; s <= 10; ++s) {
        if (g_api && g_api->slot_info) {
            g_slot_occupied[s] = g_api->slot_info(s, g_slot_labels[s], sizeof(g_slot_labels[s])) != 0;
        } else {
            std::snprintf(g_slot_labels[s], sizeof(g_slot_labels[s]), "Empty");
            g_slot_occupied[s] = false;
        }
    }
}

void InvalidateThumbCache() {
#if defined(SOE_QUICK_MENU_HAS_IMGUI)
    g_thumb_loaded_slot = -1;
    g_thumb_has_image = false;
    g_thumb_w = 0;
    g_thumb_h = 0;
#endif
}

void DestroySdlThumbTexture() {
#if defined(SOE_QUICK_MENU_HAS_IMGUI)
    if (g_thumb_sdl_tex) {
        SDL_DestroyTexture(g_thumb_sdl_tex);
        g_thumb_sdl_tex = nullptr;
    }
    InvalidateThumbCache();
#endif
}

void DestroyGlThumbTexture() {
#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    if (g_thumb_gl_tex) {
        glDeleteTextures(1, &g_thumb_gl_tex);
        g_thumb_gl_tex = 0;
    }
    InvalidateThumbCache();
#endif
}

#if defined(SOE_QUICK_MENU_HAS_IMGUI)
void EnsureSdlThumbLoaded(SDL_Renderer *ren) {
    if (!ren || !g_visible || g_page != Page::SaveStates) return;
    if (g_thumb_loaded_slot == g_save_slot) return;
    g_thumb_loaded_slot = g_save_slot;
    g_thumb_has_image = false;
    g_thumb_w = 0;
    g_thumb_h = 0;
    if (!g_api || !g_api->slot_thumbnail) return;
    static uint32_t s_thumb_rgba[512 * 128];
    int tw = 0, th = 0;
    if (!g_api->slot_thumbnail(g_save_slot, s_thumb_rgba, &tw, &th,
                               sizeof(s_thumb_rgba) / sizeof(s_thumb_rgba[0])) ||
        tw <= 0 || th <= 0) {
        return;
    }
    if (g_thumb_sdl_tex) {
        SDL_DestroyTexture(g_thumb_sdl_tex);
        g_thumb_sdl_tex = nullptr;
    }
    g_thumb_sdl_tex = SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, tw, th);
    if (!g_thumb_sdl_tex) return;
    SDL_UpdateTexture(g_thumb_sdl_tex, nullptr, s_thumb_rgba, tw * 4);
    SDL_SetTextureBlendMode(g_thumb_sdl_tex, SDL_BLENDMODE_NONE);
    snesrecomp_sdl_set_texture_linear(g_thumb_sdl_tex, true);
    g_thumb_w = tw;
    g_thumb_h = th;
    g_thumb_has_image = true;
}

#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
void EnsureGlThumbLoaded() {
    if (!g_visible || g_page != Page::SaveStates) return;
    if (g_thumb_loaded_slot == g_save_slot) return;
    g_thumb_loaded_slot = g_save_slot;
    g_thumb_has_image = false;
    g_thumb_w = 0;
    g_thumb_h = 0;
    if (!g_api || !g_api->slot_thumbnail) return;
    static uint32_t s_thumb_rgba[512 * 128];
    int tw = 0, th = 0;
    if (!g_api->slot_thumbnail(g_save_slot, s_thumb_rgba, &tw, &th,
                               sizeof(s_thumb_rgba) / sizeof(s_thumb_rgba[0])) ||
        tw <= 0 || th <= 0) {
        return;
    }
    if (!g_thumb_gl_tex) glGenTextures(1, &g_thumb_gl_tex);
    glBindTexture(GL_TEXTURE_2D, g_thumb_gl_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_thumb_rgba);
    g_thumb_w = tw;
    g_thumb_h = th;
    g_thumb_has_image = true;
}
#endif
#endif

void SetPage(Page p) {
    g_page = p;
    g_selection = 0;
    g_confirm_delete = false;
    if (p == Page::SaveStates) {
        RefreshSlotCache();
        InvalidateThumbCache();
    }
}

void OpenMenu(Page start_page) {
    SetPage(start_page);
    g_visible = true;
    g_prev_pad = 0xFFFFFFFFu;
    g_held_nav_dir = 0;
    g_pointer_down = false;
    g_pointer_down_row = -1;
}

void CloseMenu() {
    g_visible = false;
    g_confirm_delete = false;
    g_pointer_down = false;
    g_capture_mask = g_prev_pad | SNES_PAD_A | SNES_PAD_B | SNES_PAD_SELECT | SNES_PAD_START;
    g_held_nav_dir = 0;
}

/* Main page indices */
enum MainIdx {
    kMainResume = 0,
    kMainSaveStates,
    kMainDisplay,
    kMainAudio,
    kMainControls,
    kMainCheats,
    kMainRewind,
    kMainReset,
    kMainLauncher,
    kMainCount,
};

/* Save States page indices */
enum SaveIdx {
    kSaveSlot = 0,
    kSaveDoSave,
    kSaveDoLoad,
    kSaveDoDelete,
    kSaveAutoOnExit,
    kSaveRewind,
    kSaveBack,
    kSaveCount,
};

/* Display Options page indices */
enum DispIdx {
    kDispWidescreen = 0,
    kDispPrestream,
    kDispHudAnchor,
    kDispSoftMode7Horizon,
    kDispAspect,
    kDispIntegerScale,
    kDispScanlines,
    kDispFilter,
    kDispShowFps,
    kDispMenuTextSize,
    kDispHudWidget,
    kDispBack,
    kDispCount,
};

/* Audio & DSP page indices */
enum AudioIdx {
    kAudioVolume = 0,
    kAudioInterp,
    kAudioStereoWidth,
    kAudioBack,
    kAudioCount,
};

/* Gameplay & Controls page indices */
enum CtrlIdx {
    kCtrlCoop2P = 0,
    kCtrlRumble,
    kCtrlAutoSprint,
    kCtrlFastCharge,
    kCtrlQuickCast1,
    kCtrlQuickCast2,
    kCtrlCastNow,
    kCtrlFastForward,
    kCtrlFastForwardSpeed,
    kCtrlZrFastForward,
    kCtrlSelectShortcut,
    kCtrlBack,
    kCtrlCount,
};

int ItemCount() {
    switch (g_page) {
        case Page::Main:       return kMainCount;
        case Page::SaveStates: return kSaveCount;
        case Page::Display:    return kDispCount;
        case Page::Audio:      return kAudioCount;
        case Page::Controls:   return kCtrlCount;
        case Page::Cheats:     return kCheatCount + 1;
    }
    return 1;
}

const char *CheatName(int idx) {
    switch (idx) {
        case 0:  return "Infinite Stamina (Attack & Sprint)";
        case 1:  return "Fast Weapon Charge & Stamina";
        case 2:  return "Fast Weapon Skill Up (1 Hit)";
        case 3:  return "Full Health (God Mode)";
        case 4:  return "Fast Alchemy Leveling";
        case 5:  return "Learn All Alchemy Spells";
        case 6:  return "99 of Every Ingredient";
        case 7:  return "No Ingredient Usage (Free Casts)";
        case 8:  return "All Weapons";
        case 9:  return "All Armor (Vests, Helms, Arms)";
        case 10: return "All Dog Collars";
        case 11: return "Infinite Currency (999,999)";
        case 12: return "Quick Level Up (1 XP)";
        default: return "";
    }
}

bool CheatEnabled(int idx) {
    switch (idx) {
        case 0:  return g_soe_cheats.instant_charge;
        case 1:  return g_soe_cheats.fast_weapon_charge;
        case 2:  return g_soe_cheats.fast_weapon_skill;
        case 3:  return g_soe_cheats.god_mode;
        case 4:  return g_soe_cheats.fast_alchemy;
        case 5:  return g_soe_cheats.unlock_all_magic;
        case 6:  return g_soe_cheats.max_ingredients;
        case 7:  return g_soe_cheats.no_ingredient_cost;
        case 8:  return g_soe_cheats.unlock_all_weapons;
        case 9:  return g_soe_cheats.unlock_all_armor;
        case 10: return g_soe_cheats.unlock_all_collars;
        case 11: return g_soe_cheats.max_currency;
        case 12: return g_soe_cheats.quick_level_up;
        default: return false;
    }
}

void ToggleCheat(int idx) {
    switch (idx) {
        case 0:  SoeCheats_SetInstantCharge(!g_soe_cheats.instant_charge); break;
        case 1:  SoeCheats_SetFastWeaponCharge(!g_soe_cheats.fast_weapon_charge); break;
        case 2:  SoeCheats_SetFastWeaponSkill(!g_soe_cheats.fast_weapon_skill); break;
        case 3:  SoeCheats_SetGodMode(!g_soe_cheats.god_mode); break;
        case 4:  SoeCheats_SetFastAlchemy(!g_soe_cheats.fast_alchemy); break;
        case 5:  SoeCheats_SetUnlockMagic(!g_soe_cheats.unlock_all_magic); break;
        case 6:  SoeCheats_SetMaxIngredients(!g_soe_cheats.max_ingredients); break;
        case 7:  SoeCheats_SetNoIngredientCost(!g_soe_cheats.no_ingredient_cost); break;
        case 8:  SoeCheats_SetUnlockWeapons(!g_soe_cheats.unlock_all_weapons); break;
        case 9:  SoeCheats_SetUnlockArmor(!g_soe_cheats.unlock_all_armor); break;
        case 10: SoeCheats_SetUnlockCollars(!g_soe_cheats.unlock_all_collars); break;
        case 11: SoeCheats_SetMaxCurrency(!g_soe_cheats.max_currency); break;
        case 12: SoeCheats_SetQuickLevelUp(!g_soe_cheats.quick_level_up); break;
        default: break;
    }
}

int GetAspectChoice() {
    if (!g_api) return 0;
    if (g_api->get_ignore_aspect && g_api->get_ignore_aspect()) return 3;
    return g_api->get_display_aspect ? g_api->get_display_aspect() : 0;
}

const char *AspectLabel(int c) {
    if (g_soe_widescreen.enabled) {
        switch (c) {
            case 0: return "16:9 (CRT)";
            case 1: return "32:21 (1:1)";
            case 2: return "4:3 (Narrow)";
            case 3: return "Stretch";
            default: return "16:9 (CRT)";
        }
    }
    switch (c) {
        case 0: return "4:3 (CRT)";
        case 1: return "8:7 (1:1)";
        case 2: return "1:1 (Square)";
        case 3: return "Stretch";
        default: return "4:3 (CRT)";
    }
}

const char *ZrFastForwardLabel(int mode) {
    switch (mode) {
        case 1:  return "Hold ZR";
        case 2:  return "Toggle ZR";
        default: return "Off";
    }
}

void StepAspectChoice(int dir) {
    if (!g_api) return;
    int next = (GetAspectChoice() + dir + 4) % 4;
    if (next == 3) {
        if (g_api->set_ignore_aspect) g_api->set_ignore_aspect(1);
    } else {
        if (g_api->set_ignore_aspect) g_api->set_ignore_aspect(0);
        if (g_api->set_display_aspect) g_api->set_display_aspect(next);
    }
}

const char *ScanlinesLabel(int mode) {
    switch (mode) {
        case 1:  return "Light";
        case 2:  return "Medium";
        case 3:  return "Strong";
        default: return "Off";
    }
}

const char *AudioInterpLabel(int mode) {
    switch (mode) {
        case 1:  return "Linear";
        case 2:  return "Cubic";
        default: return "SNES Gaussian";
    }
}

const char *StereoWidthLabel(int w) {
    switch (w) {
        case 0:   return "Mono";
        case 60:  return "Narrow";
        case 140: return "Wide";
        default:  return "Normal";
    }
}

void StepStereoWidth(int dir) {
    if (!g_api || !g_api->get_stereo_width || !g_api->set_stereo_width) return;
    static const int kWidths[4] = { 0, 60, 100, 140 };
    int cur = g_api->get_stereo_width();
    int idx = 2;
    for (int i = 0; i < 4; ++i) if (kWidths[i] == cur) idx = i;
    idx = (idx + dir + 4) % 4;
    g_api->set_stereo_width(kWidths[idx]);
}

const char *RumbleLabel(int s) {
    switch (s) {
        case 1:  return "Light";
        case 2:  return "Strong";
        default: return "Off";
    }
}

const char *FastChargeLabel(int mode) {
    switch (mode) {
        case 1:  return "2x Speed";
        case 2:  return "Instant Max";
        default: return "Off";
    }
}

std::string QuickCastSlotLabel(int slot) {
    if (slot < 0) return "Off";
    SoeFormulaInfo fi;
    if (SoeQol_GetEquippedFormula(slot, &fi) && fi.valid) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "#%d %s (Lv%u)", slot + 1, fi.name, (unsigned)fi.level);
        return buf;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "#%d (Empty)", slot + 1);
    return buf;
}

int StepQuickCastSlot(int cur, int dir) {
    /* Cycle Off (-1) and equipped slots 0..8 (skip empty slots if any are equipped). */
    bool any_equipped = false;
    SoeFormulaInfo fi;
    for (int i = 0; i < 9; ++i) {
        if (SoeQol_GetEquippedFormula(i, &fi) && fi.valid) {
            any_equipped = true;
            break;
        }
    }
    for (int step = 0; step < 10; ++step) {
        int next = ((cur + 1 + dir + 10) % 10) - 1;
        cur = next;
        if (cur == -1 || !any_equipped) return cur;
        if (SoeQol_GetEquippedFormula(cur, &fi) && fi.valid) return cur;
    }
    return -1;
}

const char *FastForwardSpeedLabel(int speed) {
    switch (speed) {
        case 2:  return "2x";
        case 3:  return "3x";
        default: return "Max";
    }
}

void StepFastForwardSpeed(int dir) {
    if (!g_api || !g_api->get_fast_forward_speed || !g_api->set_fast_forward_speed) return;
    static const int kSpeeds[3] = { 2, 3, 0 };
    int cur = g_api->get_fast_forward_speed();
    int idx = (cur == 2) ? 0 : (cur == 3) ? 1 : 2;
    idx = (idx + dir + 3) % 3;
    g_api->set_fast_forward_speed(kSpeeds[idx]);
}

const char *SelectShortcutLabel(int mode) {
    switch (mode) {
#if defined(__SWITCH__)
        case 1:  return "ZL";
#else
        case 1:  return "ZL / L2";
#endif
        case 2:  return "L3 (Left Stick)";
        case 3:  return "R3 (Right Stick)";
        default: return "Off";
    }
}

void Back() {
    g_confirm_delete = false;
    if (g_page == Page::Main) CloseMenu();
    else SetPage(Page::Main);
}

void Activate(int dir /* -1 left, +1 right, 0 A/Enter/Tap */) {
    if (g_page != Page::SaveStates || g_selection != kSaveDoDelete) {
        g_confirm_delete = false;
    }
    switch (g_page) {
        case Page::Main:
            if (dir != 0) return;
            switch (g_selection) {
                case kMainResume:     CloseMenu(); break;
                case kMainSaveStates: SetPage(Page::SaveStates); break;
                case kMainDisplay:    SetPage(Page::Display); break;
                case kMainAudio:      SetPage(Page::Audio); break;
                case kMainControls:   SetPage(Page::Controls); break;
                case kMainCheats:     SetPage(Page::Cheats); break;
                case kMainRewind:
                    if (g_api && g_api->open_rewind && g_api->open_rewind()) {
                        CloseMenu();
                    } else {
                        ShowToast("Rewind is disabled in settings");
                    }
                    break;
                case kMainReset:
                    if (g_api && g_api->reset_game) {
                        g_api->reset_game();
                        ShowToast("Game reset");
                    }
                    CloseMenu();
                    break;
                case kMainLauncher:
                    if (g_api && g_api->request_quit_to_launcher) {
                        g_api->request_quit_to_launcher();
                    }
                    CloseMenu();
                    break;
            }
            break;

        case Page::SaveStates:
            if (g_selection == kSaveSlot) {
                int step = (dir == 0) ? 1 : dir;
                g_save_slot = (g_save_slot + step + 11) % 11; /* 0..10 */
                g_confirm_delete = false;
                InvalidateThumbCache();
                return;
            }
            if (g_selection == kSaveAutoOnExit) {
                if (g_api && g_api->get_autosave_on_exit && g_api->set_autosave_on_exit) {
                    g_api->set_autosave_on_exit(!g_api->get_autosave_on_exit());
                }
                return;
            }
            if (dir != 0) return;
            switch (g_selection) {
                case kSaveDoSave: {
                    char sname[32], msg[80];
                    SlotDisplayName(g_save_slot, sname, sizeof(sname));
                    if (g_api && g_api->save_state && g_api->save_state(g_save_slot)) {
                        RefreshSlotCache();
                        InvalidateThumbCache();
                        std::snprintf(msg, sizeof(msg), "Saved state to %s", sname);
                        ShowToast(msg);
                        CloseMenu();
                    } else {
                        ShowToast("Failed to save state");
                    }
                    break;
                }
                case kSaveDoLoad: {
                    char sname[32], msg[80];
                    SlotDisplayName(g_save_slot, sname, sizeof(sname));
                    if (g_api && g_api->load_state && g_api->load_state(g_save_slot)) {
                        std::snprintf(msg, sizeof(msg), "Loaded state from %s", sname);
                        ShowToast(msg);
                        CloseMenu();
                    } else {
                        std::snprintf(msg, sizeof(msg), "%s is empty", sname);
                        ShowToast(msg);
                    }
                    break;
                }
                case kSaveDoDelete: {
                    if (!g_slot_occupied[g_save_slot]) {
                        ShowToast("Slot is already empty");
                        g_confirm_delete = false;
                        break;
                    }
                    if (!g_confirm_delete) {
                        g_confirm_delete = true;
                        ShowToast("Press A / Tap again to confirm delete", 2600);
                    } else {
                        char sname[32], msg[80];
                        SlotDisplayName(g_save_slot, sname, sizeof(sname));
                        g_confirm_delete = false;
                        if (g_api && g_api->delete_slot && g_api->delete_slot(g_save_slot)) {
                            RefreshSlotCache();
                            InvalidateThumbCache();
                            std::snprintf(msg, sizeof(msg), "Deleted %s", sname);
                            ShowToast(msg);
                        } else {
                            ShowToast("Failed to delete slot");
                        }
                    }
                    break;
                }
                case kSaveRewind:
                    if (g_api && g_api->open_rewind && g_api->open_rewind()) {
                        CloseMenu();
                    } else {
                        ShowToast("Rewind is disabled in settings");
                    }
                    break;
                case kSaveBack:
                    SetPage(Page::Main);
                    break;
            }
            break;

        case Page::Display:
            switch (g_selection) {
                case kDispWidescreen: {
                    bool next = !g_soe_widescreen.enabled;
                    SoeWidescreen_SetEnabled(next);
                    snesrecomp_desktop_set_widescreen(next ? 1 : 0);
                    break;
                }
                case kDispPrestream:
                    SoeWidescreen_SetPrestreamTiles(!g_soe_widescreen.prestream_tiles);
                    break;
                case kDispHudAnchor:
                    SoeWidescreen_SetHudAnchored(!g_soe_widescreen.hud_anchored);
                    break;
                case kDispSoftMode7Horizon:
                    SoeWidescreen_SetSoftMode7Horizon(!g_soe_widescreen.soft_mode7_horizon);
                    break;
                case kDispAspect:
                    StepAspectChoice(dir < 0 ? -1 : 1);
                    break;
                case kDispIntegerScale:
                    if (g_api && g_api->get_integer_scale && g_api->set_integer_scale) {
                        g_api->set_integer_scale(!g_api->get_integer_scale());
                    }
                    break;
                case kDispScanlines:
                    if (g_api && g_api->get_scanlines && g_api->set_scanlines) {
                        int cur = g_api->get_scanlines();
                        g_api->set_scanlines((cur + (dir < 0 ? -1 : 1) + 4) % 4);
                    }
                    break;
                case kDispFilter:
                    if (g_api && g_api->get_linear_filtering && g_api->set_linear_filtering) {
                        g_api->set_linear_filtering(!g_api->get_linear_filtering());
                    }
                    break;
                case kDispShowFps:
                    g_show_fps = !g_show_fps;
                    if (g_api && g_api->set_show_fps) g_api->set_show_fps(g_show_fps ? 1 : 0);
                    break;
                case kDispMenuTextSize:
                    if (g_api && g_api->get_qm_large_text && g_api->set_qm_large_text) {
                        g_api->set_qm_large_text(!g_api->get_qm_large_text());
                    }
                    break;
                case kDispHudWidget:
                    SoeQol_SetHudWidget(!g_soe_qol.hud_widget);
                    break;
                case kDispBack:
                    if (dir == 0) SetPage(Page::Main);
                    break;
            }
            break;

        case Page::Audio:
            switch (g_selection) {
                case kAudioVolume:
                    if (g_api && g_api->get_volume && g_api->set_volume) {
                        int cur = g_api->get_volume();
                        int delta = (dir < 0) ? -5 : 5;
                        int next = std::clamp(cur + delta, 0, 100);
                        if (dir == 0 && cur >= 100) next = 0;
                        g_api->set_volume(next);
                    }
                    break;
                case kAudioInterp:
                    if (g_api && g_api->get_audio_interp && g_api->set_audio_interp) {
                        int cur = g_api->get_audio_interp();
                        g_api->set_audio_interp((cur + (dir < 0 ? -1 : 1) + 3) % 3);
                    }
                    break;
                case kAudioStereoWidth:
                    StepStereoWidth(dir < 0 ? -1 : 1);
                    break;
                case kAudioBack:
                    if (dir == 0) SetPage(Page::Main);
                    break;
            }
            break;

        case Page::Controls:
            switch (g_selection) {
                case kCtrlCoop2P: {
                    bool next = !g_soe_qol.coop_2p;
                    SoeQol_SetCoop2P(next);
                    ShowToast(next ? "2P Co-op ON (P2 controls Dog)" : "2P Co-op OFF (Dog AI)");
                    break;
                }
                case kCtrlRumble:
                    if (g_api && g_api->get_rumble_strength && g_api->set_rumble_strength) {
                        int cur = g_api->get_rumble_strength();
                        g_api->set_rumble_strength((cur + (dir < 0 ? -1 : 1) + 3) % 3);
                    }
                    break;
                case kCtrlAutoSprint: {
                    bool next = !g_soe_qol.auto_sprint;
                    SoeQol_SetAutoSprint(next);
                    ShowToast(next
                        ? "Auto-Sprint ON (+ Infinite Stamina) — tap A for Walk/Run"
                        : "Auto-Sprint OFF (Infinite Stamina OFF)");
                    break;
                }
                case kCtrlFastCharge: {
                    int next = (g_soe_qol.fast_charge + (dir < 0 ? -1 : 1) + 3) % 3;
                    SoeQol_SetFastCharge(next);
                    break;
                }
                case kCtrlQuickCast1:
                    SoeQol_SetQuickCastSlot1(StepQuickCastSlot(g_soe_qol.quick_cast_slot1, dir < 0 ? -1 : 1));
                    break;
                case kCtrlQuickCast2:
                    SoeQol_SetQuickCastSlot2(StepQuickCastSlot(g_soe_qol.quick_cast_slot2, dir < 0 ? -1 : 1));
                    break;
                case kCtrlCastNow:
                    if (dir == 0) {
                        int slot = (g_soe_qol.quick_cast_slot1 >= 0) ? g_soe_qol.quick_cast_slot1 : 0;
                        if (SoeQol_TriggerQuickCast(slot)) {
                            SoeFormulaInfo fi;
                            char msg[80];
                            if (SoeQol_GetEquippedFormula(slot, &fi) && fi.valid)
                                std::snprintf(msg, sizeof(msg), "Quick-Casting %s...", fi.name);
                            else
                                std::snprintf(msg, sizeof(msg), "Quick-Casting Alchemy...");
                            ShowToast(msg, 1800);
                            CloseMenu();
                        } else {
                            ShowToast("Enter active gameplay with Alchemy equipped");
                        }
                    }
                    break;
                case kCtrlFastForward:
                    if (g_api && g_api->get_fast_forward && g_api->set_fast_forward) {
                        int next = !g_api->get_fast_forward();
                        g_api->set_fast_forward(next);
                        ShowToast(next ? "Fast-Forward Enabled" : "Fast-Forward Disabled");
                    }
                    break;
                case kCtrlFastForwardSpeed:
                    StepFastForwardSpeed(dir < 0 ? -1 : 1);
                    break;
                case kCtrlZrFastForward:
                    if (g_api && g_api->get_zr_fast_forward && g_api->set_zr_fast_forward) {
                        int cur = g_api->get_zr_fast_forward();
                        if (cur < 0 || cur > 2) cur = 1;
                        g_api->set_zr_fast_forward((cur + (dir < 0 ? -1 : 1) + 3) % 3);
                    }
                    break;
                case kCtrlSelectShortcut:
                    if (g_api && g_api->get_select_shortcut && g_api->set_select_shortcut) {
                        int cur = g_api->get_select_shortcut();
                        g_api->set_select_shortcut((cur + (dir < 0 ? -1 : 1) + 4) % 4);
                    }
                    break;
                case kCtrlBack:
                    if (dir == 0) SetPage(Page::Main);
                    break;
            }
            break;

        case Page::Cheats:
            if (g_selection == kCheatCount) {
                if (dir == 0) SetPage(Page::Main);
            } else {
                ToggleCheat(g_selection);
            }
            break;
    }
}

#if defined(SOE_QUICK_MENU_HAS_IMGUI)

void CenteredText(std::string_view text) {
    const float width = ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), (ImGui::GetWindowWidth() - width) * 0.5f));
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
}

void RecordHitRow(const ImVec2 &p0, const ImVec2 &p1, float value_x0, int index, bool is_cycler) {
    if (g_hit_row_count >= kMaxHitRows) return;
    g_hit_rows[g_hit_row_count++] = HitRow{
        p0.x, p0.y, p1.x, p1.y, value_x0, index, is_cycler
    };
}

void Row(const std::string &label, int index, float height) {
    const bool selected = (g_selection == index);
    ImVec2 sp0 = ImGui::GetCursorScreenPos();
    ImGui::Selectable((label + "##qm_row" + std::to_string(index)).c_str(),
                      selected, ImGuiSelectableFlags_None, {0.0f, height});
    ImVec2 sp1 = ImGui::GetItemRectMax();
    RecordHitRow(sp0, sp1, sp1.x, index, false);
    if (selected) ImGui::SetScrollHereY(0.5f);
}

void RowSetting(const char *name, const std::string &value, int index, float height) {
    const bool selected = (g_selection == index);
    ImVec2 pos = ImGui::GetCursorPos();
    ImVec2 sp0 = ImGui::GetCursorScreenPos();
    ImGui::Selectable((std::string("##qm_set") + std::to_string(index)).c_str(),
                      selected, ImGuiSelectableFlags_None, {0.0f, height});
    ImVec2 sp1 = ImGui::GetItemRectMax();
    if (selected) ImGui::SetScrollHereY(0.5f);

    float text_y = pos.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
    ImGui::SetCursorPos({pos.x + 12.0f, text_y});
    ImGui::TextUnformatted(name);

    float vw = ImGui::CalcTextSize(value.c_str()).x;
    float vx = ImGui::GetWindowContentRegionMax().x - vw - 12.0f;
    ImGui::SetCursorPos({vx, text_y});
    ImGui::TextUnformatted(value.c_str());

    bool is_cycler = (value.size() >= 2 && value.front() == '<' && value.back() == '>');
    float val_screen_x0 = sp1.x - vw - 24.0f;
    RecordHitRow(sp0, sp1, val_screen_x0, index, is_cycler);

    ImGui::SetCursorPos({pos.x, pos.y + height + ImGui::GetStyle().ItemSpacing.y});
}

void DrawCompactHudWidget(ImDrawList *fg, ImFont *font, const ImGuiIO &io, float scale) {
    if (!g_soe_qol.hud_widget) return;
    SoeHudData hud;
    SoeQol_GetHudData(&hud);
    if (!hud.in_gameplay) return;

    const float ts = std::clamp(22.0f * scale, 16.0f, 30.0f);
    char line1[96] = "";
    char line2[96] = "";

    if (hud.active_qc1.valid && hud.active_qc2.valid) {
        std::snprintf(line1, sizeof(line1), "L+X %s Lv%u  |  L+Y %s Lv%u",
                      hud.active_qc1.name, (unsigned)hud.active_qc1.level,
                      hud.active_qc2.name, (unsigned)hud.active_qc2.level);
    } else if (hud.active_qc1.valid) {
        std::snprintf(line1, sizeof(line1), "L+X: %s  Lv.%u (%u%%)",
                      hud.active_qc1.name, (unsigned)hud.active_qc1.level, (unsigned)hud.active_qc1.exp);
    } else if (hud.active_qc2.valid) {
        std::snprintf(line1, sizeof(line1), "L+Y: %s  Lv.%u (%u%%)",
                      hud.active_qc2.name, (unsigned)hud.active_qc2.level, (unsigned)hud.active_qc2.exp);
    } else if (hud.first_equipped.valid) {
        std::snprintf(line1, sizeof(line1), "Alch: %s  Lv.%u (%u%%)",
                      hud.first_equipped.name, (unsigned)hud.first_equipped.level,
                      (unsigned)hud.first_equipped.exp);
    } else {
        std::snprintf(line1, sizeof(line1), "Alch: None equipped");
    }

    if (hud.sniff_active) {
        if (hud.sniff_dist_px <= 22)
            std::snprintf(line2, sizeof(line2), "Sniff Spot: HERE!%s",
                          g_soe_qol.coop_2p ? "  [2P]" : "");
        else
            std::snprintf(line2, sizeof(line2), "Sniff Spot: %s (%d px)%s",
                          hud.sniff_dir, hud.sniff_dist_px,
                          g_soe_qol.coop_2p ? "  [2P]" : "");
    } else {
        std::snprintf(line2, sizeof(line2), "Sniff Spot: None nearby%s",
                      g_soe_qol.coop_2p ? "  [2P]" : "");
    }

    ImVec2 s1 = font->CalcTextSizeA(ts, 1e9f, 0.0f, line1);
    ImVec2 s2 = font->CalcTextSizeA(ts, 1e9f, 0.0f, line2);
    float pad_x = 12.0f * scale;
    float pad_y = 7.0f * scale;
    float gap_y = 4.0f * scale;
    float box_w = std::max(s1.x, s2.x) + pad_x * 2.0f;
    float box_h = s1.y + s2.y + gap_y + pad_y * 2.0f;

    ImVec2 p1{io.DisplaySize.x - 14.0f * scale, 12.0f * scale + box_h};
    ImVec2 p0{p1.x - box_w, 12.0f * scale};
    fg->AddRectFilled(p0, p1, IM_COL32(7, 28, 44, 210), 8.0f * scale);
    fg->AddRect(p0, p1, IM_COL32(71, 190, 235, 220), 8.0f * scale, 0, 1.5f * scale);
    fg->AddText(font, ts, {p0.x + pad_x, p0.y + pad_y}, IM_COL32(180, 240, 255, 255), line1);
    ImU32 sniff_col = hud.sniff_active
        ? (hud.sniff_dist_px <= 22 ? IM_COL32(120, 255, 150, 255) : IM_COL32(255, 220, 115, 255))
        : IM_COL32(150, 185, 200, 215);
    fg->AddText(font, ts, {p0.x + pad_x, p0.y + pad_y + s1.y + gap_y}, sniff_col, line2);
}

void DrawMainPage(float row) {
    RowSetting("Resume Game", "", kMainResume, row);
    RowSetting("Save States", ">", kMainSaveStates, row);
    RowSetting("Display Options", ">", kMainDisplay, row);
    RowSetting("Audio & DSP", ">", kMainAudio, row);
    RowSetting("Gameplay & Controls", g_soe_qol.coop_2p ? "2P ON  >" : ">", kMainControls, row);
    RowSetting("Cheats & Enhancements", ">", kMainCheats, row);
    RowSetting("Rewind Filmstrip", ">", kMainRewind, row);
    RowSetting("Reset Game", "", kMainReset, row);
    RowSetting("Return to Launcher", "", kMainLauncher, row);
}

void DrawSaveStatesPage(float row, float scale, ImTextureID thumb_tex) {
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float avail_h = ImGui::GetContentRegionAvail().y;
    const float gap = 18.0f * scale;
    const float right_w = std::clamp(avail_w * 0.36f, 240.0f, 440.0f);
    const float left_w = std::max(260.0f, avail_w - right_w - gap);

    ImGui::BeginChild("SaveStatesLeft", {left_w, avail_h}, false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
    char sname[32], slot_val[64], save_lbl[64], load_lbl[64], del_lbl[64];
    SlotDisplayName(g_save_slot, sname, sizeof(sname));
    std::snprintf(slot_val, sizeof(slot_val), "<  %s  >", sname);
    RowSetting("Active Slot", slot_val, kSaveSlot, row);

    std::snprintf(save_lbl, sizeof(save_lbl), "Save to %s", sname);
    std::snprintf(load_lbl, sizeof(load_lbl), "Load from %s", sname);
    std::snprintf(del_lbl, sizeof(del_lbl), "%s",
                  g_confirm_delete ? "Confirm Delete Slot?" : "Delete Slot");
    RowSetting(save_lbl, "", kSaveDoSave, row);

    if (!g_slot_occupied[g_save_slot])
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 165, 180, 175));
    RowSetting(load_lbl, g_slot_occupied[g_save_slot] ? "Ready" : "Empty", kSaveDoLoad, row);
    if (!g_slot_occupied[g_save_slot])
        ImGui::PopStyleColor();

    if (g_confirm_delete)
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 130, 120, 255));
    else if (!g_slot_occupied[g_save_slot])
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 165, 180, 175));
    RowSetting(del_lbl, g_confirm_delete ? "CONFIRM" : (g_slot_occupied[g_save_slot] ? "" : "Empty"),
               kSaveDoDelete, row);
    if (g_confirm_delete || !g_slot_occupied[g_save_slot])
        ImGui::PopStyleColor();

    const bool auto_exit = (g_api && g_api->get_autosave_on_exit)
        ? (g_api->get_autosave_on_exit() != 0) : true;
    RowSetting("Auto-Save on Exit",
               std::string("<  ") + (auto_exit ? "Enabled" : "Disabled") + "  >",
               kSaveAutoOnExit, row);
    RowSetting("Open Rewind Filmstrip", ">", kSaveRewind, row);
    RowSetting("Back", "", kSaveBack, row);
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    ImGui::BeginChild("SaveStatesPreview", {right_w, avail_h}, false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground |
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    const float box_w = right_w - 4.0f;
    const float box_h = box_w * (224.0f / 384.0f);
    const ImVec2 box_p0 = ImGui::GetCursorScreenPos();
    const ImVec2 box_p1{box_p0.x + box_w, box_p0.y + box_h};
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(box_p0, box_p1, IM_COL32(3, 14, 24, 240), 8.0f * scale);
    if (g_thumb_has_image && thumb_tex != 0 && g_thumb_w > 0 && g_thumb_h > 0) {
        const float src_aspect = (float)g_thumb_w / (float)g_thumb_h;
        const float box_aspect = box_w / box_h;
        float dw = box_w - 4.0f;
        float dh = box_h - 4.0f;
        if (src_aspect < box_aspect) dw = dh * src_aspect;
        else dh = dw / src_aspect;
        ImVec2 ip0{box_p0.x + (box_w - dw) * 0.5f, box_p0.y + (box_h - dh) * 0.5f};
        ImVec2 ip1{ip0.x + dw, ip0.y + dh};
        dl->AddImage(thumb_tex, ip0, ip1);
    } else {
        const char *ph = g_slot_occupied[g_save_slot] ? "No Preview" : "Empty Slot";
        ImVec2 ts = ImGui::CalcTextSize(ph);
        dl->AddText({box_p0.x + (box_w - ts.x) * 0.5f, box_p0.y + (box_h - ts.y) * 0.5f},
                    IM_COL32(130, 175, 198, 200), ph);
    }
    dl->AddRect(box_p0, box_p1, IM_COL32(71, 190, 235, 220), 8.0f * scale, 0, 2.0f * scale);
    ImGui::Dummy({box_w, box_h + 8.0f * scale});
    char info_line[96];
    std::snprintf(info_line, sizeof(info_line), "%s: %s", sname, g_slot_labels[g_save_slot]);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 255, 245));
    CenteredText(info_line);
    ImGui::PopStyleColor();

    /* Compact occupancy list under thumbnail */
    std::string occ = "Used: ";
    int count = 0;
    if (g_slot_occupied[0]) { occ += "Auto"; count++; }
    for (int s = 1; s <= 10; ++s) {
        if (g_slot_occupied[s]) {
            if (count > 0) occ += ", ";
            occ += std::to_string(s);
            count++;
        }
    }
    if (count == 0) occ += "None";
    ImGui::Spacing();
    ImGui::TextWrapped("%s", occ.c_str());
    ImGui::EndChild();
}

void DrawDisplayPage(float row) {
    RowSetting("16:9 Widescreen",
               std::string("<  ") + (g_soe_widescreen.enabled ? "Enabled" : "Disabled") + "  >",
               kDispWidescreen, row);
    RowSetting("16:9 Tile Pre-Streaming",
               std::string("<  ") + (g_soe_widescreen.prestream_tiles ? "Enabled" : "Disabled") + "  >",
               kDispPrestream, row);
    RowSetting("16:9 Corner-Anchored HUD",
               std::string("<  ") + (g_soe_widescreen.hud_anchored ? "Enabled" : "Disabled") + "  >",
               kDispHudAnchor, row);
    RowSetting("Mode 7 Soft Horizon",
               std::string("<  ") + (g_soe_widescreen.soft_mode7_horizon ? "Enabled" : "Disabled") + "  >",
               kDispSoftMode7Horizon, row);
    RowSetting("Aspect Ratio",
               std::string("<  ") + AspectLabel(GetAspectChoice()) + "  >",
               kDispAspect, row);
    const bool iscale = (g_api && g_api->get_integer_scale) ? (g_api->get_integer_scale() != 0) : false;
    RowSetting("Integer Scaling",
               std::string("<  ") + (iscale ? "Enabled" : "Disabled") + "  >",
               kDispIntegerScale, row);
    const int scan = (g_api && g_api->get_scanlines) ? g_api->get_scanlines() : 0;
    RowSetting("Scanlines",
               std::string("<  ") + ScanlinesLabel(scan) + "  >",
               kDispScanlines, row);
    const bool lin = (g_api && g_api->get_linear_filtering) ? (g_api->get_linear_filtering() != 0) : true;
    RowSetting("Image Filtering",
               std::string("<  ") + (lin ? "Smooth" : "Sharp") + "  >",
               kDispFilter, row);
    RowSetting("Show FPS Counter",
               std::string("<  ") + (g_show_fps ? "Enabled" : "Disabled") + "  >",
               kDispShowFps, row);
    const bool large = (g_api && g_api->get_qm_large_text) ? (g_api->get_qm_large_text() != 0) : true;
    RowSetting("Menu Text Size",
               std::string("<  ") + (large ? "Large" : "Normal") + "  >",
               kDispMenuTextSize, row);
    RowSetting("Alchemy & Sniff HUD Widget",
               std::string("<  ") + (g_soe_qol.hud_widget ? "Enabled" : "Disabled") + "  >",
               kDispHudWidget, row);
    RowSetting("Back", "", kDispBack, row);
}

void DrawAudioPage(float row) {
    const int vol = (g_api && g_api->get_volume) ? g_api->get_volume() : 100;
    const int interp = (g_api && g_api->get_audio_interp) ? g_api->get_audio_interp() : 0;
    const int sw = (g_api && g_api->get_stereo_width) ? g_api->get_stereo_width() : 100;

    char vol_buf[32];
    std::snprintf(vol_buf, sizeof(vol_buf), "<  %d%%  >", vol);
    RowSetting("Master Volume", vol_buf, kAudioVolume, row);
    RowSetting("DSP Interpolation",
               std::string("<  ") + AudioInterpLabel(interp) + "  >",
               kAudioInterp, row);
    RowSetting("Stereo Width",
               std::string("<  ") + StereoWidthLabel(sw) + "  >",
               kAudioStereoWidth, row);
    RowSetting("Back", "", kAudioBack, row);
}

void DrawControlsPage(float row) {
    const bool p2_ok  = (g_api && g_api->is_p2_connected) ? (g_api->is_p2_connected() != 0) : false;
    const int  rumble = (g_api && g_api->get_rumble_strength) ? g_api->get_rumble_strength() : 1;
    const bool ff     = (g_api && g_api->get_fast_forward) ? (g_api->get_fast_forward() != 0) : false;
    const int  spd    = (g_api && g_api->get_fast_forward_speed) ? g_api->get_fast_forward_speed() : 2;
    const int  zr     = (g_api && g_api->get_zr_fast_forward) ? g_api->get_zr_fast_forward() : 1;
    const int  sc     = (g_api && g_api->get_select_shortcut) ? g_api->get_select_shortcut() : 0;

    if (g_soe_qol.coop_2p) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
    std::string coop_val = std::string("<  ") +
        (g_soe_qol.coop_2p ? (p2_ok ? "Enabled (P2 Ready)" : "Enabled (Connect P2)") : "Disabled") + "  >";
    RowSetting("2-Player Co-op (P2 = Dog)", coop_val, kCtrlCoop2P, row);
    if (g_soe_qol.coop_2p) ImGui::PopStyleColor();

    RowSetting("HD Rumble Feedback",
               std::string("<  ") + RumbleLabel(rumble) + "  >",
               kCtrlRumble, row);

    if (g_soe_qol.auto_sprint) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
    RowSetting("Auto-Sprint (+ Inf. Stamina)",
               std::string("<  ") + (g_soe_qol.auto_sprint ? "Enabled (A Toggles)" : "Disabled") + "  >",
               kCtrlAutoSprint, row);
    if (g_soe_qol.auto_sprint) ImGui::PopStyleColor();

    RowSetting("Faster Weapon Charge",
               std::string("<  ") + FastChargeLabel(g_soe_qol.fast_charge) + "  >",
               kCtrlFastCharge, row);
    RowSetting("Quick-Cast 1 (L + X)",
               std::string("<  ") + QuickCastSlotLabel(g_soe_qol.quick_cast_slot1) + "  >",
               kCtrlQuickCast1, row);
    RowSetting("Quick-Cast 2 (L + Y)",
               std::string("<  ") + QuickCastSlotLabel(g_soe_qol.quick_cast_slot2) + "  >",
               kCtrlQuickCast2, row);
    RowSetting("Cast Quick-Cast 1 Now", "Cast", kCtrlCastNow, row);

    if (ff) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
    RowSetting("Fast-Forward (Toggle)",
               std::string("<  ") + (ff ? "Enabled" : "Disabled") + "  >",
               kCtrlFastForward, row);
    if (ff) ImGui::PopStyleColor();

    RowSetting("Fast-Forward Speed",
               std::string("<  ") + FastForwardSpeedLabel(spd) + "  >",
               kCtrlFastForwardSpeed, row);
    RowSetting("ZR / R2 Fast-Forward",
               std::string("<  ") + ZrFastForwardLabel(zr) + "  >",
               kCtrlZrFastForward, row);
    RowSetting("Boy/Dog Swap (Select)",
               std::string("<  ") + SelectShortcutLabel(sc) + "  >",
               kCtrlSelectShortcut, row);
    RowSetting("Back", "", kCtrlBack, row);
}

void DrawCheatsPage(float row) {
    for (int c = 0; c < kCheatCount; ++c) {
        const bool on = CheatEnabled(c);
        if (on) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
        Row(std::string(on ? "[ ON  ]  " : "[ off ]  ") + CheatName(c), c, row);
        if (on) ImGui::PopStyleColor();
    }
    Row("Back", kCheatCount, row);
}

void DrawOverlayUi(float fps, uint32_t now_ms, ImTextureID thumb_tex) {
    const ImGuiIO &io = ImGui::GetIO();
    const bool large_text = (g_api && g_api->get_qm_large_text)
        ? (g_api->get_qm_large_text() != 0) : true;
    /* Font is loaded at 34px. In 720p Switch handheld (Large mode), font_scale
     * is ~0.82 => ~28px crisp text (+60% larger than v1.0.0's 17.3px!). */
    const float ui_scale = std::clamp(io.DisplaySize.y / 720.0f, 0.72f, 1.55f);
    const float font_scale = large_text
        ? std::clamp(io.DisplaySize.y / 880.0f, 0.80f, 1.20f)
        : std::clamp(io.DisplaySize.y / 1160.0f, 0.62f, 0.94f);

    ImDrawList *fg = ImGui::GetForegroundDrawList();
    ImFont *font = ImGui::GetFont();
    const float badge_text_size = 34.0f * std::clamp(font_scale * 0.86f, 0.60f, 1.05f);

    auto badge = [&](const char *text, ImVec2 origin, ImU32 bg, ImU32 border_col) {
        const ImVec2 extent = font->CalcTextSizeA(badge_text_size, 1e9f, 0.0f, text);
        ImVec2 p0{origin.x - 10.0f * ui_scale, origin.y - 5.0f * ui_scale};
        ImVec2 p1{origin.x + extent.x + 10.0f * ui_scale, origin.y + extent.y + 5.0f * ui_scale};
        fg->AddRectFilled(p0, p1, bg, 6.0f * ui_scale);
        if (border_col != 0)
            fg->AddRect(p0, p1, border_col, 6.0f * ui_scale, 0, 1.5f * ui_scale);
        fg->AddText(font, badge_text_size, origin, IM_COL32(140, 235, 255, 255), text);
    };

    if (!g_visible) {
        float next_x = 16.0f * ui_scale;
        if (g_show_fps) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.1f FPS", fps);
            badge(text, {next_x, 12.0f * ui_scale}, IM_COL32(0, 0, 0, 155), 0);
            next_x += font->CalcTextSizeA(badge_text_size, 1e9f, 0.0f, text).x + 28.0f * ui_scale;
        }
        if (g_api && g_api->get_turbo_active && g_api->get_turbo_active()) {
            int spd = g_api->get_fast_forward_speed ? g_api->get_fast_forward_speed() : 2;
            char text[24];
            std::snprintf(text, sizeof(text), ">> %s", FastForwardSpeedLabel(spd));
            badge(text, {next_x, 12.0f * ui_scale},
                  IM_COL32(7, 28, 44, 210), IM_COL32(71, 190, 235, 235));
        }
        DrawCompactHudWidget(fg, font, io, ui_scale);
    }

    if (!g_visible && HasActiveSpellBanner(now_ms)) {
        /* Classic Secret of Evermore royal-blue & gold spell cast banner (1.5s)
         * with smooth 200ms fade-out at the end. */
        int32_t rem_ms = (int32_t)(g_spell_banner_until_ms - now_ms);
        float alpha_f = (rem_ms < 200) ? std::clamp((float)rem_ms / 200.0f, 0.0f, 1.0f) : 1.0f;
        const int a_bg   = (int)(238.0f * alpha_f);
        const int a_bdr  = (int)(255.0f * alpha_f);
        const int a_txt  = (int)(255.0f * alpha_f);
        const int a_shd  = (int)(210.0f * alpha_f);

        const float banner_text_sz = 34.0f * std::clamp(font_scale * 0.96f, 0.70f, 1.18f);
        const ImVec2 extent = font->CalcTextSizeA(banner_text_sz, 1e9f, 0.0f, g_spell_banner_text);
        const float pad_x = 28.0f * ui_scale;
        const float pad_y = 10.0f * ui_scale;
        const float box_w = std::max(extent.x + pad_x * 2.0f, 240.0f * ui_scale);
        const float box_h = extent.y + pad_y * 2.0f;
        const float x0 = (io.DisplaySize.x - box_w) * 0.5f;
        const float y0 = 18.0f * ui_scale;
        const ImVec2 p0{x0, y0};
        const ImVec2 p1{x0 + box_w, y0 + box_h};
        const float rnd = 7.0f * ui_scale;

        fg->AddRectFilled(p0, p1, IM_COL32(10, 22, 138, a_bg), rnd);
        fg->AddRect(p0, p1, IM_COL32(235, 195, 65, a_bdr), rnd, 0, 2.5f * ui_scale);
        fg->AddRect({p0.x + 2.5f * ui_scale, p0.y + 2.5f * ui_scale},
                    {p1.x - 2.5f * ui_scale, p1.y - 2.5f * ui_scale},
                    IM_COL32(145, 108, 28, a_bdr), std::max(1.0f, rnd - 2.0f), 0, 1.0f * ui_scale);

        const ImVec2 txt_pos{x0 + (box_w - extent.x) * 0.5f, y0 + (box_h - extent.y) * 0.5f};
        fg->AddText(font, banner_text_sz, {txt_pos.x + 2.0f * ui_scale, txt_pos.y + 2.0f * ui_scale},
                    IM_COL32(0, 0, 0, a_shd), g_spell_banner_text);
        fg->AddText(font, banner_text_sz, txt_pos,
                    IM_COL32(255, 255, 255, a_txt), g_spell_banner_text);
    }

    if (HasActiveToast(now_ms)) {
        const ImVec2 extent = font->CalcTextSizeA(badge_text_size, 1e9f, 0.0f, g_toast_text);
        ImVec2 origin{(io.DisplaySize.x - extent.x) * 0.5f, 18.0f * ui_scale};
        badge(g_toast_text, origin, IM_COL32(7, 28, 44, 240), IM_COL32(71, 190, 235, 255));
    }

    if (!g_visible) return;

    g_hit_row_count = 0;
    g_has_back_chip = false;

    const float panel_w = std::min(io.DisplaySize.x * 0.88f, 1480.0f);
    const float panel_h = std::min(io.DisplaySize.y * 0.90f, 960.0f);
    g_panel_x0 = (io.DisplaySize.x - panel_w) * 0.5f;
    g_panel_y0 = (io.DisplaySize.y - panel_h) * 0.5f;
    g_panel_x1 = g_panel_x0 + panel_w;
    g_panel_y1 = g_panel_y0 + panel_h;

    ImGui::GetBackgroundDrawList()->AddRectFilled({0.0f, 0.0f}, io.DisplaySize, IM_COL32(0, 0, 0, 140));
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({panel_w, panel_h}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.96f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f * ui_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f * ui_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {26.0f * ui_scale, 18.0f * ui_scale});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10.0f * ui_scale, 6.0f * ui_scale});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(7, 28, 44, 248));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(71, 190, 235, 255));
    ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(15, 89, 126, 248));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(15, 89, 126, 248));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(15, 89, 126, 248));
    ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(71, 190, 235, 115));

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar;

    if (ImGui::Begin("Secret of Evermore Quick Menu", nullptr, flags)) {
        ImGui::SetWindowFontScale(font_scale);
        const float row = large_text ? std::clamp(48.0f * ui_scale, 42.0f, 68.0f)
                                     : std::clamp(40.0f * ui_scale, 34.0f, 56.0f);

        /* Header with touch-friendly Back chip on sub-pages */
        ImVec2 hdr_y = ImGui::GetCursorScreenPos();
        if (g_page != Page::Main) {
            ImVec2 bsz = ImGui::CalcTextSize("< Back");
            float bx0 = hdr_y.x;
            float by0 = hdr_y.y - 2.0f;
            float bx1 = bx0 + bsz.x + 20.0f * ui_scale;
            float by1 = by0 + bsz.y + 8.0f * ui_scale;
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled({bx0, by0}, {bx1, by1}, IM_COL32(14, 62, 92, 230), 6.0f * ui_scale);
            dl->AddRect({bx0, by0}, {bx1, by1}, IM_COL32(71, 190, 235, 200), 6.0f * ui_scale);
            dl->AddText({bx0 + 10.0f * ui_scale, by0 + 4.0f * ui_scale},
                        IM_COL32(200, 245, 255, 255), "< Back");
            g_back_x0 = bx0; g_back_y0 = by0; g_back_x1 = bx1; g_back_y1 = by1;
            g_has_back_chip = true;
        }

        char title[96];
        switch (g_page) {
            case Page::Main:       std::snprintf(title, sizeof(title), "Quick Menu"); break;
            case Page::SaveStates: std::snprintf(title, sizeof(title), "Save States"); break;
            case Page::Display: {
#if defined(__SWITCH__)
                bool hh = (g_api && g_api->is_handheld_mode) ? (g_api->is_handheld_mode() != 0) : false;
                std::snprintf(title, sizeof(title), "Display Options  [%s Profile]",
                              hh ? "Handheld" : "Docked");
#else
                std::snprintf(title, sizeof(title), "Display Options");
#endif
                break;
            }
            case Page::Audio:      std::snprintf(title, sizeof(title), "Audio & DSP"); break;
            case Page::Controls:   std::snprintf(title, sizeof(title), "Gameplay & Controls"); break;
            case Page::Cheats:     std::snprintf(title, sizeof(title), "Cheats & Enhancements"); break;
        }
        CenteredText(title);
        ImGui::Separator();

        /* Scrollable body so large text never clips on 720p handheld */
        const float footer_h = ImGui::GetTextLineHeightWithSpacing() + 14.0f * ui_scale;
        const float body_h = std::max(120.0f, ImGui::GetContentRegionAvail().y - footer_h);
        if (g_page == Page::SaveStates) {
            ImGui::BeginChild("QmBodySave", {0.0f, body_h}, false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
            DrawSaveStatesPage(row, ui_scale, thumb_tex);
            ImGui::EndChild();
        } else {
            ImGui::BeginChild("QmBody", {0.0f, body_h}, false,
                              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
            switch (g_page) {
                case Page::Main:     DrawMainPage(row); break;
                case Page::Display:  DrawDisplayPage(row); break;
                case Page::Audio:    DrawAudioPage(row); break;
                case Page::Controls: DrawControlsPage(row); break;
                case Page::Cheats:   DrawCheatsPage(row); break;
                case Page::SaveStates: break;
            }
            ImGui::EndChild();
        }

        ImGui::Separator();
#if defined(__SWITCH__)
        if (g_page == Page::Main)
            CenteredText("D-Pad / Touch  Select   |   A  Open   |   B  Close   |   Minus+Plus  Toggle");
        else if (g_page == Page::Controls)
            CenteredText("Alchemy Ring: Y (X as Dog) + Up/Down   |   Quick-Cast: L+X / L+Y   |   B  Back");
        else
            CenteredText("Left / Right or Tap  Change   |   A  Confirm   |   B  Back");
#else
        if (g_page == Page::Main)
            CenteredText("Arrows / Click  Select   |   Enter / A  Open   |   Esc / B  Close   |   F7  Toggle");
        else if (g_page == Page::Controls)
            CenteredText("Alchemy Ring: Y (X as Dog) + Up/Down   |   Quick-Cast: L+X / L+Y   |   Esc  Back");
        else
            CenteredText("Left / Right or Click  Change   |   Enter / A  Confirm   |   Esc / B  Back");
#endif
    }
    ImGui::End();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(4);
}

void CreateQuickMenuContext() {
    IMGUI_CHECKVERSION();
    g_qm_ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_qm_ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    ImGui::StyleColorsDark();

    /* Load LatoLatin-Bold.ttf at 34px for razor-sharp Switch handheld & docked text. */
    const char *font_candidates[] = {
        "assets/fonts/LatoLatin-Bold.ttf",
        "assets/common/fonts/LatoLatin-Bold.ttf",
    };
    bool font_loaded = false;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    for (const char *path : font_candidates) {
        FILE *f = std::fopen(path, "rb");
        if (f) {
            std::fclose(f);
            if (io.Fonts->AddFontFromFileTTF(path, 34.0f, &cfg)) {
                font_loaded = true;
                break;
            }
        }
    }
    if (!font_loaded) {
        io.Fonts->AddFontDefault();
    }
}

#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
bool SdlRenderer3_Init(SDL_Renderer *ren) {
    if (!ren) return false;
    ImGuiIO &io = ImGui::GetIO();
    unsigned char *pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    if (!pixels || w <= 0 || h <= 0) return false;

    g_sdl3_font_tex = SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!g_sdl3_font_tex) return false;
    SDL_UpdateTexture(g_sdl3_font_tex, nullptr, pixels, w * 4);
    SDL_SetTextureBlendMode(g_sdl3_font_tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(g_sdl3_font_tex, SDL_SCALEMODE_LINEAR);
    io.Fonts->SetTexID((ImTextureID)(intptr_t)g_sdl3_font_tex);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    return true;
}

void SdlRenderer3_Shutdown() {
    if (g_sdl3_font_tex) {
        SDL_DestroyTexture(g_sdl3_font_tex);
        g_sdl3_font_tex = nullptr;
    }
    g_sdl3_color_scratch.clear();
    g_sdl3_color_scratch.shrink_to_fit();
}

void SdlRenderer3_RenderDrawData(ImDrawData *draw_data, SDL_Renderer *ren) {
    if (!draw_data || !ren) return;
    int fb_width = (int)(draw_data->DisplaySize.x * draw_data->FramebufferScale.x);
    int fb_height = (int)(draw_data->DisplaySize.y * draw_data->FramebufferScale.y);
    if (fb_width <= 0 || fb_height <= 0) return;

    const bool old_vp_set = SDL_RenderViewportSet(ren);
    SDL_Rect old_vp{};
    if (old_vp_set) SDL_GetRenderViewport(ren, &old_vp);
    const bool old_clip_en = SDL_RenderClipEnabled(ren);
    SDL_Rect old_clip{};
    if (old_clip_en) SDL_GetRenderClipRect(ren, &old_clip);
    float old_sx = 1.0f, old_sy = 1.0f;
    SDL_GetRenderScale(ren, &old_sx, &old_sy);

    SDL_SetRenderViewport(ren, nullptr);
    SDL_SetRenderClipRect(ren, nullptr);
    SDL_SetRenderScale(ren, 1.0f, 1.0f);

    const ImVec2 clip_off = draw_data->DisplayPos;
    const ImVec2 clip_scale = draw_data->FramebufferScale;
    constexpr float kInv255 = 1.0f / 255.0f;

    for (int n = 0; n < draw_data->CmdListsCount; ++n) {
        const ImDrawList *cmd_list = draw_data->CmdLists[n];
        const ImDrawVert *vtx_buffer = cmd_list->VtxBuffer.Data;
        const ImDrawIdx *idx_buffer = cmd_list->IdxBuffer.Data;
        const int vtx_count = cmd_list->VtxBuffer.Size;

        g_sdl3_color_scratch.resize((size_t)vtx_count);
        for (int i = 0; i < vtx_count; ++i) {
            const ImU32 c = vtx_buffer[i].col;
            g_sdl3_color_scratch[(size_t)i] = SDL_FColor{
                (float)((c >>  0) & 0xFFu) * kInv255,
                (float)((c >>  8) & 0xFFu) * kInv255,
                (float)((c >> 16) & 0xFFu) * kInv255,
                (float)((c >> 24) & 0xFFu) * kInv255,
            };
        }

        for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; ++cmd_i) {
            const ImDrawCmd *pcmd = &cmd_list->CmdBuffer[cmd_i];
            if (pcmd->UserCallback != nullptr) {
                if (pcmd->UserCallback == ImDrawCallback_ResetRenderState) {
                    SDL_SetRenderViewport(ren, nullptr);
                    SDL_SetRenderClipRect(ren, nullptr);
                    SDL_SetRenderScale(ren, 1.0f, 1.0f);
                } else {
                    pcmd->UserCallback(cmd_list, pcmd);
                }
                continue;
            }

            ImVec2 cmin((pcmd->ClipRect.x - clip_off.x) * clip_scale.x,
                        (pcmd->ClipRect.y - clip_off.y) * clip_scale.y);
            ImVec2 cmax((pcmd->ClipRect.z - clip_off.x) * clip_scale.x,
                        (pcmd->ClipRect.w - clip_off.y) * clip_scale.y);
            if (cmin.x < 0.0f) cmin.x = 0.0f;
            if (cmin.y < 0.0f) cmin.y = 0.0f;
            if (cmax.x > (float)fb_width) cmax.x = (float)fb_width;
            if (cmax.y > (float)fb_height) cmax.y = (float)fb_height;
            if (cmax.x <= cmin.x || cmax.y <= cmin.y) continue;

            SDL_Rect r;
            r.x = (int)cmin.x;
            r.y = (int)cmin.y;
            r.w = (int)(cmax.x - cmin.x);
            r.h = (int)(cmax.y - cmin.y);
            SDL_SetRenderClipRect(ren, &r);

            SDL_Texture *tex = reinterpret_cast<SDL_Texture *>((intptr_t)pcmd->GetTexID());
            const ImDrawVert *vtx_base = vtx_buffer + pcmd->VtxOffset;
            const SDL_FColor *col_base = g_sdl3_color_scratch.data() + pcmd->VtxOffset;
            SDL_RenderGeometryRaw(
                ren, tex,
                &vtx_base->pos.x, (int)sizeof(ImDrawVert),
                col_base, (int)sizeof(SDL_FColor),
                &vtx_base->uv.x, (int)sizeof(ImDrawVert),
                vtx_count - (int)pcmd->VtxOffset,
                idx_buffer + pcmd->IdxOffset, (int)pcmd->ElemCount,
                (int)sizeof(ImDrawIdx));
        }
    }

    SDL_SetRenderScale(ren, old_sx, old_sy);
    SDL_SetRenderViewport(ren, old_vp_set ? &old_vp : nullptr);
    SDL_SetRenderClipRect(ren, old_clip_en ? &old_clip : nullptr);
}
#endif /* SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3 */
#endif /* SOE_QUICK_MENU_HAS_IMGUI */

} /* anonymous namespace */

extern "C" {

void SoeQuickMenu_OnSdlRendererInit(void *sdl_window, void *sdl_renderer,
                                    const SnesDesktopHostOverlayApi *api) {
    (void)sdl_window;
    g_api = api;
    if (g_api && g_api->get_show_fps) {
        g_show_fps = g_api->get_show_fps() != 0;
    }
#if defined(SOE_QUICK_MENU_HAS_IMGUI)
    SDL_Renderer *ren = static_cast<SDL_Renderer *>(sdl_renderer);
    if (!ren) return;
    if (g_qm_ctx) {
        SoeQuickMenu_OnSdlRendererDestroy();
        SoeQuickMenu_OnGlDestroy();
    }
    ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
    CreateQuickMenuContext();
#if defined(SOE_QUICK_MENU_SDLRENDERER2)
    g_qm_sdl_ready = ImGui_ImplSDLRenderer2_Init(ren);
#elif defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    g_qm_sdl_ready = SdlRenderer3_Init(ren);
#endif
    g_last_draw_ms = (uint32_t)SDL_GetTicks();
    ImGui::SetCurrentContext(prev_ctx);
#else
    (void)sdl_renderer;
#endif
}

void SoeQuickMenu_OnSdlRendererDestroy(void) {
#if defined(SOE_QUICK_MENU_HAS_IMGUI)
    DestroySdlThumbTexture();
    if (g_qm_ctx && g_qm_sdl_ready) {
        ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
        if (prev_ctx == g_qm_ctx) prev_ctx = nullptr;
        ImGui::SetCurrentContext(g_qm_ctx);
#if defined(SOE_QUICK_MENU_SDLRENDERER2)
        ImGui_ImplSDLRenderer2_Shutdown();
#elif defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
        SdlRenderer3_Shutdown();
#endif
        g_qm_sdl_ready = false;
        ImGui::DestroyContext(g_qm_ctx);
        g_qm_ctx = nullptr;
        ImGui::SetCurrentContext(prev_ctx);
    }
#endif
}

void SoeQuickMenu_OnSdlPresent(void *sdl_window, void *sdl_renderer, float fps) {
    (void)sdl_window;
#if defined(SOE_QUICK_MENU_HAS_IMGUI)
    if (!g_qm_ctx || !g_qm_sdl_ready || !sdl_renderer) return;
    const uint32_t now_ms = (uint32_t)SDL_GetTicks();
    const bool turbo_on = (g_api && g_api->get_turbo_active && g_api->get_turbo_active() != 0);
    const bool hud_on = g_soe_qol.hud_widget;
    if (!g_visible && !g_show_fps && !turbo_on && !hud_on && !HasActiveToast(now_ms) && !HasActiveSpellBanner(now_ms)) return;

    SDL_Renderer *ren = static_cast<SDL_Renderer *>(sdl_renderer);
    int out_w = 0, out_h = 0;
#if defined(SOE_QUICK_MENU_SDLRENDERER2)
    if (SDL_GetRendererOutputSize(ren, &out_w, &out_h) != 0 || out_w <= 0 || out_h <= 0)
        return;
#elif defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    if (!SDL_GetCurrentRenderOutputSize(ren, &out_w, &out_h) || out_w <= 0 || out_h <= 0)
        return;
#endif

    EnsureSdlThumbLoaded(ren);
    const ImTextureID thumb_tex = g_thumb_has_image
        ? (ImTextureID)(intptr_t)g_thumb_sdl_tex : (ImTextureID)0;

    ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_qm_ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)out_w, (float)out_h);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    uint32_t dt_ms = now_ms - g_last_draw_ms;
    g_last_draw_ms = now_ms;
    io.DeltaTime = (dt_ms > 0 && dt_ms < 250) ? (dt_ms / 1000.0f) : (1.0f / 60.0f);

#if defined(SOE_QUICK_MENU_SDLRENDERER2)
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui::NewFrame();
    DrawOverlayUi(fps, now_ms, thumb_tex);
    ImGui::Render();
    ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
#elif defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    ImGui::NewFrame();
    DrawOverlayUi(fps, now_ms, thumb_tex);
    ImGui::Render();
    SdlRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
#endif
    ImGui::SetCurrentContext(prev_ctx);
#else
    (void)sdl_renderer;
    (void)fps;
#endif
}

void SoeQuickMenu_OnGlInit(void *sdl_window, void *gl_context,
                           const SnesDesktopHostOverlayApi *api) {
    (void)sdl_window;
    g_api = api;
    if (g_api && g_api->get_show_fps) {
        g_show_fps = g_api->get_show_fps() != 0;
    }
#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    if (!gl_context) return;
    if (g_qm_ctx) {
        SoeQuickMenu_OnSdlRendererDestroy();
        SoeQuickMenu_OnGlDestroy();
    }
    ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
    CreateQuickMenuContext();
    g_qm_gl_ready = ImGui_ImplOpenGL3_Init("#version 330");
    g_last_draw_ms = (uint32_t)SDL_GetTicks();
    ImGui::SetCurrentContext(prev_ctx);
#else
    (void)gl_context;
#endif
}

void SoeQuickMenu_OnGlDestroy(void) {
#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    DestroyGlThumbTexture();
    if (g_qm_ctx && g_qm_gl_ready) {
        ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
        if (prev_ctx == g_qm_ctx) prev_ctx = nullptr;
        ImGui::SetCurrentContext(g_qm_ctx);
        ImGui_ImplOpenGL3_Shutdown();
        g_qm_gl_ready = false;
        ImGui::DestroyContext(g_qm_ctx);
        g_qm_ctx = nullptr;
        ImGui::SetCurrentContext(prev_ctx);
    }
#endif
}

void SoeQuickMenu_OnGlPresent(void *sdl_window, void *gl_context, float fps) {
#if defined(SOE_QUICK_MENU_DESKTOP_SDL3_AND_GL3)
    if (!g_qm_ctx || !g_qm_gl_ready || !sdl_window || !gl_context) return;
    const uint32_t now_ms = (uint32_t)SDL_GetTicks();
    const bool turbo_on = (g_api && g_api->get_turbo_active && g_api->get_turbo_active() != 0);
    const bool hud_on = g_soe_qol.hud_widget;
    if (!g_visible && !g_show_fps && !turbo_on && !hud_on && !HasActiveToast(now_ms) && !HasActiveSpellBanner(now_ms)) return;

    int out_w = 0, out_h = 0;
    if (!SDL_GetWindowSizeInPixels(static_cast<SDL_Window *>(sdl_window), &out_w, &out_h) ||
        out_w <= 0 || out_h <= 0)
        return;

    EnsureGlThumbLoaded();
    const ImTextureID thumb_tex = g_thumb_has_image
        ? (ImTextureID)(intptr_t)g_thumb_gl_tex : (ImTextureID)0;

    ImGuiContext *prev_ctx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_qm_ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)out_w, (float)out_h);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    uint32_t dt_ms = now_ms - g_last_draw_ms;
    g_last_draw_ms = now_ms;
    io.DeltaTime = (dt_ms > 0 && dt_ms < 250) ? (dt_ms / 1000.0f) : (1.0f / 60.0f);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    DrawOverlayUi(fps, now_ms, thumb_tex);
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    ImGui::SetCurrentContext(prev_ctx);
#else
    (void)sdl_window;
    (void)gl_context;
    (void)fps;
#endif
}

uint32_t SoeQuickMenu_FilterInput(uint32_t pad) {
    if (g_visible) return 0;
    if (g_capture_mask) {
        g_capture_mask &= pad;
        return pad & ~g_capture_mask;
    }
    return pad;
}

int SoeQuickMenu_PollOpen(uint32_t human_pad, int hotkey_pressed) {
    static uint32_t prev_human = 0;
    uint32_t down = human_pad & ~prev_human;
    prev_human = human_pad;

    if (g_visible) return 1;
    if (g_capture_mask & (kChordOpen | kChordSaveState)) return 0;

    if (hotkey_pressed) {
        OpenMenu(Page::Main);
        return 1;
    }
    if ((human_pad & kChordOpen) == kChordOpen && (down & kChordOpen)) {
        OpenMenu(Page::Main);
        return 1;
    }
    if ((human_pad & kChordSaveState) == kChordSaveState && (down & kChordSaveState)) {
        OpenMenu(Page::SaveStates);
        return 1;
    }
    return 0;
}

void SoeQuickMenu_HandlePointer(float x, float y, int pressed, int released) {
    if (!g_visible) return;

    auto find_row = [&](float px, float py) -> int {
        for (int i = 0; i < g_hit_row_count; ++i) {
            const HitRow &r = g_hit_rows[i];
            if (px >= r.x0 && px <= r.x1 && py >= r.y0 && py <= r.y1)
                return i;
        }
        return -1;
    };

    int hit = find_row(x, y);
    if (pressed) {
        g_pointer_down = true;
        g_pointer_down_row = hit;
        if (hit >= 0) {
            g_selection = g_hit_rows[hit].index;
        }
        return;
    }

    if (released) {
        bool was_down = g_pointer_down;
        g_pointer_down = false;
        g_pointer_down_row = -1;
        if (!was_down) return;

        /* Tap header "< Back" chip on sub-pages */
        if (g_has_back_chip &&
            x >= g_back_x0 && x <= g_back_x1 && y >= g_back_y0 && y <= g_back_y1) {
            Back();
            return;
        }
        /* Tap outside the panel closes Quick Menu */
        if (g_panel_x1 > g_panel_x0 &&
            (x < g_panel_x0 || x > g_panel_x1 || y < g_panel_y0 || y > g_panel_y1)) {
            CloseMenu();
            return;
        }
        if (hit >= 0) {
            const HitRow &r = g_hit_rows[hit];
            g_selection = r.index;
            if (r.is_cycler && x >= r.value_x0) {
                float mid = (r.value_x0 + r.x1) * 0.5f;
                Activate(x < mid ? -1 : +1);
            } else {
                Activate(0);
            }
        }
        return;
    }

    /* Hover highlight while dragging finger or moving desktop cursor */
    if (hit >= 0) {
        g_selection = g_hit_rows[hit].index;
    }
}

void SoeQuickMenu_Update(uint32_t pad, uint32_t now_ms, int key_down) {
    if (!g_visible) return;

    if (key_down != 0) {
        const int count = std::max(1, ItemCount());
        switch (key_down) {
            case SDLK_UP:        g_selection = (g_selection + count - 1) % count; g_confirm_delete = false; return;
            case SDLK_DOWN:      g_selection = (g_selection + 1) % count; g_confirm_delete = false; return;
            case SDLK_LEFT:      Activate(-1); return;
            case SDLK_RIGHT:     Activate(+1); return;
            case SDLK_RETURN:
            case SDLK_SPACE:     Activate(0); return;
            case SDLK_ESCAPE:
            case SDLK_BACKSPACE: Back(); return;
            case SDLK_F7:
            case SDLK_F11:       CloseMenu(); return;
            default: return;
        }
    }

    uint32_t down = pad & ~g_prev_pad;
    g_prev_pad = pad;

    if ((pad & kChordOpen) == kChordOpen && (down & kChordOpen)) {
        CloseMenu();
        return;
    }

    const uint32_t nav_mask = SNES_PAD_UP | SNES_PAD_DOWN | SNES_PAD_LEFT | SNES_PAD_RIGHT;
    uint32_t dir = pad & nav_mask;
    uint32_t repeat_fire = 0;
    if (dir && (dir & (dir - 1u)) == 0) {
        if (dir != g_held_nav_dir) {
            g_held_nav_dir = dir;
            g_held_since_ms = now_ms;
            g_last_repeat_ms = now_ms;
        } else if (now_ms - g_held_since_ms >= kRepeatDelayMs &&
                   now_ms - g_last_repeat_ms >= kRepeatRateMs) {
            repeat_fire = dir;
            g_last_repeat_ms = now_ms;
        }
    } else {
        g_held_nav_dir = 0;
    }

    uint32_t act = down | repeat_fire;
    const int count = std::max(1, ItemCount());
    if (act & SNES_PAD_UP) {
        g_selection = (g_selection + count - 1) % count;
        g_confirm_delete = false;
        return;
    }
    if (act & SNES_PAD_DOWN) {
        g_selection = (g_selection + 1) % count;
        g_confirm_delete = false;
        return;
    }
    if (act & SNES_PAD_LEFT) {
        Activate(-1);
        return;
    }
    if (act & SNES_PAD_RIGHT) {
        Activate(+1);
        return;
    }
    if (down & SNES_PAD_B) {
        Back();
        return;
    }
    if (down & SNES_PAD_A) {
        Activate(0);
        return;
    }
}

int SoeQuickMenu_IsOpen(void) {
    return g_visible ? 1 : 0;
}

void SoeQuickMenu_Close(void) {
    CloseMenu();
}

void SoeQuickMenu_ShowSpellBanner(const char *spell_name, int level, int is_multi_target) {
    if (!spell_name || !spell_name[0]) return;
    if (is_multi_target) {
        std::snprintf(g_spell_banner_text, sizeof(g_spell_banner_text),
                      "%s  Lv%d  (All)", spell_name, level);
    } else {
        std::snprintf(g_spell_banner_text, sizeof(g_spell_banner_text),
                      "%s  Lv%d", spell_name, level);
    }
    g_spell_banner_until_ms = SDL_GetTicks() + 1500u;
}

} /* extern "C" */
