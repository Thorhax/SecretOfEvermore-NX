#include "soe_widescreen.h"

#include <stdio.h>
#include <string.h>

#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "snes/cart.h"
#include "snes/interp_bridge.h"
#include "snes/ppu.h"
#include "snes/snes.h"
#include "widescreen.h"

SoeWidescreenConfig g_soe_widescreen = {
    .enabled            = true,
    .aspect             = SOE_ASPECT_16_9,
    .extra_width        = 64,     /* 64 per side: 256 + 128 = 384x224 (16:9 on SNES) */
    .prestream_tiles    = true,
    .hud_anchored       = true,
    .soft_mode7_horizon = true,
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

void SoeWidescreen_SetSoftMode7Horizon(bool enabled) {
    g_soe_widescreen.soft_mode7_horizon = enabled;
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
     * screen, status/alchemy menus), Mode 7 (Podunk/Windwalker/Rocket flights),
     * and other non-Mode-1 screens stay centered with clean pillarboxes. */
    if ((ppu->bgmode & 7) != 1) return false;

    /* During forced blank or full fade-to-black transitions keep margins black. */
    if ((ppu->inidisp & 0x80) != 0 || (ppu->inidisp & 0x0Fu) == 0) return false;

    /* Keep mosaic warp / boss transition effects cleanly framed. Ignore
     * BG1-only subscreen flicker mosaic (Dark Forest torchlight $2106=0x11..0x31)
     * where world ground BG2 (bit 1) is unmosaicked. */
    if ((ppu->mosaic & 0xF0u) != 0 && (ppu->mosaic & 0x02u) != 0) return false;

    /* Keep HDMA circle wipes, dark-cave torchlight spotlights, and partial
     * boss-arena window clips cleanly framed so unmasked tiles never leak into
     * the 16:9 side margins. */
    if ((ppu->screenWindowed[0] & 0x03u) != 0) {
        bool w1_partial = (ppu->window1left > 0 && ppu->window1left <= ppu->window1right &&
                           ppu->window1right < 255);
        bool w2_partial = (ppu->window2left > 0 && ppu->window2left <= ppu->window2right &&
                           ppu->window2right < 255);
        if (w1_partial || w2_partial) return false;
    }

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

/* Pre-stream strictly off-screen 16x16 map tiles for a single BG layer (BG1 or
 * BG2) into its 32x32 (512x512 px) VRAM tilemap ring from WRAM bank $7F.
 * Supports both 1:1 world layers and independently-scrolling parallax layers
 * (e.g. 1.25x Jungle overhead leaf canopies on BG1). When verify_vram_match is
 * set (layer scroll differs from world camera), checks the native 4:3 interior
 * VRAM against $7F:0000 first so giant BG boss arenas (Thraxx, Megataur,
 * Mungola, Aquagoth, Vigor, Carltron's Robot) are never touched. */
static void SoeWidescreen_PrestreamLayer(Ppu *ppu, const uint8_t *ram7f,
                                         uint32_t bg_base, uint32_t rec_delta,
                                         uint16_t map_tiles_w, uint16_t map_tiles_h,
                                         int tx_min, int tx_max,
                                         int layer_x, int layer_y,
                                         int left_px, int right_px,
                                         bool verify_vram_match) {
    if (layer_x < 0 || layer_y < 0) return;
    int tx_cam = layer_x >> 4;
    int ty_cam = layer_y >> 4;
    if (tx_cam >= (int)map_tiles_w || ty_cam >= (int)map_tiles_h) return;

    if (verify_vram_match) {
        int vx0 = tx_cam + 1;
        int vx1 = tx_cam + 14;
        int vy0 = ty_cam + 1;
        int vy1 = ty_cam + 12;
        if (vx0 < 0) vx0 = 0;
        if (vy0 < 0) vy0 = 0;
        if (vx1 >= (int)map_tiles_w) vx1 = (int)map_tiles_w - 1;
        if (vy1 >= (int)map_tiles_h) vy1 = (int)map_tiles_h - 1;
        int checked = 0;
        int mismatches = 0;
        for (int ty = vy0; ty <= vy1; ++ty) {
            uint32_t row_off = (uint32_t)ty * (uint32_t)map_tiles_w;
            uint32_t vrow = ((uint32_t)(ty & 31)) << 5;
            for (int tx = vx0; tx <= vx1; ++tx) {
                uint16_t rec_off = soe_wram_u16(ram7f, (row_off + (uint32_t)tx) * 2u);
                if (rec_off > 0xFFFCu) return;
                uint16_t expect = soe_wram_u16(ram7f, (uint32_t)rec_off + rec_delta);
                uint32_t vidx = vrow + (uint32_t)(tx & 31);
                ++checked;
                if (ppu->vram[bg_base + vidx] != expect) {
                    if (++mismatches > 4) return;
                }
            }
        }
        if (checked < 64) return;
    }

    int ty_start = ty_cam > 0 ? ty_cam - 1 : 0;
    int ty_end = ty_cam + 15;
    if (ty_end >= (int)map_tiles_h) ty_end = (int)map_tiles_h - 1;

    /* Left margin: all visible tile columns strictly left of tx_cam (up to 8
     * tiles when asymmetrically edge-clamped at a room's right boundary). */
    if (left_px > 0) {
        int left_edge_px = layer_x - left_px;
        int tx_l0 = (left_edge_px > 0) ? (left_edge_px >> 4) : 0;
        if (tx_l0 < tx_min) tx_l0 = tx_min;
        int tx_l1 = tx_cam - 1;
        if (tx_l1 > tx_max) tx_l1 = tx_max;
        for (int ty = ty_start; ty <= ty_end; ++ty) {
            uint32_t row_off = (uint32_t)ty * (uint32_t)map_tiles_w;
            uint32_t vrow = ((uint32_t)(ty & 31)) << 5;
            for (int tx = tx_l0; tx <= tx_l1; ++tx) {
                uint16_t rec_off = soe_wram_u16(ram7f, (row_off + (uint32_t)tx) * 2u);
                if (rec_off <= 0xFFFCu) {
                    uint32_t vidx = vrow + (uint32_t)(tx & 31);
                    ppu->vram[bg_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + rec_delta);
                }
            }
        }
    }

    /* Right margin: all visible tile columns from tx_cam + 16 out to the
     * visible 16:9 right edge (up to 8 tiles when edge-clamped on the left).
     * Always include tx_cam + 16 so vertical scrolling never leaves a 1-tile
     * seam between native row streaming and the widened right margin. */
    if (right_px > 0) {
        int tx_r0 = tx_cam + 16;
        if (tx_r0 < tx_min) tx_r0 = tx_min;
        int right_edge_px = layer_x + 256 + right_px - 1;
        int tx_r1 = (right_edge_px >= 0) ? (right_edge_px >> 4) : 0;
        if (tx_r1 > tx_max) tx_r1 = tx_max;
        for (int ty = ty_start; ty <= ty_end; ++ty) {
            uint32_t row_off = (uint32_t)ty * (uint32_t)map_tiles_w;
            uint32_t vrow = ((uint32_t)(ty & 31)) << 5;
            for (int tx = tx_r0; tx <= tx_r1; ++tx) {
                uint16_t rec_off = soe_wram_u16(ram7f, (row_off + (uint32_t)tx) * 2u);
                if (rec_off <= 0xFFFCu) {
                    uint32_t vidx = vrow + (uint32_t)(tx & 31);
                    ppu->vram[bg_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + rec_delta);
                }
            }
        }
    }
}

/* Pre-stream strictly off-screen 16x16 map tiles into the 32x32 (512x512 px)
 * BG1 and BG2 VRAM tilemap rings from the decompressed map table in WRAM bank
 * $7F ($7F:0000). Native SNES only streams ~17 columns around the 256px view;
 * writing every visible side-margin column (up to 8 tiles when edge-clamped
 * asymmetrically, total <= 25 columns inside the 32-tile ring) fills the full
 * 384x224 16:9 field for both 1:1 ground layers and parallax canopy layers. */
static void SoeWidescreen_PrestreamTiles(Ppu *ppu, Snes *snes,
                                         uint16_t map_w_px,
                                         uint16_t room_left, uint16_t room_right,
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
    int tx_room_min = (int)(room_left >> 4);
    int tx_room_max = (room_right > 0) ? (int)((room_right - 1u) >> 4) : ((int)map_tiles_w - 1);
    if (tx_room_min < 0) tx_room_min = 0;
    if (tx_room_max >= (int)map_tiles_w) tx_room_max = (int)map_tiles_w - 1;

    /* Stream BG1 ($010E/$0110, rec+0) and BG2 ($0112/$0114, rec+2) each at its
     * own exact rendered world scroll. Parallax layers (e.g. 1.25x overhead
     * foliage on BG1) use the full [0 .. map_tiles_w-1] tilemap extent and
     * verify interior VRAM parity against $7F:0000 to protect BG boss arenas.
     * On mid-frame horizontal raster-IRQ maps ($7E:241F >= 3, e.g. Nobilia
     * Colosseum multi-band crowd parallax), ppu->hScroll at V=225 holds the
     * bottom crowd band rather than the arena floor, so trust WRAM wx directly
     * when dy matches. */
    static const uint16_t kScrollXAddr[2] = { 0x010Eu, 0x0112u };
    static const uint16_t kScrollYAddr[2] = { 0x0110u, 0x0114u };
    const uint32_t bg_bases[2] = { bg1_base, bg2_base };
    const bool has_hscroll_irq = (snes->ram[0x241F] >= 3u);

    for (int layer = 0; layer < 2; ++layer) {
        uint16_t wx = soe_wram_u16(snes->ram, kScrollXAddr[layer]);
        uint16_t wy = soe_wram_u16(snes->ram, kScrollYAddr[layer]);
        int dx = (int)((ppu->hScroll[layer] - wx) & 0x1FFu);
        if (dx > 256) dx -= 512;
        int dy = (int)((ppu->vScroll[layer] - wy) & 0x1FFu);
        if (dy > 256) dy -= 512;
        if (dy < -24 || dy > 24)
            continue;
        if (dx < -24 || dx > 24) {
            if (!has_hscroll_irq)
                continue;
            dx = 0;
        } else if (has_hscroll_irq) {
            /* Mid-frame H-scroll IRQ may also have shifted ppu->hScroll by
             * <= 24 px (e.g. Colosseum crowd near top/left); keep arena wx. */
            dx = 0;
        }

        int rx = (int)(int16_t)wx + dx;
        int ry = (int)(int16_t)wy + 1 + dy;
        bool is_1to1 = (rx >= (int)cam_x - 24 && rx <= (int)cam_x + 24 &&
                        ry >= (int)cam_y - 24 && ry <= (int)cam_y + 24);
        int tx_min = is_1to1 ? tx_room_min : 0;
        int tx_max = is_1to1 ? tx_room_max : ((int)map_tiles_w - 1);

        SoeWidescreen_PrestreamLayer(ppu, ram7f, bg_bases[layer],
                                     (uint32_t)layer * 2u,
                                     map_tiles_w, map_tiles_h,
                                     tx_min, tx_max, rx, ry,
                                     left_px, right_px, !is_1to1);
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

/* Locate Boy (left) or Dog (right) 16x16 HUD portrait OAM slot.
 * In normal gameplay they live at slots 0 and 1, but when a Ring Menu opens,
 * Ring icons allocate slots 0..N and shift the portraits down (e.g. 4/5 or
 * 10/11). Scanning OAM keeps both portraits and BG3 HP frames corner-anchored
 * in 16:9 instead of snapping back to 4:3 when menus open. */
static int SoeWidescreen_FindHudPortraitOam(const Ppu *ppu, bool is_right) {
    uint8_t expect_tile = is_right ? 0x82u : 0x80u;
    for (int slot = 0; slot < 128; ++slot) {
        uint8_t hi = ppu->highOam[slot >> 2];
        uint8_t shift = (uint8_t)((slot & 3) * 2);
        if ((hi >> shift) & 1u) continue;          /* must have high-X = 0 */
        if (((hi >> (shift + 1)) & 1u) == 0u) continue; /* 16x16 portrait */

        uint16_t xy = ppu->oam[(size_t)slot * 2u];
        uint8_t x = (uint8_t)(xy & 0xFFu);
        uint8_t y = (uint8_t)(xy >> 8);
        if (y < 190u || y > 220u) continue;
        if (is_right ? (x < 200u) : (x > 48u)) continue;

        uint16_t ta = ppu->oam[(size_t)slot * 2u + 1u];
        uint8_t tile = (uint8_t)(ta & 0xFFu);
        uint8_t attr = (uint8_t)(ta >> 8);
        if ((attr & 0x30u) != 0x30u) continue;     /* priority 3 (HUD) */
        if (tile == expect_tile || slot == (is_right ? 1 : 0)) {
            return slot;
        }
    }
    return -1;
}

static bool SoeWidescreen_HasBottomOuterBg3(const Ppu *ppu) {
    uint32_t bg3_base = ((uint32_t)(ppu->bgXsc[2] & 0xFC)) << 8;
    if (bg3_base + 1024u > 0x8000u) return true;
    for (uint32_t row = 24; row <= 27; ++row) {
        uint32_t rbase = bg3_base + (row << 5);
        for (uint32_t col = 2; col <= 7; ++col) {
            uint16_t tile = ppu->vram[rbase + col] & 0x03FFu;
            if (tile != 0x03FFu && tile != 0x0000u) return true;
        }
        for (uint32_t col = 24; col <= 29; ++col) {
            uint16_t tile = ppu->vram[rbase + col] & 0x03FFu;
            if (tile != 0x03FFu && tile != 0x0000u) return true;
        }
    }
    return false;
}

static int SoeWidescreen_FindSoloBoyPortraitOam(const Ppu *ppu) {
    for (int slot = 0; slot < 128; ++slot) {
        uint8_t hi = ppu->highOam[slot >> 2];
        uint8_t shift = (uint8_t)((slot & 3) * 2);
        if ((hi >> shift) & 1u) continue;
        if (((hi >> (shift + 1)) & 1u) == 0u) continue;
        uint16_t xy = ppu->oam[(size_t)slot * 2u];
        uint8_t x = (uint8_t)(xy & 0xFFu);
        uint8_t y = (uint8_t)(xy >> 8);
        if (y < 190u || y > 220u) continue;
        if (x < 56u || x > 96u) continue;
        uint16_t ta = ppu->oam[(size_t)slot * 2u + 1u];
        uint8_t tile = (uint8_t)(ta & 0xFFu);
        uint8_t attr = (uint8_t)(ta >> 8);
        if ((attr & 0x30u) != 0x30u) continue;
        if (tile == 0x80u || slot == 0) return slot;
    }
    return -1;
}

static bool SoeWidescreen_ComputeMargins(const Ppu *ppu, const Snes *snes,
                                         bool use_ppu_scroll,
                                         int *out_left, int *out_right,
                                         uint16_t *out_map_w,
                                         uint16_t *out_room_left,
                                         uint16_t *out_room_right,
                                         uint16_t *out_cam_x,
                                         uint16_t *out_cam_y) {
    *out_left = 0;
    *out_right = 0;
    if (!g_soe_widescreen.enabled || g_soe_widescreen.aspect != SOE_ASPECT_16_9)
        return false;
    if (!SoeWidescreen_IsGameplay((Ppu *)ppu, (Snes *)snes))
        return false;

    uint16_t extra = (uint16_t)g_soe_widescreen.extra_width;
    bool tilemap_512 = ((ppu->bgmode & 0x20) != 0) || ((ppu->bgXsc[1] & 1) != 0);
    uint16_t map_w = soe_wram_u16(snes->ram, 0x08F2);
    uint16_t max_cam_x = soe_wram_u16(snes->ram, 0x08F6);
    uint16_t cam_x = soe_wram_u16(snes->ram, 0x0059);
    uint16_t cam_y = soe_wram_u16(snes->ram, 0x005B);

    if (!tilemap_512 || map_w <= 256 || max_cam_x == 0 || map_w > 8192)
        return false;

    /* At PPU render time (V=225 before next NMI), ppu->hScroll/vScroll carry
     * the scroll latched during this field's VBlank while WRAM $0059/$005B may
     * already have advanced for the next field. Reconstruct the exact rendered
     * world camera from BG2 (arena background) or BG1 when within +/-24px so
     * edge clamping and tile pre-streaming never have a 1-frame scroll skew. */
    if (use_ppu_scroll) {
        const bool has_hscroll_irq = (snes->ram[0x241F] >= 3u);
        int layer = 1;
        int dx = has_hscroll_irq ? 0 : (int)((ppu->hScroll[layer] - cam_x) & 0x1FFu);
        if (dx > 256) dx -= 512;
        int dy = (int)((ppu->vScroll[layer] - cam_y) & 0x1FFu);
        if (dy > 256) dy -= 512;
        if (dx < -24 || dx > 24 || dy < -24 || dy > 24) {
            layer = 0;
            dx = has_hscroll_irq ? 0 : (int)((ppu->hScroll[layer] - cam_x) & 0x1FFu);
            if (dx > 256) dx -= 512;
            dy = (int)((ppu->vScroll[layer] - cam_y) & 0x1FFu);
            if (dy > 256) dy -= 512;
        }
        if (dx >= -24 && dx <= 24 && dy >= -24 && dy <= 24) {
            int rx = (int)cam_x + dx;
            int ry = (int)cam_y + dy;
            if (rx < 0) rx = 0;
            if (rx > (int)map_w) rx = (int)map_w;
            if (ry < 0) ry = 0;
            cam_x = (uint16_t)rx;
            cam_y = (uint16_t)ry;
        }
    }

    /* Respect the game's authored room/camera horizontal bounds ($7E:23E9 left,
     * $7E:23ED right, enforced by $90:94E2 / $90:94F6). This prevents bleeding
     * into adjacent rooms on shared interior sheets (e.g. Nobilia Inn) and
     * hides unpainted off-map border columns (e.g. Desert of Doom col 0 & 83+). */
    uint16_t room_left = soe_wram_u16(snes->ram, 0x23E9);
    uint16_t room_right = soe_wram_u16(snes->ram, 0x23ED);
    if (room_right == 0 || room_right > map_w) room_right = map_w;
    if (room_left >= room_right) {
        room_left = 0;
        room_right = map_w;
    }

    int room_w = (int)room_right - (int)room_left;
    if (room_w <= 256)
        return false;

    int total_extra = (int)extra * 2; /* 128 px for 384x224 */
    int target_w = 256 + total_extra; /* 384 */
    int left = 0, right = 0;

    if (room_w >= target_w) {
        /* Wide map (>= 384 px): lock the 384px viewport cleanly against
         * [room_left .. room_right] so left + right == 128 everywhere,
         * eliminating sliding black edge bars and edge-scroll shifts. */
        int view_left = (int)cam_x - (int)extra;
        if (view_left < (int)room_left) view_left = (int)room_left;
        if (view_left > (int)room_right - target_w)
            view_left = (int)room_right - target_w;
        left = (int)cam_x - view_left;
        right = (view_left + target_w) - ((int)cam_x + 256);
    } else {
        /* Narrow room (256 < room_w < 384): show the full authored room
         * stably centered in the 384px frame with static pillarboxes. */
        left = (int)cam_x - (int)room_left;
        right = (int)room_right - ((int)cam_x + 256);
    }

    if (left < 0) left = 0;
    if (right < 0) right = 0;
    if (left > total_extra) left = total_extra;
    if (right > total_extra) right = total_extra;
    if (left + right > total_extra) {
        int excess = (left + right) - total_extra;
        int tl = excess / 2;
        int tr = excess - tl;
        if (tl > left) { tr += tl - left; tl = left; }
        if (tr > right) { tl += tr - right; tr = right; }
        left -= tl;
        right -= tr;
    }

    if (left == 0 && right == 0)
        return false;

    *out_left = left;
    *out_right = right;
    if (out_map_w) *out_map_w = map_w;
    if (out_room_left) *out_room_left = room_left;
    if (out_room_right) *out_room_right = room_right;
    if (out_cam_x) *out_cam_x = cam_x;
    if (out_cam_y) *out_cam_y = cam_y;
    return true;
}

/* ── Widescreen Sprite Extension ($80:9040 Pre/Post Hooks) ──────────────────
 * Secret of Evermore's metasprite-to-OAM emitter ($80:9040) culls sprites
 * outside the native 4:3 [0..255] X span (and only encodes negative high-OAM
 * X bits, never +256..+319). The actor render-list builder ($8F:C773) already
 * passes full 16-bit signed screen X ($02 = entity_x - cam_x) for every actor
 * (Boy, Dog, enemies, NPCs, spells, projectiles).
 *
 * When a metasprite overlaps the active 16:9 margins ([-left..0) or
 * [256..256+right)), we temporarily shift $02 into [16..240] before $80:9040
 * runs so the unmodified 65816 routine emits every piece with exact VRAM tile
 * allocation, priority, flips, and Y clipping. Immediately before $80:9040's
 * RTL ($80:903F / $80:90F5 / $80:92F9), we unshift the newly emitted OAM
 * entries back to their true 16:9 X coordinates and set high-OAM bit 8 for
 * both left ([-left-size+1..-1]) and right ([256..255+right]) margins, which
 * PpuDecodeOamX already decodes natively across the full 384px frame. */
typedef struct SoeWsOamCtx {
    bool     active;
    uint16_t entry_s;
    uint16_t dp;
    int16_t  orig_x;
    int16_t  shift;
    uint16_t oam_start_bytes;
    int      left_extra;
    int      right_extra;
} SoeWsOamCtx;

static SoeWsOamCtx s_ws_oam_ctx;
static int16_t     s_ws_slot_true_x[128];
static uint8_t     s_ws_slot_sz[128];
static uint32_t    s_ws_slot_mask[4];
static int16_t     s_ws_prev_slot_true_x[128];
static uint8_t     s_ws_prev_slot_sz[128];
static uint32_t    s_ws_prev_slot_mask[4];

void SoeWidescreen_ResetOamHooks(void) {
    s_ws_oam_ctx.active = false;
    memset(s_ws_slot_mask, 0, sizeof(s_ws_slot_mask));
    memset(s_ws_prev_slot_mask, 0, sizeof(s_ws_prev_slot_mask));
}

void SoeWidescreen_BeginFrame(Snes *snes) {
    /* Called at V=225 immediately before this field's VBlank NMI.
     * Secret of Evermore's NMI ($80:8255) only DMAs WRAM OAM ($ABDE) into
     * ppu->oam when $0F3A == 0 and $00D9 != 0. On lag frames ($00D9 == 0,
     * including when the CPU is mid-$80:9040 across V=225), NMI skips OAM DMA
     * and keeps the previous completed frame's OAM in ppu->oam. Never clear
     * s_ws_oam_ctx.active here: an in-progress $80:9040 call must keep its
     * shift context across VBlank so OamPostHook unshifts it cleanly on RTL
     * instead of leaving an enemy stranded at center-screen X=128. */
    if (!snes) return;
    uint8_t nmi_skip = snes->ram[0x0F3Au];
    uint16_t frame_ready = soe_wram_u16(snes->ram, 0x00D9u);
    if (nmi_skip == 0 && frame_ready != 0) {
        memcpy(s_ws_prev_slot_true_x, s_ws_slot_true_x, sizeof(s_ws_slot_true_x));
        memcpy(s_ws_prev_slot_sz, s_ws_slot_sz, sizeof(s_ws_slot_sz));
        memcpy(s_ws_prev_slot_mask, s_ws_slot_mask, sizeof(s_ws_slot_mask));
        memset(s_ws_slot_mask, 0, sizeof(s_ws_slot_mask));
    }
}

static void SoeWidescreen_OamPreHook(CpuState *cpu, uint32_t pc24) {
    (void)pc24;
    if (!cpu || !g_snes || !g_ppu) return;
    if (s_ws_oam_ctx.active) {
        /* Defensive recovery: if a previous call somehow unwound past entry_s
         * without hitting a hooked RTL, discard the stale context instead of
         * staying wedged. */
        if (cpu->S >= s_ws_oam_ctx.entry_s)
            s_ws_oam_ctx.active = false;
        else
            return;
    }

    int left = 0, right = 0;
    if (!SoeWidescreen_ComputeMargins(g_ppu, g_snes, false, &left, &right,
                                      NULL, NULL, NULL, NULL, NULL))
        return;

    uint16_t dp = cpu->D;
    if (dp >= 0x1F00u) return;

    uint8_t *ram = g_snes->ram;
    int16_t orig_x = (int16_t)soe_wram_u16(ram, dp + 0x02u);

    /* Fast exit: safely inside native 4:3 [48..208] (zero chance of crossing
     * 0 or 256 even for wide/H-flipped metasprites) or completely outside the
     * widened 16:9 bounds. */
    if (orig_x >= 48 && orig_x <= 208) return;
    if (orig_x < -left - 64 || orig_x > 256 + right + 64) return;

    /* Shift actor center straight to X=128 (dead center of 256px viewport) so
     * $80:9040 emits EVERY piece unclipped regardless of piece count, H-flip,
     * or bounding-box header, then unshift every emitted OAM slot in PostHook. */
    int shift = 128 - (int)orig_x;
    if (shift == 0) return;

    s_ws_oam_ctx.active = true;
    s_ws_oam_ctx.entry_s = cpu->S;
    s_ws_oam_ctx.dp = dp;
    s_ws_oam_ctx.orig_x = orig_x;
    s_ws_oam_ctx.shift = (int16_t)shift;
    s_ws_oam_ctx.oam_start_bytes = soe_wram_u16(ram, dp + 0xD3u);
    s_ws_oam_ctx.left_extra = left;
    s_ws_oam_ctx.right_extra = right;

    uint16_t shifted = (uint16_t)(orig_x + shift);
    ram[dp + 0x02u] = (uint8_t)(shifted & 0xFFu);
    ram[dp + 0x03u] = (uint8_t)((shifted >> 8) & 0xFFu);
}

static void SoeWidescreen_OamPostHook(CpuState *cpu, uint32_t pc24) {
    (void)pc24;
    if (!s_ws_oam_ctx.active || !cpu || !g_snes) return;
    if (cpu->S != s_ws_oam_ctx.entry_s) return;

    SoeWsOamCtx ctx = s_ws_oam_ctx;
    s_ws_oam_ctx.active = false;

    uint8_t *ram = g_snes->ram;
    /* Restore caller's original screen X in DP $02. */
    ram[ctx.dp + 0x02u] = (uint8_t)((uint16_t)ctx.orig_x & 0xFFu);
    ram[ctx.dp + 0x03u] = (uint8_t)(((uint16_t)ctx.orig_x >> 8) & 0xFFu);

    uint16_t oam_end_bytes = soe_wram_u16(ram, ctx.dp + 0xD3u);
    int start_slot = (int)(ctx.oam_start_bytes >> 2);
    int end_slot   = (int)(oam_end_bytes >> 2);
    if (start_slot < 0) start_slot = 0;
    if (end_slot > 128) end_slot = 128;

    for (int s = start_slot; s < end_slot; ++s) {
        uint32_t lo_addr = 0xABDEu + (uint32_t)s * 4u;
        uint32_t hi_addr = 0xADDEu + (uint32_t)(s >> 2);
        uint8_t  bit_pos = (uint8_t)((s & 3) * 2);
        uint8_t  hi_byte = ram[hi_addr];
        int      hi_x    = (hi_byte >> bit_pos) & 1;
        int      is_16   = (hi_byte >> (bit_pos + 1)) & 1;
        int      sz      = is_16 ? 16 : 8;
        int      emit_x  = (int)ram[lo_addr] - (hi_x ? 256 : 0);
        int      true_x  = emit_x - (int)ctx.shift;

        if (true_x >= -sz - ctx.left_extra + 1 && true_x < 256 + ctx.right_extra) {
            ram[lo_addr] = (uint8_t)(true_x & 0xFF);
            if (true_x < 0 || true_x >= 256)
                ram[hi_addr] = (uint8_t)(hi_byte | (1u << bit_pos));
            else
                ram[hi_addr] = (uint8_t)(hi_byte & ~(1u << bit_pos));
            s_ws_slot_true_x[s] = (int16_t)true_x;
            s_ws_slot_sz[s] = (uint8_t)sz;
            s_ws_slot_mask[s >> 5] |= (1u << (s & 31));
        } else {
            /* Piece lies outside the active 16:9 frame; hide cleanly off-screen Y
             * and clear high-X so it can never wrap in PpuDecodeOamX. */
            ram[lo_addr + 1u] = 0xE0u;
            ram[hi_addr] = (uint8_t)(hi_byte & ~(1u << bit_pos));
            s_ws_slot_mask[s >> 5] &= ~(1u << (s & 31));
        }
    }
}

/* ── Widescreen Enemy Spawn & Visibility Culling Hooks (Bank $8F) ───────────
 * Secret of Evermore's entity manager uses hardcoded 4:3 horizontal bounds
 * around cam_x ($59):
 *   - $8F:C436: active enemy keep-alive X check ([-48 .. +304))
 *   - $8F:C494: dormant enemy wake-up X check   ([-16 .. +272))
 *   - $8F:DE0A: map spawner outer X ring        ([-48 .. +304))
 *   - $8F:DE31: map spawner inner X exclusion   ([-16 .. +272))
 * In 16:9 widescreen ([-left .. 256+right]), those 4:3 thresholds fall inside
 * the visible side margins, causing enemies to pop in/out near the left and
 * right edges. Widening each check by the active left/right margins keeps
 * spawning strictly off-screen and eliminates widescreen enemy pop-in while
 * remaining a 100% no-op in 4:3 mode. */
static void SoeWidescreen_EnemyCullHook(CpuState *cpu, uint32_t pc24) {
    if (!cpu || !g_snes || !g_ppu) return;
    int left = 0, right = 0;
    if (!SoeWidescreen_ComputeMargins(g_ppu, g_snes, false, &left, &right,
                                      NULL, NULL, NULL, NULL, NULL))
        return;

    if (pc24 == 0x8FC436u) {
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 64 && sx < 256 + right + 64)
            interp_bridge_pre_opcode_redirect(0x8FC440u);
        else
            interp_bridge_pre_opcode_redirect(0x8FC451u);
    } else if (pc24 == 0x8FC494u) {
        /* Generous wake-up horizon (+56 px beyond visible 16:9 edges) so NPCs
         * and enemies always wake off-screen even while sprinting across the
         * 5-frame $8F:DCA6 round-robin check. */
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 56 && sx < 256 + right + 56)
            interp_bridge_pre_opcode_redirect(0x8FC49Eu);
        else
            interp_bridge_pre_opcode_redirect(0x8FC450u);
    } else if (pc24 == 0x8FDE0Au) {
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 64 && sx < 256 + right + 64)
            interp_bridge_pre_opcode_redirect(0x8FDE14u);
        else
            interp_bridge_pre_opcode_redirect(0x8FDE3Bu);
    } else if (pc24 == 0x8FDE31u) {
        int sx = (int)(int16_t)cpu->Y;
        if (sx < -left - 24 || sx >= 256 + right + 24)
            interp_bridge_pre_opcode_redirect(0x8FDE43u);
        else
            interp_bridge_pre_opcode_redirect(0x8FDE3Bu);
    } else if (pc24 == 0x8C8666u) {
        /* Alchemy spell target eligibility X check (original 4:3 [-8 .. +264)).
         * Widen by active 16:9 margins so enemies visible in the side margins
         * can be targeted by both manual spells and Quick-Cast All-Enemies. */
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 8 && sx < 256 + right + 8)
            interp_bridge_pre_opcode_redirect(0x8C8670u);
        else
            interp_bridge_pre_opcode_redirect(0x8C869Au);
    }
}

