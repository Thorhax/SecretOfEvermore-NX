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
     * screen, status/alchemy menus), Mode 7 (Podunk/Windwalker/Rocket flights),
     * and other non-Mode-1 screens stay centered with clean pillarboxes. */
    if ((ppu->bgmode & 7) != 1) return false;

    /* During forced blank or full fade-to-black transitions keep margins black. */
    if ((ppu->inidisp & 0x80) != 0 || (ppu->inidisp & 0x0Fu) == 0) return false;

    /* Keep mosaic warp / boss transition effects cleanly framed. */
    if ((ppu->mosaic & 0xF0u) != 0 && (ppu->mosaic & 0x03u) != 0) return false;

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

    /* Boss-arena & parallax guard: giant BG bosses (Thraxx, Megataur, Mungola,
     * Aquagoth, Vigor, Carltron's Robot) animate BG1 with an independent scroll
     * offset. Only pre-stream a BG layer whose scroll tracks the world camera
     * (within +/-6px for screen shake), protecting boss VRAM tilemaps. */
    int dx1 = (int)((ppu->hScroll[0] - cam_x) & 0x1FFu);
    if (dx1 > 256) dx1 -= 512;
    int dy1 = (int)((ppu->vScroll[0] - cam_y) & 0x1FFu);
    if (dy1 > 256) dy1 -= 512;
    int dx2 = (int)((ppu->hScroll[1] - cam_x) & 0x1FFu);
    if (dx2 > 256) dx2 -= 512;
    int dy2 = (int)((ppu->vScroll[1] - cam_y) & 0x1FFu);
    if (dy2 > 256) dy2 -= 512;
    bool write_bg1 = (dx1 >= -6 && dx1 <= 6 && dy1 >= -6 && dy1 <= 6);
    bool write_bg2 = (dx2 >= -6 && dx2 <= 6 && dy2 >= -6 && dy2 <= 6);
    if (!write_bg1 && !write_bg2) return;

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
                    if (write_bg1) ppu->vram[bg1_base + vidx] = soe_wram_u16(ram7f, rec_off);
                    if (write_bg2) ppu->vram[bg2_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + 2u);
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
                    if (write_bg1) ppu->vram[bg1_base + vidx] = soe_wram_u16(ram7f, rec_off);
                    if (write_bg2) ppu->vram[bg2_base + vidx] = soe_wram_u16(ram7f, (uint32_t)rec_off + 2u);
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

