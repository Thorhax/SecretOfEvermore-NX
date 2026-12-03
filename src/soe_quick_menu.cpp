/*
 * Secret of Evermore — In-Game Quick Menu Overlay.
 *
 * Adapted from the Shaolin Monks NX / YabaSanshiro / Dolphin-NX quick menu
 * (deep navy rounded panel, bright cyan border, ocean-blue row highlight,
 * green [ ON  ] cheat badges, cyan FPS badge, Minus + Plus toggle chord).
 *
 * Rendered directly onto the gameplay renderer (SDL2 SDL_Renderer on Switch;
 * SDL3 SDL_Renderer or OpenGL 3.3 on desktop) via Dear ImGui at native output
 * resolution (720p/1080p/window drawable size) with zero per-frame cost when
 * closed and FPS/toast are inactive.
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
    Controls,
    Cheats,
};

constexpr uint32_t kChordOpen      = SNES_PAD_SELECT | SNES_PAD_START; /* Minus + Plus */
constexpr uint32_t kChordSaveState = SNES_PAD_SELECT | SNES_PAD_R;     /* Select + R */

constexpr uint32_t kRepeatDelayMs  = 340;
constexpr uint32_t kRepeatRateMs   = 90;

constexpr int kCheatCount = 7;

const SnesDesktopHostOverlayApi *g_api = nullptr;

bool     g_visible = false;
uint32_t g_capture_mask = 0; /* per-button release guard (immune to stick drift) */
bool     g_show_fps = false;
Page     g_page = Page::Main;
int      g_selection = 0;
int      g_save_slot = 1; /* 1..10 */

/* Slot status cache refreshed whenever Save States page opens or saves. */
char     g_slot_labels[11][48];
bool     g_slot_occupied[11];

/* Input edge / auto-repeat tracking. */
uint32_t g_prev_pad = 0;
uint32_t g_held_nav_dir = 0;
uint32_t g_held_since_ms = 0;
uint32_t g_last_repeat_ms = 0;

/* Toast banner (bottom-center cyan pill). */
char     g_toast_text[128] = "";
uint32_t g_toast_until_ms = 0;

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

void ShowToast(const char *msg, uint32_t duration_ms = 2400) {
    std::snprintf(g_toast_text, sizeof(g_toast_text), "%s", msg ? msg : "");
    g_toast_until_ms = SDL_GetTicks() + duration_ms;
}

bool HasActiveToast(uint32_t now_ms) {
    return g_toast_text[0] != '\0' && (int32_t)(g_toast_until_ms - now_ms) > 0;
}

void RefreshSlotCache() {
    for (int s = 1; s <= 10; ++s) {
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
    if (p == Page::SaveStates) {
        RefreshSlotCache();
        InvalidateThumbCache();
    }
}

void OpenMenu(Page start_page) {
    SetPage(start_page);
    g_visible = true;
    g_prev_pad = 0xFFFFFFFFu; /* ignore buttons already held on the opening frame */
    g_held_nav_dir = 0;
}

void CloseMenu() {
    g_visible = false;
    g_capture_mask = g_prev_pad | SNES_PAD_A | SNES_PAD_B | SNES_PAD_SELECT | SNES_PAD_START;
    g_held_nav_dir = 0;
}

/* Main page indices */
enum MainIdx {
    kMainResume = 0,
    kMainSaveStates,
    kMainDisplay,
    kMainControls,
    kMainCheats,
    kMainRewind,
    kMainShowFps,
    kMainReset,
    kMainLauncher,
    kMainCount,
};

/* Save States page indices */
enum SaveIdx {
    kSaveSlot = 0,
    kSaveDoSave,
    kSaveDoLoad,
    kSaveRewind,
    kSaveBack,
    kSaveCount,
};

/* Display Options page indices */
enum DispIdx {
    kDispWidescreen = 0,
    kDispPrestream,
    kDispHudAnchor,
    kDispAspect,
    kDispIntegerScale,
    kDispScanlines,
    kDispFilter,
    kDispShowFps,
    kDispBack,
    kDispCount,
};

/* Controls & Speed page indices */
enum CtrlIdx {
    kCtrlFastForward = 0,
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
        case Page::Controls:   return kCtrlCount;
        case Page::Cheats:     return kCheatCount + 1; /* cheats + Back */
    }
    return 1;
}