void SoeWidescreen_InstallOamHooks(void) {
    SoeWidescreen_ResetOamHooks();
    interp_bridge_add_pre_opcode_hook(0x809040u, SoeWidescreen_OamPreHook);
    interp_bridge_add_pre_opcode_hook(0x809031u, SoeWidescreen_OamPostHook);
    interp_bridge_add_pre_opcode_hook(0x80903Fu, SoeWidescreen_OamPostHook);
    interp_bridge_add_pre_opcode_hook(0x8090F5u, SoeWidescreen_OamPostHook);
    interp_bridge_add_pre_opcode_hook(0x8092F9u, SoeWidescreen_OamPostHook);

    /* Widescreen enemy spawn/despawn/wake-up & spell-target horizontal bounds */
    interp_bridge_add_pre_opcode_hook(0x8FC436u, SoeWidescreen_EnemyCullHook);
    interp_bridge_add_pre_opcode_hook(0x8FC494u, SoeWidescreen_EnemyCullHook);
    interp_bridge_add_pre_opcode_hook(0x8FDE0Au, SoeWidescreen_EnemyCullHook);
    interp_bridge_add_pre_opcode_hook(0x8FDE31u, SoeWidescreen_EnemyCullHook);
    interp_bridge_add_pre_opcode_hook(0x8C8666u, SoeWidescreen_EnemyCullHook);
}

