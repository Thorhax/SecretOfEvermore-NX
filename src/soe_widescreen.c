#include "soe_widescreen.h"

#include <stdio.h>
#include <string.h>

#include "snes/ppu.h"
#include "snes/snes.h"
#include "widescreen.h"

SoeWidescreenConfig g_soe_widescreen = {
    .enabled         = true,
    .aspect          = SOE_ASPECT_16_9,
    .extra_width     = 64,     /* 64 per side: 256 + 128 = 384x224 (16:9 on SNES) */
    .prestream_tiles = true,
    .hud_anchored    = true,
};

void SoeWidescreen_Init(void) {
    g_ws_extra = g_soe_widescreen.enabled ? g_soe_widescreen.extra_width : 0;
    g_ws_active = g_soe_widescreen.enabled;
}

void SoeWidescreen_SetEnabled(bool enabled) {
    g_soe_widescreen.enabled = enabled;
    g_ws_extra = enabled ? g_soe_widescreen.extra_width : 0;
    g_ws_active = enabled;
}

void SoeWidescreen_SetAspect(SoeAspectMode aspect) {
    g_soe_widescreen.aspect = aspect;
}

void SoeWidescreen_SetPrestreamTiles(bool enabled) {
    g_soe_widescreen.prestream_tiles = enabled;
}

void SoeWidescreen_SetHudAnchored(bool enabled) {
    g_soe_widescreen.hud_anchored = enabled;
}

void SoeWidescreen_PrepareFrame(int dw, int dh, int *w, int *h) {
    (void)dw; (void)dh;
    if (g_soe_widescreen.enabled && g_soe_widescreen.aspect == SOE_ASPECT_16_9) {
        *w = 256 + (2 * g_soe_widescreen.extra_width); /* 384 */
        *h = 224;
    } else {
        *w = 256;
        *h = 224;
    }
}

static inline uint16_t soe_wram_u16(const uint8_t *ram, uint32_t addr) {
    return (uint16_t)ram[addr] | ((uint16_t)ram[addr + 1] << 8);
}

static bool SoeWidescreen_IsGameplay(Ppu *ppu, Snes *snes) {
    if (!snes || !snes->ram || !ppu) return false;

    /* Only widen SNES Mode 1 gameplay screens. Mode 4 (file select, naming
     * screen, status/alchemy menus) and other non-Mode-1 screens must stay
     * centered with clean pillarboxes. */
    if ((ppu->bgmode & 7) != 1) return false;

    /* During forced blank transitions keep margins black/centered. */
    if ((ppu->inidisp & 0x80) != 0) return false;

    /* World map BG2 must be mapped and active. */
    if (ppu->bgXsc[1] == 0) return false;

    /* Map ID at $7E:0ADB: 0x0061 is the intro/title screen sequence (loaded
     * from $92:8006 at C0:B3A4). Note: Map 0x0000 is a valid Omnitopia map, so
     * cold-boot safety relies on boy_ent and boy_max_hp below. */
    uint16_t map_id = soe_wram_u16(snes->ram, 0x0ADB);
    if (map_id == 0x0061) return false;

    /* Require valid live Boy entity & Max HP ($7E:4E89, $7E:0A35). */
    uint16_t boy_ent = soe_wram_u16(snes->ram, 0x4E89);
    uint16_t boy_max_hp = soe_wram_u16(snes->ram, 0x0A35);
    if (boy_ent == 0 || boy_max_hp == 0 || boy_max_hp > 999) return false;

    return true;
}

/* Pre-stream strictly off-screen 16x16 map tiles into the 32x32 (512x512 px)
 * BG1 and BG2 VRAM tilemap rings from the decompressed map table in WRAM bank
 * $7F ($7F:0000). Native SNES only streams ~17 columns around the 256px view;
 * writing the 4 extra columns on each side fills the full 384x224 16:9 field
 * without touching the native viewport (preserving dynamic switches/chests). */
