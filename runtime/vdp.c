/* Mega Drive VDP: register/port behaviour plus a line renderer (no shadow/highlight yet). */
#include <string.h>
#include "scd.h"
#include "port_ui.h"

void vdp_reset(VDP *v)
{
    memset(v, 0, sizeof *v);
    v->width = 320;
}

static uint16_t cram_rgb(uint16_t c) { return c; }

static void dma_from_68k(VDP *v)
{
    uint32_t len = v->reg[19] | v->reg[20] << 8;
    uint32_t src = (v->reg[21] | v->reg[22] << 8 | (v->reg[23] & 0x7f) << 16) << 1;
    if (!len) len = 0x10000;
    M68K *c = &M.main;
    for (uint32_t i = 0; i < len; i++) {
        uint16_t w = c->rd16(c, src & 0xffffff);
        src = (src & 0xfe0000) | ((src + 2) & 0x1ffff);
        vdp_data_write(v, w);
    }
    v->reg[19] = v->reg[20] = 0;
}

static void dma_fill(VDP *v, uint16_t w)
{
    uint32_t len = v->reg[19] | v->reg[20] << 8;
    if (!len) len = 0x10000;
    uint8_t b = w >> 8;
    for (uint32_t i = 0; i < len; i++) {
        v->vram[v->addr ^ 1] = b;
        v->addr += v->reg[15];
    }
    v->reg[19] = v->reg[20] = 0;
}

static void dma_copy(VDP *v)
{
    uint32_t len = v->reg[19] | v->reg[20] << 8;
    uint16_t src = v->reg[21] | v->reg[22] << 8;
    if (!len) len = 0x10000;
    for (uint32_t i = 0; i < len; i++) {
        v->vram[v->addr] = v->vram[src++];
        v->addr += v->reg[15];
    }
    v->reg[19] = v->reg[20] = 0;
}

void vdp_ctrl_write(VDP *v, uint16_t w)
{
    if (!v->pending) {
        if ((w & 0xc000) == 0x8000) {
            int r = (w >> 8) & 0x1f;
            if (r < 24) v->reg[r] = (uint8_t)w;
            v->width = (v->reg[12] & 0x81) ? 320 : 256;
            v->code = 0;
            return;
        }
        v->code = (v->code & 0x3c) | (w >> 14);
        v->addr = (v->addr & 0xc000) | (w & 0x3fff);
        v->pending = 1;
        return;
    }
    v->pending = 0;
    v->code = (v->code & 3) | ((w >> 2) & 0x3c);
    v->addr = (v->addr & 0x3fff) | ((w & 3) << 14);
    if ((v->code & 0x20) && (v->reg[1] & 0x10)) {
        switch (v->reg[23] >> 6) {
        case 0: case 1: v->code &= 0x1f; dma_from_68k(v); break;
        case 2: v->dma_fill = 1; break;
        case 3: dma_copy(v); break;
        }
    }
}

void vdp_data_write(VDP *v, uint16_t w)
{
    v->pending = 0;
    if (v->dma_fill) { v->dma_fill = 0; v->code &= 0x1f; dma_fill(v, w); return; }
    switch (v->code & 0xf) {
    case 1:  /* VRAM */
        v->vram[v->addr & 0xfffe] = w >> 8;
        v->vram[(v->addr & 0xfffe) | 1] = (uint8_t)w;
        if (v->addr & 1) { v->vram[v->addr & 0xfffe] = (uint8_t)w; v->vram[(v->addr & 0xfffe) | 1] = w >> 8; }
        break;
    case 3: v->cram[(v->addr >> 1) & 63] = cram_rgb(w & 0xeee); break;
    case 5: if (((v->addr >> 1) & 63) < 40) v->vsram[(v->addr >> 1) & 63] = w & 0x7ff; break;
    }
    v->addr += v->reg[15];
}