const char *CheatName(int idx) {
    switch (idx) {
        case 0: return "Infinite Stamina (Attack & Sprint)";
        case 1: return "Full Health (God Mode)";
        case 2: return "Fast Alchemy Leveling";
        case 3: return "99 Alchemy Ingredients";
        case 4: return "All Weapons & Spells";
        case 5: return "Infinite Currency (999,999)";
        case 6: return "Quick Level Up (1 XP)";
        default: return "";
    }
}

bool CheatEnabled(int idx) {
    switch (idx) {
        case 0: return g_soe_cheats.instant_charge;
        case 1: return g_soe_cheats.god_mode;
        case 2: return g_soe_cheats.fast_alchemy;
        case 3: return g_soe_cheats.max_ingredients;
        case 4: return g_soe_cheats.unlock_all_weapons || g_soe_cheats.unlock_all_magic;
        case 5: return g_soe_cheats.max_currency;
        case 6: return g_soe_cheats.quick_level_up;
        default: return false;
    }
}

void ToggleCheat(int idx) {
    switch (idx) {
        case 0: SoeCheats_SetInstantCharge(!g_soe_cheats.instant_charge); break;
        case 1: SoeCheats_SetGodMode(!g_soe_cheats.god_mode); break;
        case 2: SoeCheats_SetFastAlchemy(!g_soe_cheats.fast_alchemy); break;
        case 3: SoeCheats_SetMaxIngredients(!g_soe_cheats.max_ingredients); break;
        case 4: {
            bool on = !(g_soe_cheats.unlock_all_weapons || g_soe_cheats.unlock_all_magic);
            SoeCheats_SetUnlockWeapons(on);
            SoeCheats_SetUnlockMagic(on);
            break;
        }
        case 5: SoeCheats_SetMaxCurrency(!g_soe_cheats.max_currency); break;
        case 6: SoeCheats_SetQuickLevelUp(!g_soe_cheats.quick_level_up); break;
        default: break;
    }
}

/* Aspect mode combines host's ignore_aspect (Stretch) with display_aspect (0=4:3,1=8:7,2=1:1). */
int GetAspectChoice() {
    if (!g_api) return 0;
    if (g_api->get_ignore_aspect && g_api->get_ignore_aspect()) return 3;
    return g_api->get_display_aspect ? g_api->get_display_aspect() : 0;
}