/* Detect active Mode 7 overworld flight (Windwalker top-down & 3D horizon,
 * Rocket, Shuttle, Podunk). Both top-down and 3D-horizon flight end the field
 * at V=225 in Mode 7 (bgmode & 7 == 7) with infinite wrapping (m7sel == 0). */
static bool SoeWidescreen_IsMode7Flight(const Ppu *ppu) {
    if (!ppu) return false;
    if ((ppu->bgmode & 7u) != 7u) return false;
    if ((ppu->inidisp & 0x80u) != 0 || (ppu->inidisp & 0x0Fu) == 0) return false;
    if (ppu->m7sel != 0) return false;
    return true;
}

/* Verify that OAM slots 56..119 hold the 4x16 curved Mode 7 horizon fog
 * sprite rows (rows 0-1 palette 3 opaque sky fade, rows 2-3 palette 4
 * additive terrain haze, X=0..240 in 16px steps, 16x16 size). */
static bool SoeWidescreen_HasMode7HorizonOam(const Ppu *ppu) {
    if (!ppu) return false;
    for (int r = 0; r < 4; ++r) {
        const uint8_t expect_pal = (r < 2) ? 3u : 4u;
        for (int side = 0; side < 2; ++side) {
            const int slot = 56 + r * 16 + (side ? 15 : 0);
            const uint8_t hi = ppu->highOam[slot >> 2];
            const uint8_t shift = (uint8_t)((slot & 3) * 2);
            if (((hi >> shift) & 1u) != 0u) return false;       /* high X must be 0 */
            if (((hi >> (shift + 1)) & 1u) == 0u) return false; /* must be 16x16 */
            const uint16_t xy = ppu->oam[(size_t)slot * 2u];
            const uint8_t x = (uint8_t)(xy & 0xFFu);
            const uint8_t y = (uint8_t)(xy >> 8);
            if (x != (side ? 240u : 0u)) return false;
            if (y >= 200u) return false;
            const uint16_t ta = ppu->oam[(size_t)slot * 2u + 1u];
            const uint8_t pal = (uint8_t)((ta >> 9) & 7u);
            if (pal != expect_pal) return false;
        }
    }
    return true;
}