static void SoeWidescreen_PrestreamTiles(Ppu *ppu, Snes *snes,
                                         uint16_t map_w_px,
                                         uint16_t cam_x, uint16_t cam_y,
                                         int left_px, int right_px) {
    /* Secret of Evermore gameplay maps use 32x32 16x16-tile BG1/BG2 tilemaps. */
    if ((ppu->bgmode & 0x30) != 0x30) return;
    if ((ppu->bgXsc[0] & 3) != 0 || (ppu->bgXsc[1] & 3) != 0) return;

    uint16_t map_tiles_w = soe_wram_u16(snes->ram, 0x08EE);
    uint16_t map_tiles_h = soe_wram_u16(snes->ram, 0x08F0);
    if (map_tiles_w <= 16 || map_tiles_w > 256 ||
        map_tiles_h == 0 || map_tiles_h > 256)
        return;
    if ((uint32_t)map_tiles_w * 16u != (uint32_t)map_w_px) return;
    if ((uint32_t)map_tiles_w * (uint32_t)map_tiles_h * 2u > 0x10000u) return;

    uint32_t bg1_base = ((uint32_t)(ppu->bgXsc[0] & 0xFC)) << 8;
    uint32_t bg2_base = ((uint32_t)(ppu->bgXsc[1] & 0xFC)) << 8;
    if (bg1_base == bg2_base ||
        bg1_base + 1024u > 0x8000u ||
        bg2_base + 1024u > 0x8000u)
        return;

    const uint8_t *ram7f = snes->ram + 0x10000;
    int tx_cam = (int)(cam_x >> 4);
    int ty_cam = (int)(cam_y >> 4);
    int ty_start = ty_cam > 0 ? ty_cam - 1 : 0;
    int ty_end = ty_cam + 15;
    if (ty_end >= (int)map_tiles_h) ty_end = (int)map_tiles_h - 1;

    /* Left margin: columns strictly left of tx_cam (up to 4 tiles = 64 px). */
    if (left_px > 0) {
        int tx_l0 = tx_cam - 4;
        if (tx_l0 < 0) tx_l0 = 0;
        int tx_l1 = tx_cam - 1;
        for (int ty = ty_start; ty <= ty_end; ++ty) {
            uint32_t row_off = (uint32_t)ty * (uint32_t)map_tiles_w;
            uint32_t vrow = ((uint32_t)(ty & 31)) << 5;
            for (int tx = tx_l0; tx <= tx_l1; ++tx) {
                uint16_t rec_off = soe_wram_u16(ram7f, (row_off + (uint32_t)tx) * 2u);
                if (rec_off <= 0xFFFCu) {
                    uint32_t vidx = vrow + (uint32_t)(tx & 31);
                    ppu->vram[bg1_base + vidx] = soe_wram_u16(ram7f, rec_off);
                    ppu->vram[bg2_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + 2u);
                }
            }
        }
    }

    /* Right margin: columns strictly right of the native 256px viewport. */
    if (right_px > 0) {
        int tx_r0 = tx_cam + ((cam_x & 15u) ? 17 : 16);
        int tx_r1 = tx_cam + 20;
        if (tx_r1 >= (int)map_tiles_w) tx_r1 = (int)map_tiles_w - 1;
        for (int ty = ty_start; ty <= ty_end; ++ty) {
            uint32_t row_off = (uint32_t)ty * (uint32_t)map_tiles_w;
            uint32_t vrow = ((uint32_t)(ty & 31)) << 5;
            for (int tx = tx_r0; tx <= tx_r1; ++tx) {
                uint16_t rec_off = soe_wram_u16(ram7f, (row_off + (uint32_t)tx) * 2u);
                if (rec_off <= 0xFFFCu) {
                    uint32_t vidx = vrow + (uint32_t)(tx & 31);
                    ppu->vram[bg1_base + vidx] = soe_wram_u16(ram7f, rec_off);
                    ppu->vram[bg2_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + 2u);
                }
            }
        }
    }
}

/* Secret of Evermore fills unused BG3 cells with transparent space tile 0x3FF.
 * In normal gameplay, rows 24..27 cols 3..12 hold Boy's HP/Stamina box, cols
 * 19..28 hold Dog's HP/Stamina box, and center cols 14..17 are all 0x3FF. If
 * any center tile in rows 24..27 is non-blank, a dialog box or banner is open
 * and BG3/OAM must stay centered rather than split to the 16:9 corners. */
static bool SoeWidescreen_HasBottomCenterBg3(const Ppu *ppu) {
    uint32_t bg3_base = ((uint32_t)(ppu->bgXsc[2] & 0xFC)) << 8;
    if (bg3_base + 1024u > 0x8000u) return true;
    for (uint32_t row = 24; row <= 27; ++row) {
        uint32_t rbase = bg3_base + (row << 5);
        for (uint32_t col = 14; col <= 17; ++col) {
            uint16_t tile = ppu->vram[rbase + col] & 0x03FFu;
            if (tile != 0x03FFu && tile != 0x0000u) {
                return true;
            }
        }
    }
    return false;
}