const char *AspectLabel(int c) {
    switch (c) {
        case 0: return "4:3";
        case 1: return "8:7";
        case 2: return "1:1";
        case 3: return "Stretch";
        default: return "4:3";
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
    if (g_page == Page::Main) CloseMenu();
    else SetPage(Page::Main);
}

void Activate(int dir /* -1 left, +1 right, 0 A/Enter */) {
    switch (g_page) {
        case Page::Main:
            if (dir != 0 && g_selection != kMainShowFps) return;
            switch (g_selection) {
                case kMainResume:     CloseMenu(); break;
                case kMainSaveStates: SetPage(Page::SaveStates); break;
                case kMainDisplay:    SetPage(Page::Display); break;
                case kMainControls:   SetPage(Page::Controls); break;
                case kMainCheats:     SetPage(Page::Cheats); break;
                case kMainRewind:
                    if (g_api && g_api->open_rewind && g_api->open_rewind()) {
                        CloseMenu();
                    } else {
                        ShowToast("Rewind is disabled in settings");
                    }
                    break;
                case kMainShowFps:
                    g_show_fps = !g_show_fps;
                    if (g_api && g_api->set_show_fps) g_api->set_show_fps(g_show_fps ? 1 : 0);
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
                g_save_slot = ((g_save_slot - 1 + step + 10) % 10) + 1;
                InvalidateThumbCache();
                return;
            }
            if (dir != 0) return;
            switch (g_selection) {
                case kSaveDoSave:
                    if (g_api && g_api->save_state && g_api->save_state(g_save_slot)) {
                        RefreshSlotCache();
                        InvalidateThumbCache();
                        char msg[64];
                        std::snprintf(msg, sizeof(msg), "Saved state to Slot %d", g_save_slot);
                        ShowToast(msg);
                        CloseMenu();
                    } else {
                        ShowToast("Failed to save state");
                    }
                    break;
                case kSaveDoLoad:
                    if (g_api && g_api->load_state && g_api->load_state(g_save_slot)) {
                        char msg[64];
                        std::snprintf(msg, sizeof(msg), "Loaded state from Slot %d", g_save_slot);
                        ShowToast(msg);
                        CloseMenu();
                    } else {
                        char msg[64];
                        std::snprintf(msg, sizeof(msg), "Slot %d is empty", g_save_slot);
                        ShowToast(msg);
                    }
                    break;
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
                        int next = (cur + (dir < 0 ? -1 : 1) + 4) % 4;
                        g_api->set_scanlines(next);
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
                case kDispBack:
                    if (dir == 0) SetPage(Page::Main);
                    break;
            }
            break;

        case Page::Controls:
            switch (g_selection) {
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
                        g_api->set_zr_fast_forward(!g_api->get_zr_fast_forward());
                    }
                    break;
                case kCtrlSelectShortcut:
                    if (g_api && g_api->get_select_shortcut && g_api->set_select_shortcut) {
                        int cur = g_api->get_select_shortcut();
                        int next = (cur + (dir < 0 ? -1 : 1) + 4) % 4;
                        g_api->set_select_shortcut(next);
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

void Row(const std::string &label, int index, float height) {
    const bool selected = (g_selection == index);
    ImGui::Selectable((label + "##qm_row" + std::to_string(index)).c_str(),
                      selected, ImGuiSelectableFlags_None, {0.0f, height});
    if (selected) ImGui::SetScrollHereY(0.5f);
}

void RowSetting(const char *name, const std::string &value, int index, float height) {
    const bool selected = (g_selection == index);
    ImVec2 pos = ImGui::GetCursorPos();
    ImGui::Selectable((std::string("##qm_set") + std::to_string(index)).c_str(),
                      selected, ImGuiSelectableFlags_None, {0.0f, height});
    if (selected) ImGui::SetScrollHereY(0.5f);
    float text_y = pos.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
    ImGui::SetCursorPos({pos.x + 8.0f, text_y});
    ImGui::TextUnformatted(name);
    float vw = ImGui::CalcTextSize(value.c_str()).x;
    ImGui::SetCursorPos({ImGui::GetWindowContentRegionMax().x - vw - 10.0f, text_y});
    ImGui::TextUnformatted(value.c_str());
    ImGui::SetCursorPos({pos.x, pos.y + height + ImGui::GetStyle().ItemSpacing.y});
}

void DrawMainPage(float row) {
    RowSetting("Resume Game", "", kMainResume, row);
    RowSetting("Save States", ">", kMainSaveStates, row);
    RowSetting("Display Options", ">", kMainDisplay, row);
    RowSetting("Controls & Speed", ">", kMainControls, row);
    RowSetting("Cheats & Quality of Life", ">", kMainCheats, row);
    RowSetting("Rewind Filmstrip", ">", kMainRewind, row);
    RowSetting("Show FPS", std::string("<  ") + (g_show_fps ? "Enabled" : "Disabled") + "  >", kMainShowFps, row);
    RowSetting("Reset Game", "", kMainReset, row);
    RowSetting("Return to Launcher", "", kMainLauncher, row);
    ImGui::Separator();
#if defined(__SWITCH__)
    CenteredText("D-Pad  Navigate    A  Select    B  Close    Minus + Plus  Toggle");
#else
    CenteredText("Arrows / D-Pad  Navigate    Enter / A  Select    Esc / B  Close    F7 / Select+Start  Toggle");
#endif
}

void DrawSaveStatesPage(float row, float scale, ImTextureID thumb_tex) {
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float gap = 20.0f * scale;
    const float right_w = 340.0f * scale;
    const float left_w = std::max(240.0f * scale, avail_w - right_w - gap);
    const float col_h = 330.0f * scale;

    ImGui::BeginChild("SaveStatesLeft", {left_w, col_h}, false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground |
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    char slot_val[48];
    std::snprintf(slot_val, sizeof(slot_val), "<  Slot %d  >", g_save_slot);
    RowSetting("Active Slot", slot_val, kSaveSlot, row);

    char save_lbl[64], load_lbl[64];
    std::snprintf(save_lbl, sizeof(save_lbl), "Save to Slot %d", g_save_slot);
    std::snprintf(load_lbl, sizeof(load_lbl), "Load from Slot %d", g_save_slot);
    RowSetting(save_lbl, "", kSaveDoSave, row);

    if (!g_slot_occupied[g_save_slot])
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 165, 180, 175));
    RowSetting(load_lbl, g_slot_occupied[g_save_slot] ? "Ready" : "Empty", kSaveDoLoad, row);
    if (!g_slot_occupied[g_save_slot])
        ImGui::PopStyleColor();

    RowSetting("Open Rewind Filmstrip", ">", kSaveRewind, row);
    RowSetting("Back", "", kSaveBack, row);
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    ImGui::BeginChild("SaveStatesPreview", {right_w, col_h}, false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground |
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    const float box_w = right_w - 4.0f * scale;
    const float box_h = box_w * (224.0f / 384.0f); /* 16:9 preview container */
    const ImVec2 box_p0 = ImGui::GetCursorScreenPos();
    const ImVec2 box_p1{box_p0.x + box_w, box_p0.y + box_h};
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(box_p0, box_p1, IM_COL32(3, 14, 24, 240), 8.0f * scale);
    if (g_thumb_has_image && thumb_tex != 0 && g_thumb_w > 0 && g_thumb_h > 0) {
        const float src_aspect = (float)g_thumb_w / (float)g_thumb_h;
        const float box_aspect = box_w / box_h;
        float dw = box_w - 4.0f * scale;
        float dh = box_h - 4.0f * scale;
        if (src_aspect < box_aspect) {
            dw = dh * src_aspect;
        } else {
            dh = dw / src_aspect;
        }
        ImVec2 ip0{box_p0.x + (box_w - dw) * 0.5f, box_p0.y + (box_h - dh) * 0.5f};
        ImVec2 ip1{ip0.x + dw, ip0.y + dh};
        dl->AddImage(thumb_tex, ip0, ip1);
    } else {
        const char *ph = g_slot_occupied[g_save_slot] ? "No Preview (Legacy)" : "Empty Slot";
        ImVec2 ts = ImGui::CalcTextSize(ph);
        dl->AddText({box_p0.x + (box_w - ts.x) * 0.5f, box_p0.y + (box_h - ts.y) * 0.5f},
                    IM_COL32(130, 175, 198, 200), ph);
    }
    dl->AddRect(box_p0, box_p1, IM_COL32(71, 190, 235, 220), 8.0f * scale, 0, 2.0f * scale);
    ImGui::Dummy({box_w, box_h + 10.0f * scale});
    char info_line[80];
    std::snprintf(info_line, sizeof(info_line), "Slot %d:  %s",
                  g_save_slot, g_slot_labels[g_save_slot]);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 255, 245));
    CenteredText(info_line);
    ImGui::PopStyleColor();
    ImGui::EndChild();

    ImGui::Separator();
    /* Compact slot occupancy overview */
    std::string occupied_summary = "Saved Slots: ";
    int count = 0;
    for (int s = 1; s <= 10; ++s) {
        if (g_slot_occupied[s]) {
            if (count > 0) occupied_summary += ", ";
            occupied_summary += std::to_string(s);
            count++;
        }
    }
    if (count == 0) occupied_summary += "None yet";
    ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.96f, 0.92f), "%s", occupied_summary.c_str());
    CenteredText("Left / Right  Slot 1-10    A  Confirm    B  Back");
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
    RowSetting("Show FPS",
               std::string("<  ") + (g_show_fps ? "Enabled" : "Disabled") + "  >",
               kDispShowFps, row);
    RowSetting("Back", "", kDispBack, row);
    ImGui::Separator();
    CenteredText("Left / Right or A  Change    B  Back");
}