void SoeWidescreen_ApplyPpu(Ppu *ppu, Snes *snes) {
    if (!ppu) return;

    /* Always reset OAM HUD shift slots, Mode 7 horizon overrides, and strict
     * right-margin hints before computing this frame's policy. Do NOT clear
     * s_ws_oam_ctx.active here: on busy frames the beam can reach V=225
     * mid-$80:9040, and wiping the active shift context would strand the
     * in-progress sprite at X=128. */
    PpuSetWsHudOamBand(ppu, 0, 0, 0);
    PpuSetWsHudOamShiftRange(ppu, 0, 0);
    PpuSetWsHudOamShiftRange2(ppu, 0, 0);
    PpuSetWsBg3BandShift(ppu, 0, 0, 0, -1);
    PpuWsSetOamRightHints(ppu, NULL);
    PpuSetWsMode7Horizon(ppu, false, false);

    const bool is_mode7_flight = SoeWidescreen_IsMode7Flight(ppu);
    const bool has_m7_horizon = is_mode7_flight && SoeWidescreen_HasMode7HorizonOam(ppu);

    if (!g_soe_widescreen.enabled || g_soe_widescreen.aspect != SOE_ASPECT_16_9) {
        memset(s_ws_prev_slot_mask, 0, sizeof(s_ws_prev_slot_mask));
        PpuSetExtraSpace(ppu, 0);
        if (has_m7_horizon && g_soe_widescreen.soft_mode7_horizon) {
            PpuSetWsMode7Horizon(ppu, false, true);
        }
        return;
    }

    uint16_t extra = (uint16_t)g_soe_widescreen.extra_width;

    if (is_mode7_flight) {
        static const uint8_t kZeroRightHints[16] = { 0 };
        memset(s_ws_prev_slot_mask, 0, sizeof(s_ws_prev_slot_mask));
        PpuSetExtraSpaceCentered(ppu, extra);
        PpuSetExtraSideSpaceCentered(ppu, extra, extra, 0);
        PpuWsSetOamRightHints(ppu, kZeroRightHints);
        PpuSetWsMode7Horizon(ppu, has_m7_horizon,
                             has_m7_horizon && g_soe_widescreen.soft_mode7_horizon);
        return;
    }

    int left = 0, right = 0;
    uint16_t map_w = 0, room_left = 0, room_right = 0, cam_x = 0, cam_y = 0;

    if (!SoeWidescreen_ComputeMargins(ppu, snes, true, &left, &right,
                                      &map_w, &room_left, &room_right,
                                      &cam_x, &cam_y)) {
        memset(s_ws_prev_slot_mask, 0, sizeof(s_ws_prev_slot_mask));
        PpuSetExtraSpaceCentered(ppu, extra);
        return;
    }

    /* Re-validate any OAM slot unshifted for this rendered frame against the
     * final rendered left/right margins and build the strict right-margin hint
     * bitset so unhooked/left-parked OAM slots (raw 9-bit X in [256..256+right)
     * that hardware decodes negatively as x-512) can never ghost into the right
     * 16:9 margin. */
    uint8_t right_hints[16];
    memset(right_hints, 0, sizeof(right_hints));
    for (int w = 0; w < 4; ++w) {
        uint32_t m = s_ws_prev_slot_mask[w];
        while (m) {
            int bit = __builtin_ctz(m);
            m &= m - 1u;
            int s = (w << 5) | bit;
            int tx = (int)s_ws_prev_slot_true_x[s];
            int sz = (int)s_ws_prev_slot_sz[s];
            if (tx < -sz - left + 1 || tx >= 256 + right) {
                ppu->oam[(size_t)s * 2u] = (uint16_t)((ppu->oam[(size_t)s * 2u] & 0x00FFu) | 0xE000u);
                uint8_t bit_pos = (uint8_t)((s & 3) * 2);
                ppu->highOam[s >> 2] &= (uint8_t)~(1u << bit_pos);
            } else if (tx >= 256) {
                right_hints[s >> 3] |= (uint8_t)(1u << (s & 7));
            }
        }
    }

    if (g_soe_widescreen.prestream_tiles) {
        SoeWidescreen_PrestreamTiles(ppu, snes, map_w, room_left, room_right,
                                     cam_x, cam_y, left, right);
    }

    PpuSetExtraSpaceCentered(ppu, extra);
    PpuSetExtraSideSpaceCentered(ppu, left, right, 0);
    PpuWsSetOamRightHints(ppu, right_hints);

    /* Corner-anchored 16:9 HUD: split BG3 bottom status strip (rows 24..27,
     * scanlines 192..224) and Boy/Dog OAM portrait slots out to the visible
     * 16:9 left/right edges while keeping dialog boxes centered. When Boy is
     * solo (no Dog), his HP bar sits centered in rows 24..27: apply a band
     * shift of (right - left)/2 so it stays rock-solid centered at map edges. */
    if (g_soe_widescreen.hud_anchored) {
        if (!SoeWidescreen_HasBottomCenterBg3(ppu)) {
            int boy_slot = SoeWidescreen_FindHudPortraitOam(ppu, false);
            int dog_slot = SoeWidescreen_FindHudPortraitOam(ppu, true);
            if (boy_slot >= 0 || dog_slot >= 0) {
                PpuSetWidescreenLayerAnchorBand(ppu, 2 /* BG3 */, 192, 225, 112, 144);
                PpuSetWsHudOamBand(ppu, 225, 112, 144);
                if (boy_slot >= 0) PpuSetWsHudOamShiftRange(ppu, (uint8_t)boy_slot, 1);
                if (dog_slot >= 0) PpuSetWsHudOamShiftRange2(ppu, (uint8_t)dog_slot, 1);
            }
        } else if (left != right && !SoeWidescreen_HasBottomOuterBg3(ppu)) {
            int solo_slot = SoeWidescreen_FindSoloBoyPortraitOam(ppu);
            if (solo_slot >= 0) {
                int16_t center_shift = (int16_t)((right - left) / 2);
                PpuSetWsBg3BandShift(ppu, 192, 225, center_shift, solo_slot);
            }
        }
    }
}
