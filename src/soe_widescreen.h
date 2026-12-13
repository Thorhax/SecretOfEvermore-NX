#ifndef SOE_WIDESCREEN_H
#define SOE_WIDESCREEN_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Ppu;
struct Snes;

typedef enum SoeAspectMode {
    SOE_ASPECT_4_3 = 0,
    SOE_ASPECT_16_9 = 1,
} SoeAspectMode;

typedef struct SoeWidescreenConfig {
    bool enabled;
    SoeAspectMode aspect;
    int extra_width;       /* Margin per side (e.g. 64 for 384x224 16:9) */
    bool prestream_tiles;    /* Pre-stream off-screen 16:9 BG1/BG2 columns from $7F */
    bool hud_anchored;       /* Anchor Boy/Dog bottom HUD bars & portraits to 16:9 corners */
    bool soft_mode7_horizon; /* Attenuate bright additive Mode 7 horizon glare */
} SoeWidescreenConfig;

extern SoeWidescreenConfig g_soe_widescreen;

void SoeWidescreen_Init(void);
void SoeWidescreen_InstallOamHooks(void);
void SoeWidescreen_ResetOamHooks(void);
void SoeWidescreen_BeginFrame(struct Snes *snes);
void SoeWidescreen_SetEnabled(bool enabled);
void SoeWidescreen_SetAspect(SoeAspectMode aspect);
void SoeWidescreen_SetPrestreamTiles(bool enabled);
void SoeWidescreen_SetHudAnchored(bool enabled);
void SoeWidescreen_SetSoftMode7Horizon(bool enabled);
void SoeWidescreen_PrepareFrame(int dw, int dh, int *w, int *h);
void SoeWidescreen_ApplyPpu(struct Ppu *ppu, struct Snes *snes);

#ifdef __cplusplus
}
#endif

#endif /* SOE_WIDESCREEN_H */