void DrawControlsPage(float row) {
    const bool ff = (g_api && g_api->get_fast_forward) ? (g_api->get_fast_forward() != 0) : false;
    const int spd = (g_api && g_api->get_fast_forward_speed) ? g_api->get_fast_forward_speed() : 2;
    const bool zr = (g_api && g_api->get_zr_fast_forward) ? (g_api->get_zr_fast_forward() != 0) : true;
    const int sc  = (g_api && g_api->get_select_shortcut) ? g_api->get_select_shortcut() : 0;

    if (ff) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
    RowSetting("Fast-Forward (Toggle)",
               std::string("<  ") + (ff ? "Enabled" : "Disabled") + "  >",
               kCtrlFastForward, row);
    if (ff) ImGui::PopStyleColor();

    RowSetting("Fast-Forward Speed",
               std::string("<  ") + FastForwardSpeedLabel(spd) + "  >",
               kCtrlFastForwardSpeed, row);
#if defined(__SWITCH__)
    RowSetting("Hold ZR for Fast-Forward",
               std::string("<  ") + (zr ? "Enabled" : "Disabled") + "  >",
               kCtrlZrFastForward, row);
#else
    RowSetting("Hold ZR / R2 for Fast-Forward",
               std::string("<  ") + (zr ? "Enabled" : "Disabled") + "  >",
               kCtrlZrFastForward, row);
#endif
    RowSetting("Boy/Dog Swap Shortcut (Select)",
               std::string("<  ") + SelectShortcutLabel(sc) + "  >",
               kCtrlSelectShortcut, row);
    RowSetting("Back", "", kCtrlBack, row);
    ImGui::Separator();
    ImGui::TextDisabled("Boy/Dog Swap mirrors Select without triggering menu chords.");
#if defined(__SWITCH__)
    CenteredText("Quick Menu: Minus+Plus    Save States: Select+R    Turbo: Hold ZR");
#else
    CenteredText("Quick Menu: F7 / Select+Start    Save States: Select+R    Turbo: Tab / ZR");
#endif
}