static bool SoeWidescreen_ComputeMargins(const Ppu *ppu, const Snes *snes,
                                         int *out_left, int *out_right,
                                         uint16_t *out_map_w,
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

    int left = (int)cam_x;
    if (left > (int)extra) left = (int)extra;
    if (left < 0) left = 0;

    int right = (cam_x <= max_cam_x) ? (int)(max_cam_x - cam_x) : 0;
    if (right > (int)extra) right = (int)extra;
    if (right < 0) right = 0;

    if (left == 0 && right == 0)
        return false;

    *out_left = left;
    *out_right = right;
    if (out_map_w) *out_map_w = map_w;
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

void SoeWidescreen_ResetOamHooks(void) {
    s_ws_oam_ctx.active = false;
    memset(s_ws_slot_mask, 0, sizeof(s_ws_slot_mask));
}

static void SoeWidescreen_OamPreHook(CpuState *cpu, uint32_t pc24) {
    (void)pc24;
    if (!cpu || !g_snes || !g_ppu) return;
    if (s_ws_oam_ctx.active) return;

    int left = 0, right = 0;
    if (!SoeWidescreen_ComputeMargins(g_ppu, g_snes, &left, &right, NULL, NULL, NULL))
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
    if (!SoeWidescreen_ComputeMargins(g_ppu, g_snes, &left, &right, NULL, NULL, NULL))
        return;

    if (pc24 == 0x8FC436u) {
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 48 && sx < 256 + right + 48)
            interp_bridge_pre_opcode_redirect(0x8FC440u);
        else
            interp_bridge_pre_opcode_redirect(0x8FC451u);
    } else if (pc24 == 0x8FC494u) {
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 24 && sx < 256 + right + 24)
            interp_bridge_pre_opcode_redirect(0x8FC49Eu);
        else
            interp_bridge_pre_opcode_redirect(0x8FC450u);
    } else if (pc24 == 0x8FDE0Au) {
        int sx = (int)(int16_t)cpu->A;
        if (sx >= -left - 48 && sx < 256 + right + 48)
            interp_bridge_pre_opcode_redirect(0x8FDE14u);
        else
            interp_bridge_pre_opcode_redirect(0x8FDE3Bu);
    } else if (pc24 == 0x8FDE31u) {
        int sx = (int)(int16_t)cpu->Y;
        if (sx < -left - 16 || sx >= 256 + right + 16)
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

void SoeWidescreen_ApplyPpu(Ppu *ppu, Snes *snes) {
    if (!ppu) return;

    /* Guard against any mid-frame abort leaving an active OAM shift context. */
    s_ws_oam_ctx.active = false;

    /* Always reset OAM HUD shift slots before computing this frame's policy. */
    PpuSetWsHudOamBand(ppu, 0, 0, 0);
    PpuSetWsHudOamShiftRange(ppu, 0, 0);
    PpuSetWsHudOamShiftRange2(ppu, 0, 0);

    if (!g_soe_widescreen.enabled || g_soe_widescreen.aspect != SOE_ASPECT_16_9) {
        memset(s_ws_slot_mask, 0, sizeof(s_ws_slot_mask));
        PpuSetExtraSpace(ppu, 0);
        return;
    }

    uint16_t extra = (uint16_t)g_soe_widescreen.extra_width;
    int left = 0, right = 0;
    uint16_t map_w = 0, cam_x = 0, cam_y = 0;

    if (!SoeWidescreen_ComputeMargins(ppu, snes, &left, &right,
                                      &map_w, &cam_x, &cam_y)) {
        memset(s_ws_slot_mask, 0, sizeof(s_ws_slot_mask));
        PpuSetExtraSpaceCentered(ppu, extra);
        return;
    }

    /* Re-validate any OAM slot unshifted during this frame against the final
     * post-scroll left/right margins so camera motion near a map edge can never
     * make PpuDecodeOamX wrap a right-margin sprite (x >= 256+right) onto the
     * opposite side of the screen. */
    for (int w = 0; w < 4; ++w) {
        uint32_t m = s_ws_slot_mask[w];
        s_ws_slot_mask[w] = 0;
        while (m) {
            int bit = __builtin_ctz(m);
            m &= m - 1u;
            int s = (w << 5) | bit;
            int tx = (int)s_ws_slot_true_x[s];
            int sz = (int)s_ws_slot_sz[s];
            if (tx < -sz - left + 1 || tx >= 256 + right) {
                ppu->oam[(size_t)s * 2u] = (uint16_t)((ppu->oam[(size_t)s * 2u] & 0x00FFu) | 0xE000u);
                uint8_t bit_pos = (uint8_t)((s & 3) * 2);
                ppu->highOam[s >> 2] &= (uint8_t)~(1u << bit_pos);
            }
        }
    }

    if (g_soe_widescreen.prestream_tiles) {
        SoeWidescreen_PrestreamTiles(ppu, snes, map_w, cam_x, cam_y, left, right);
    }

    PpuSetExtraSpaceCentered(ppu, extra);
    PpuSetExtraSideSpace(ppu, left, right, 0);

    /* Corner-anchored 16:9 HUD: split BG3 bottom status strip (rows 24..27,
     * scanlines 192..224) and Boy/Dog OAM portrait slots out to the visible
     * 16:9 left/right edges while keeping dialog boxes centered. */
    if (g_soe_widescreen.hud_anchored && !SoeWidescreen_HasBottomCenterBg3(ppu)) {
        int boy_slot = SoeWidescreen_FindHudPortraitOam(ppu, false);
        int dog_slot = SoeWidescreen_FindHudPortraitOam(ppu, true);
        if (boy_slot >= 0 || dog_slot >= 0) {
            PpuSetWidescreenLayerAnchorBand(ppu, 2 /* BG3 */, 192, 225, 112, 144);
            PpuSetWsHudOamBand(ppu, 225, 112, 144);
            if (boy_slot >= 0) PpuSetWsHudOamShiftRange(ppu, (uint8_t)boy_slot, 1);
            if (dog_slot >= 0) PpuSetWsHudOamShiftRange2(ppu, (uint8_t)dog_slot, 1);
        }
    }
}
