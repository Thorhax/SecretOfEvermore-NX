#ifndef SOE_QUICK_MENU_H
#define SOE_QUICK_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SnesDesktopHostOverlayApi;

void     SoeQuickMenu_OnSdlRendererInit(void *sdl_window, void *sdl_renderer,
                                        const struct SnesDesktopHostOverlayApi *api);
void     SoeQuickMenu_OnSdlRendererDestroy(void);
void     SoeQuickMenu_OnSdlPresent(void *sdl_window, void *sdl_renderer, float fps);

void     SoeQuickMenu_OnGlInit(void *sdl_window, void *gl_context,
                               const struct SnesDesktopHostOverlayApi *api);
void     SoeQuickMenu_OnGlDestroy(void);
void     SoeQuickMenu_OnGlPresent(void *sdl_window, void *gl_context, float fps);

int      SoeQuickMenu_PollOpen(uint32_t human_pad, int hotkey_pressed);
uint32_t SoeQuickMenu_FilterInput(uint32_t pad);
void     SoeQuickMenu_Update(uint32_t pad, uint32_t now_ms, int key_down);
void     SoeQuickMenu_HandlePointer(float x, float y, int pressed, int released);
int      SoeQuickMenu_IsOpen(void);
void     SoeQuickMenu_Close(void);
void     SoeQuickMenu_ShowSpellBanner(const char *spell_name, int level, int is_multi_target);

#ifdef __cplusplus
}
#endif

#endif /* SOE_QUICK_MENU_H */