uint16_t vdp_data_read(VDP *v)
{
    uint16_t w = 0;
    v->pending = 0;
    switch (v->code & 0xf) {
    case 0: w = (uint16_t)(v->vram[v->addr & 0xfffe] << 8 | v->vram[(v->addr & 0xfffe) | 1]); break;
    case 8: w = v->cram[(v->addr >> 1) & 63]; break;
    case 4: w = v->vsram[(v->addr >> 1) % 40]; break;
    }
    v->addr += v->reg[15];
    return w;
}

uint16_t vdp_status(VDP *v)
{
    uint16_t s = 0x3400 | 0x0200;                       /* FIFO empty */
    if (v->line >= 224) s |= 0x0008;                    /* vertical blank */
    if (!(v->reg[1] & 0x40)) s |= 0x0008;               /* display off reads as blanking */
    if (v->vint_pending) s |= 0x0080;
    v->vint_pending = 0;
    v->pending = 0;
    return s;
}

uint16_t vdp_hv(VDP *v)
{
    return (uint16_t)((v->line > 0xea ? v->line - 6 : v->line) << 8 | 0x80);
}

/* ------------------------------------------------------------------ rendering */
/* Mega Drive 9-bit colour (0000BBB0GGG0RRR0) to RGB565 */
static uint16_t to_rgb(uint16_t c)
{
    uint32_t r = (c >> 1) & 7, g = (c >> 5) & 7, b = (c >> 9) & 7;
    return (uint16_t)(((r * 31 + 3) / 7) << 11 | ((g * 63 + 3) / 7) << 5 | ((b * 31 + 3) / 7));
}

static int plane_size(int f) { return f == 0 ? 32 : f == 1 ? 64 : f == 3 ? 128 : 32; }

/* line buffer entries: bits 0-5 colour index, bit 6 priority, bit 7 opaque */
/* Line compositing: every layer writes its opaque pixels into one of two buffers, `lo` or `hi`,
 * according to its priority bit, in the order B, A (or window), sprites.  Within one priority class
 * a later layer covers an earlier one, and any high pixel covers any low pixel - which is exactly
 * the VDP's order (hi S > hi A > hi B > lo S > lo A > lo B).  Entries are 0x40 | colour index, 0 = empty. */

/* one line of a scroll plane between x = xs and xe, a tile (up to 8 pixels) at a time */
static void draw_plane(VDP *v, uint8_t *lo, uint8_t *hi, int line, uint32_t nt, int hscroll, int vs_index, int xs, int xe)
{
    int pw = plane_size(v->reg[16] & 3), ph = plane_size((v->reg[16] >> 4) & 3);
    int wmask = pw * 8 - 1, hmask = ph * 8 - 1;
    int col_vs = (v->reg[11] & 4) != 0;
    int x = xs;
    while (x < xe) {
        int vs = col_vs ? v->vsram[((x >> 4) * 2 + vs_index) % 40] : v->vsram[vs_index];
        int y = (line + vs) & hmask;
        int px = (x - hscroll) & wmask;
        int n = 8 - (px & 7);                              /* pixels left in this tile */
        if (col_vs && n > 16 - (x & 15)) n = 16 - (x & 15); /* don't cross a 2-cell V scroll column */
        if (n > xe - x) n = xe - x;
        uint32_t e = (nt + ((y >> 3) * pw + (px >> 3)) * 2) & 0xffff;
        uint16_t t = (uint16_t)(v->vram[e] << 8 | v->vram[(e + 1) & 0xffff]);
        int ty = (t & 0x1000) ? 7 - (y & 7) : (y & 7);
        const uint8_t *row = &v->vram[(((t & 0x7ff) << 5) + ty * 4) & 0xfffc];
        if (row[0] | row[1] | row[2] | row[3]) {           /* skip fully transparent tile rows */
            uint8_t col = (uint8_t)(0x40 | ((t >> 13) & 3) << 4);
            uint8_t *o = ((t & 0x8000) ? hi : lo) + x;
            uint32_t r = (uint32_t)row[0] << 24 | row[1] << 16 | row[2] << 8 | row[3];
            if (t & 0x0800) {                              /* H flip: reverse the 8 nibbles */
                r = (r >> 16) | (r << 16);
                r = ((r >> 8) & 0x00ff00ff) | ((r << 8) & 0xff00ff00);
                r = ((r >> 4) & 0x0f0f0f0f) | ((r << 4) & 0xf0f0f0f0);
            }
            int tx = px & 7;
            if (n == 8) {                                  /* whole tile, the common case */
#define PIX(k) { uint8_t q = (uint8_t)((r >> (28 - 4 * (k))) & 15); if (q) o[k] = (uint8_t)(col | q); }
                PIX(0) PIX(1) PIX(2) PIX(3) PIX(4) PIX(5) PIX(6) PIX(7)
#undef PIX
            } else {
                r <<= 4 * tx;
                for (int k = 0; k < n; k++, r <<= 4) {
                    uint8_t q = (uint8_t)(r >> 28);
                    if (q) o[k] = (uint8_t)(col | q);
                }
            }
        }
        x += n;
    }
}

