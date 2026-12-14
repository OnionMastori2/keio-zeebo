/* Mega-CD graphics ASIC ("stamp" rotation / scaling), rendered in one go when a job is started.
 * Registers (sub CPU): $FF8058 stamp size, $805A map base, $805C buffer V cells, $805E buffer start,
 * $8060 buffer offset, $8062 H dots, $8064 lines, $8066 trace vector base (writing it starts a job). */
#include "scd.h"

#define GA16(r) ((uint16_t)(M.ga[(r)] << 8 | M.ga[(r) + 1]))
static uint16_t wr_w(uint32_t word) { word &= 0x1ffff; return (uint16_t)(M.wram[word * 2] << 8 | M.wram[word * 2 + 1]); }
static void wr_wset(uint32_t word, uint16_t v) { word &= 0x1ffff; M.wram[word * 2] = v >> 8; M.wram[word * 2 + 1] = (uint8_t)v; }

int asic_busy_lines;   /* lines until the job completes and level 1 fires */

static int stamp_pixel(uint32_t fx, uint32_t fy)
{
    uint16_t size = GA16(0x58);
    unsigned x = fx >> 11, y = fy >> 11;
    int big = size & 2;                          /* 32x32 dot stamps */
    unsigned shift = big ? 5 : 4, pmask = big ? 31 : 15;
    unsigned nmask = big ? 0x7fc : 0x7ff;
    unsigned max, row_shift; uint32_t base_mask;
    if (size & 4) { max = 4096 >> shift; base_mask = 0xe000u << ((5 - shift) << 1); row_shift = 12 - shift; }
    else          { max = 256 >> shift;  base_mask = 0xffe0u << ((5 - shift) << 1); row_shift = 8 - shift; }
    unsigned sx = x >> shift, sy = y >> shift;
    if (sx >= max || sy >= max) {
        if (!(size & 1)) return 0;
        sx &= max - 1; sy &= max - 1;
    }
    uint32_t addr = ((GA16(0x5a) & base_mask) << 1) + (sy << row_shift) + sx;
    uint16_t def = wr_w(addr);
    unsigned num = def & nmask;
    if (!num) return 0;
    unsigned px = x & pmask, py = y & pmask, t;
    if (def & 0x8000) px = pmask - px;
    switch ((def >> 13) & 3) {
    case 1: t = py; py = px; px = pmask - t; break;
    case 2: py = pmask - py; px = pmask - px; break;
    case 3: t = py; py = pmask - px; px = t; break;
    }
    uint32_t paddr = ((uint32_t)num << 6) + (py << 1) + ((px >> 3) << (shift + 1)) + ((px >> 2) & 1);
    uint16_t w = wr_w(paddr);
    return (w >> (12 - 4 * (px & 3))) & 15;
}

static void run_job(void)
{
    unsigned lines = GA16(0x64) & 0xff;
    unsigned hdots = GA16(0x62) & 0x1ff;
    unsigned off = GA16(0x60) & 7;
    unsigned vcells = GA16(0x5c) & 0x1f;
    uint32_t start = GA16(0x5e);
    uint32_t vec = GA16(0x66);
    int prio = (M.memmode >> 3) & 3;
    for (unsigned dy = 0; dy < lines; dy++, vec += 2) {
        uint32_t fx = (uint32_t)wr_w(vec * 2) << 8, fy = (uint32_t)wr_w(vec * 2 + 1) << 8;
        uint32_t ddx = wr_w(vec * 2 + 2), ddy = wr_w(vec * 2 + 3);
        if (ddx & 0x8000) ddx |= 0xff0000;
        if (ddy & 0x8000) ddy |= 0xff0000;
        for (unsigned dx = off; dx < hdots + off; dx++) {
            int pix = stamp_pixel(fx, fy);
            fx = (fx + ddx) & 0xffffff; fy = (fy + ddy) & 0xffffff;
            uint32_t dst = (start << 1) + (dy << 1) + ((dx >> 2) & 1) + (((dx >> 3) * (vcells + 1)) << 4);
            unsigned sh = 12 - 4 * (dx & 3);
            uint16_t w = wr_w(dst), m = (uint16_t)(0xf << sh);
            uint16_t p = (uint16_t)(pix << sh);
            if (prio == 0 || (prio == 2 && pix) || (prio == 1 && pix && !(w & m)))
                wr_wset(dst, (uint16_t)((w & ~m) | p));
        }
    }
    M.ga[0x64] = M.ga[0x65] = 0;
    M.ga[0x58] |= 0x80;                       /* GRON: busy */
    asic_busy_lines = 1 + (int)lines / 4;
}

void asic_write(uint32_t reg, uint8_t v)
{
    M.ga[reg] = v;
    if (reg == 0x67) run_job();
}

/* called once per scanline; returns 1 when the job finishes (raise level 1) */
int asic_tick(void)
{
    if (asic_busy_lines && --asic_busy_lines == 0) {
        M.ga[0x58] &= 0x7f;
        return 1;
    }
    return 0;
}