void DrawCheatsPage(float row) {
    for (int c = 0; c < kCheatCount; ++c) {
        const bool on = CheatEnabled(c);
        if (on) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 235, 150, 255));
        Row(std::string(on ? "[ ON  ]  " : "[ off ]  ") + CheatName(c), c, row);
        if (on) ImGui::PopStyleColor();
    }
    Row("Back", kCheatCount, row);
    ImGui::Separator();
    ImGui::TextDisabled("Toggles apply immediately to live gameplay WRAM.");
    CenteredText("A  Toggle    B  Back");
}

void DrawOverlayUi(float fps, uint32_t now_ms, ImTextureID thumb_tex) {
    const ImGuiIO &io = ImGui::GetIO();
    const float base_scale = std::clamp(io.DisplaySize.y / 1080.0f, 0.55f, 1.0f);
    const float fit_scale = std::min(io.DisplaySize.x / 940.0f, io.DisplaySize.y / 690.0f);
    const float scale = std::clamp(std::min(base_scale, fit_scale), 0.35f, 1.0f);
    ImDrawList *fg = ImGui::GetForegroundDrawList();
    ImFont *font = ImGui::GetFont();
    const float text_size = 26.0f * scale;

    auto badge = [&](const char *text, ImVec2 origin, ImU32 bg, ImU32 border_col) {
        const ImVec2 extent = font->CalcTextSizeA(text_size, 1e9f, 0.0f, text);
        ImVec2 p0{origin.x - 10.0f * scale, origin.y - 5.0f * scale};
        ImVec2 p1{origin.x + extent.x + 10.0f * scale, origin.y + extent.y + 5.0f * scale};
        fg->AddRectFilled(p0, p1, bg, 6.0f * scale);
        if (border_col != 0)
            fg->AddRect(p0, p1, border_col, 6.0f * scale, 0, 1.5f * scale);
        fg->AddText(font, text_size, origin, IM_COL32(140, 235, 255, 255), text);
    };

    if (!g_visible) {
        float next_x = 16.0f * scale;
        if (g_show_fps) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.1f FPS", fps);
            badge(text, {next_x, 12.0f * scale}, IM_COL32(0, 0, 0, 150), 0);
            next_x += font->CalcTextSizeA(text_size, 1e9f, 0.0f, text).x + 30.0f * scale;
        }
        if (g_api && g_api->get_turbo_active && g_api->get_turbo_active()) {
            int spd = g_api->get_fast_forward_speed ? g_api->get_fast_forward_speed() : 2;
            char text[24];
            std::snprintf(text, sizeof(text), ">> %s", FastForwardSpeedLabel(spd));
            badge(text, {next_x, 12.0f * scale},
                  IM_COL32(7, 28, 44, 210), IM_COL32(71, 190, 235, 235));
        }
    }

    if (HasActiveToast(now_ms)) {
        const ImVec2 extent = font->CalcTextSizeA(text_size, 1e9f, 0.0f, g_toast_text);
        ImVec2 origin{(io.DisplaySize.x - extent.x) * 0.5f, 18.0f * scale};
        badge(g_toast_text, origin, IM_COL32(7, 28, 44, 236), IM_COL32(71, 190, 235, 255));
    }

    if (!g_visible) return;

    ImGui::GetBackgroundDrawList()->AddRectFilled({0.0f, 0.0f}, io.DisplaySize, IM_COL32(0, 0, 0, 132));
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({900.0f * scale, 650.0f * scale}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.96f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {30.0f * scale, 22.0f * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10.0f * scale, 6.0f * scale});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(7, 28, 44, 248));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(71, 190, 235, 255));
    ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(15, 89, 126, 245));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(15, 89, 126, 245));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(15, 89, 126, 245));
    ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(71, 190, 235, 110));

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;

    if (ImGui::Begin("Secret of Evermore Quick Menu", nullptr, flags)) {
        ImGui::SetWindowFontScale(scale); /* font loaded at 26 px for 1080p */
        const float row = (g_page == Page::Display || g_page == Page::Main)
                              ? (41.0f * scale) : (44.0f * scale);
        switch (g_page) {
            case Page::Main:       CenteredText("Quick Menu"); break;
            case Page::SaveStates: CenteredText("Save States"); break;
            case Page::Display:    CenteredText("Display Options"); break;
            case Page::Controls:   CenteredText("Controls & Speed"); break;
            case Page::Cheats:     CenteredText("Cheats & Quality of Life"); break;
        }
        ImGui::Separator();
        switch (g_page) {
            case Page::Main:       DrawMainPage(row); break;
            case Page::SaveStates: DrawSaveStatesPage(row, scale, thumb_tex); break;
            case Page::Display:    DrawDisplayPage(row); break;
            case Page::Controls:   DrawControlsPage(row); break;
            case Page::Cheats:     DrawCheatsPage(row); break;
        }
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

    /* Load the launcher's LatoLatin-Bold.ttf at 26px (matching Shaolin Monks). */
    const char *font_candidates[] = {
        "assets/fonts/LatoLatin-Bold.ttf",
        "assets/common/fonts/LatoLatin-Bold.ttf",
    };
    bool font_loaded = false;
    for (const char *path : font_candidates) {
        FILE *f = std::fopen(path, "rb");
        if (f) {
            std::fclose(f);
            if (io.Fonts->AddFontFromFileTTF(path, 26.0f)) {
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
    if (!g_visible && !g_show_fps && !turbo_on && !HasActiveToast(now_ms)) return;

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
    if (!g_visible && !g_show_fps && !turbo_on && !HasActiveToast(now_ms)) return;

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

void SoeQuickMenu_Update(uint32_t pad, uint32_t now_ms, int key_down) {
    if (!g_visible) return;

    /* Keyboard shortcuts (for desktop/USB keyboard) */
    if (key_down != 0) {
        const int count = std::max(1, ItemCount());
        switch (key_down) {
            case SDLK_UP:        g_selection = (g_selection + count - 1) % count; return;
            case SDLK_DOWN:      g_selection = (g_selection + 1) % count; return;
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

    /* Minus + Plus toggles menu closed */
    if ((pad & kChordOpen) == kChordOpen && (down & kChordOpen)) {
        CloseMenu();
        return;
    }

    /* D-Pad / Stick auto-repeat for Up/Down/Left/Right */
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
        return;
    }
    if (act & SNES_PAD_DOWN) {
        g_selection = (g_selection + 1) % count;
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

} /* extern "C" */