/* the window plane (fixed, no scrolling) over x = xs..xe */
static void draw_window(VDP *v, uint8_t *lo, uint8_t *hi, int line, int xs, int xe)
{
    uint32_t nt = (v->reg[3] & (v->width == 320 ? 0x3c : 0x3e)) << 10;
    int pw = v->width == 320 ? 64 : 32;
    for (int x = xs; x < xe; x++) {
        uint32_t e = nt + ((line >> 3) * pw + (x >> 3)) * 2;
        uint16_t t = (uint16_t)(v->vram[e & 0xffff] << 8 | v->vram[(e + 1) & 0xffff]);
        int ty = line & 7, tx = x & 7;
        if (t & 0x1000) ty = 7 - ty;
        if (t & 0x0800) tx = 7 - tx;
        uint8_t b = v->vram[(((t & 0x7ff) << 5) + ty * 4 + (tx >> 1)) & 0xffff];
        int pix = (tx & 1) ? (b & 15) : (b >> 4);
        if (pix) ((t & 0x8000) ? hi : lo)[x] = (uint8_t)(0x40 | ((t >> 13) & 3) << 4 | pix);
    }
}

static void draw_sprites(VDP *v, uint8_t *lo, uint8_t *hi, int line)
{
    uint32_t sat = (v->reg[5] & (v->width == 320 ? 0x7e : 0x7f)) << 9;
    int max_spr = v->width == 320 ? 80 : 64, max_line = v->width == 320 ? 20 : 16;
    int idx = 0, count = 0, found = 0;
    uint8_t drawn[320];
    memset(drawn, 0, sizeof drawn);
    for (int n = 0; n < max_spr; n++) {
        uint8_t *s = &v->vram[(sat + idx * 8) & 0xffff];
        int y = ((s[0] << 8 | s[1]) & 0x3ff) - 128;
        int size = s[2];
        int link = s[3] & 0x7f;
        if (!port_sprite_filter(((s[4] << 8 | s[5]) & 0x7ff), &y)) { idx = link; if (!idx) break; continue; }
        int h = ((size & 3) + 1) * 8, w = (((size >> 2) & 3) + 1) * 8;
        if (line >= y && line < y + h) {
            if (++found > max_line) break;
            uint16_t attr = (uint16_t)(s[4] << 8 | s[5]);
            int x = ((s[6] << 8 | s[7]) & 0x1ff) - 128;
            if (x == -128 && count) break;               /* sprite mask */
            count++;
            int sy = line - y;
            if (attr & 0x1000) sy = h - 1 - sy;
            uint8_t col = (uint8_t)(0x40 | ((attr >> 13) & 3) << 4);
            uint8_t *dst = (attr & 0x8000) ? hi : lo;
            for (int sx = 0; sx < w; sx++) {
                int px = x + sx;
                if (px < 0 || px >= v->width) continue;
                int cx = (attr & 0x0800) ? w - 1 - sx : sx;
                uint32_t tile = (attr & 0x7ff) + (cx >> 3) * (h >> 3) + (sy >> 3);
                uint8_t b = v->vram[((tile << 5) + (sy & 7) * 4 + ((cx & 7) >> 1)) & 0xffff];
                int pix = (cx & 1) ? (b & 15) : (b >> 4);
                if (!pix || drawn[px]) continue;
                drawn[px] = 1;
                /* a sprite pixel covers planes of its own priority class; a low sprite must not hide
                   a high plane pixel, which stays in `hi` and wins at composition */
                dst[px] = (uint8_t)(col | pix);
            }
        }
        idx = link;
        if (!idx) break;
    }
    port_sprite_extra(v, line, lo, hi, drawn);
}