static bool SoeWidescreen_IsHudPortraitOam(const Ppu *ppu, uint8_t slot, bool is_right) {
    uint16_t xy = ppu->oam[(size_t)slot * 2u];
    uint8_t x = (uint8_t)(xy & 0xFFu);
    uint8_t y = (uint8_t)(xy >> 8);
    if (y < 190u || y > 224u) return false;
    return is_right ? (x >= 200u) : (x <= 48u);
}

void SoeWidescreen_ApplyPpu(Ppu *ppu, Snes *snes) {
    if (!ppu) return;

    /* Always reset OAM HUD shift slots before computing this frame's policy. */
    PpuSetWsHudOamBand(ppu, 0, 0, 0);
    PpuSetWsHudOamShiftRange(ppu, 0, 0);
    PpuSetWsHudOamShiftRange2(ppu, 0, 0);

    if (!g_soe_widescreen.enabled || g_soe_widescreen.aspect != SOE_ASPECT_16_9) {
        PpuSetExtraSpace(ppu, 0);
        return;
    }

    uint16_t extra = (uint16_t)g_soe_widescreen.extra_width;

    if (!SoeWidescreen_IsGameplay(ppu, snes)) {
        PpuSetExtraSpaceCentered(ppu, extra);
        return;
    }

    /* Secret of Evermore renders gameplay maps with 16x16 tiles on BG1/BG2
     * (bgmode bit 5 = 0x20), so even a 32x32 tilemap (bgXsc[1] = 0x04) spans
     * 512x512 pixels. Check whether the tilemap is >= 512px wide (either big
     * tiles OR 64-tile width) AND the current map width ($7E:08F2) exceeds 256. */
    bool tilemap_512 = ((ppu->bgmode & 0x20) != 0) || ((ppu->bgXsc[1] & 1) != 0);
    uint16_t map_w = soe_wram_u16(snes->ram, 0x08F2);
    uint16_t max_cam_x = soe_wram_u16(snes->ram, 0x08F6);
    uint16_t cam_x = soe_wram_u16(snes->ram, 0x0059);
    uint16_t cam_y = soe_wram_u16(snes->ram, 0x005B);

    if (!tilemap_512 || map_w <= 256 || max_cam_x == 0 || map_w > 8192) {
        PpuSetExtraSpaceCentered(ppu, extra);
        return;
    }

    /* Clamp left and right margins to the authored map bounds so the camera
     * never exposes wrapped tiles past the left or right edge of the room. */
    int left = (int)cam_x;
    if (left > (int)extra) left = (int)extra;
    if (left < 0) left = 0;

    int right = (cam_x <= max_cam_x) ? (int)(max_cam_x - cam_x) : 0;
    if (right > (int)extra) right = (int)extra;
    if (right < 0) right = 0;

    if (left == 0 && right == 0) {
        PpuSetExtraSpaceCentered(ppu, extra);
        return;
    }

    if (g_soe_widescreen.prestream_tiles) {
        SoeWidescreen_PrestreamTiles(ppu, snes, map_w, cam_x, cam_y, left, right);
    }

    PpuSetExtraSpaceCentered(ppu, extra);
    PpuSetExtraSideSpace(ppu, left, right, 0);

    /* Corner-anchored 16:9 HUD: split BG3 bottom status strip (rows 24..27,
     * scanlines 192..224) and Boy/Dog OAM portrait slots (0 and 1) out to the
     * visible 16:9 left/right edges while keeping dialog boxes centered. */
    if (g_soe_widescreen.hud_anchored && !SoeWidescreen_HasBottomCenterBg3(ppu)) {
        bool shift_boy = SoeWidescreen_IsHudPortraitOam(ppu, 0, false);
        bool shift_dog = SoeWidescreen_IsHudPortraitOam(ppu, 1, true);
        if (shift_boy || shift_dog) {
            PpuSetWidescreenLayerAnchorBand(ppu, 2 /* BG3 */, 192, 225, 112, 144);
            PpuSetWsHudOamBand(ppu, 225, 112, 144);
            if (shift_boy) PpuSetWsHudOamShiftRange(ppu, 0, 1);
            if (shift_dog) PpuSetWsHudOamShiftRange2(ppu, 1, 1);
        }
    }
}