void vdp_render_line(VDP *v, int line)
{
    uint16_t *out = v->fb[line];
    /* CRAM can change mid-frame: keep a converted copy and refresh it only when CRAM differs.
       pal[0] is the background colour, pal[0x40 + i] colour i. */
    static uint16_t pal[0x80], pal_src[64];
    static int pal_ok;
    if (!pal_ok || memcmp(pal_src, v->cram, sizeof pal_src)) {
        for (int i = 0; i < 64; i++) pal[0x40 + i] = to_rgb(v->cram[i]);
        memcpy(pal_src, v->cram, sizeof pal_src);
        pal_ok = 1;
    }
    pal[0] = pal[0x40 + (v->reg[7] & 63)];
    int w = v->width, xoff = (320 - w) / 2;
    if (!(v->reg[1] & 0x40)) {
        memset(out, 0, 320 * 2);
        return;
    }
    uint8_t lo[320], hi[320];
    memset(lo, 0, sizeof lo); memset(hi, 0, sizeof hi);
    uint32_t hs_base = (v->reg[13] & 0x3f) << 10;
    int hmode = v->reg[11] & 3, hl = hmode == 3 ? line : hmode == 2 ? line & ~7 : 0;
    uint32_t hsa = hs_base + hl * 4;
    int hsa_v = (int16_t)((v->vram[hsa & 0xffff] << 8 | v->vram[(hsa + 1) & 0xffff]) << 6) >> 6;
    int hsb_v = (int16_t)((v->vram[(hsa + 2) & 0xffff] << 8 | v->vram[(hsa + 3) & 0xffff]) << 6) >> 6;
    draw_plane(v, lo, hi, line, (v->reg[4] & 7) << 13, hsb_v, 1, 0, w);
    /* window: whole line (vertical range) or the left/right part of it (horizontal split) */
    int ws = 0, we = 0;
    if (v->reg[17] || v->reg[18]) {
        int wh = v->reg[17], wv = v->reg[18], vline = (wv & 0x1f) * 8;
        int cell = (wh & 0x1f) * 16;
        if (cell > w) cell = w;
        if ((wv & 0x80) ? line >= vline : line < vline) { ws = 0; we = w; }
        else if (wh & 0x80) { ws = cell; we = w; }
        else { ws = 0; we = cell; }
    }
    uint32_t nta = (v->reg[2] & 0x38) << 10;
    if (we > ws) {
        if (ws > 0) draw_plane(v, lo, hi, line, nta, hsa_v, 0, 0, ws);
        if (we < w) draw_plane(v, lo, hi, line, nta, hsa_v, 0, we, w);
        draw_window(v, lo, hi, line, ws, we);
    } else {
        draw_plane(v, lo, hi, line, nta, hsa_v, 0, 0, w);
    }
    draw_sprites(v, lo, hi, line);
    if (xoff) { memset(out, 0, xoff * 2); memset(out + xoff + w, 0, xoff * 2); }
    uint16_t *o = out + xoff;
    for (int x = 0; x < w; x++) {
        uint8_t h = hi[x];
        o[x] = pal[h ? h : lo[x]];
    }
}
