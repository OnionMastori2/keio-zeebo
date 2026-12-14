/* Native replacements for the Mega-CD Boot ROM (main CPU) and CD BIOS (sub CPU) routines Keio calls. */
#include <string.h>
#include "scd.h"


static uint32_t pop32(M68K *c) { uint32_t v = RD32(c->a[7]); c->a[7] += 4; return v; }
#define RAM8(a)  M.ram[(a) & 0xffff]
static uint16_t ram16(uint32_t a) { return (uint16_t)(RAM8(a) << 8 | RAM8(a + 1)); }
static void ram16w(uint32_t a, uint16_t v) { RAM8(a) = v >> 8; RAM8(a + 1) = (uint8_t)v; }

#define VDP_REG_CACHE 0xfffdb4
#define PAL_CACHE     0xfffb80
#define VDP_UPD_FLAGS 0xfffe29
#define JOY1_HOLD     0xfffe20

static void set_vdp_reg(int r, uint8_t v)
{
    vdp_ctrl_write(&M.vdp, (uint16_t)(0x8000 | r << 8 | v));
    if (r < 19) ram16w(VDP_REG_CACHE + r * 2, (uint16_t)(0x8000 | r << 8 | v));
}

static void read_pads(void)
{
    for (int p = 0; p < 2; p++) {
        uint16_t b = M.pad[p];
        /* BIOS format: S A C B R L D U */
        uint8_t now = (uint8_t)((b & 0x0f) | ((b >> 4) & 1) << 4 | ((b >> 5) & 1) << 5 | ((b >> 6) & 1) << 6 | ((b >> 7) & 1) << 7);
        uint8_t old = RAM8(JOY1_HOLD + p * 2);
        RAM8(JOY1_HOLD + p * 2) = now;
        RAM8(JOY1_HOLD + p * 2 + 1) = now & ~old;
    }
}

static void copy_pal(void)
{
    if (!(RAM8(VDP_UPD_FLAGS) & 1)) return;
    RAM8(VDP_UPD_FLAGS) &= ~1;
    for (int i = 0; i < 64; i++) M.vdp.cram[i] = ram16(PAL_CACHE + i * 2) & 0xeee;
}

static void load_pal(M68K *c, int update)
{
    uint32_t a = c->a[1];
    int off = RD8(a), len = RD8(a + 1);
    for (int i = 0; i <= len && off + i < 64; i++) ram16w(PAL_CACHE + (off + i) * 2, RD16(a + 2 + i * 2));
    if (update) RAM8(VDP_UPD_FLAGS) |= 1;
}

int hle_main_bios(M68K *c, uint32_t pc)
{
    uint32_t ret;
    switch (pc) {
    case 0x298: read_pads(); break;
    case 0x2a0: memset(M.vdp.vram, 0, sizeof M.vdp.vram); break;
    case 0x2a4: {   /* CLEAR_TABLES: name tables, sprite table and H scroll table */
        VDP *v = &M.vdp;
        uint32_t pa = (v->reg[2] & 0x38) << 10, pb = (v->reg[4] & 7) << 13, wn = (v->reg[3] & 0x3e) << 10;
        uint32_t sp = (v->reg[5] & 0x7f) << 9, hs = (v->reg[13] & 0x3f) << 10;
        memset(v->vram + pa, 0, 0x10000 - pa < 0x2000 ? 0x10000 - pa : 0x2000);
        memset(v->vram + pb, 0, 0x10000 - pb < 0x2000 ? 0x10000 - pb : 0x2000);
        memset(v->vram + wn, 0, 0x10000 - wn < 0x1000 ? 0x10000 - wn : 0x1000);
        memset(v->vram + sp, 0, 0x10000 - sp < 0x280 ? 0x10000 - sp : 0x280);
        memset(v->vram + hs, 0, 0x10000 - hs < 0x400 ? 0x10000 - hs : 0x400);
        break;
    }
    case 0x2a8: memset(M.vdp.vsram, 0, sizeof M.vdp.vsram); break;
    case 0x2bc: case 0x2c0: {   /* DMA_FILL_CLEAR / DMA_FILL: d1 words of value d2 (0 for clear) */
        uint16_t val = pc == 0x2c0 ? (uint16_t)c->d[2] : 0;
        vdp_ctrl_write(&M.vdp, (uint16_t)(c->d[0] >> 16));
        vdp_ctrl_write(&M.vdp, (uint16_t)(c->d[0] & 0xff7f));
        for (uint32_t n = c->d[1] & 0xffff; n; n--) vdp_data_write(&M.vdp, val);
        break;
    }
    case 0x2c4: {   /* LOAD_MAP: d1 x d2 words from a1 into the plane at VDP address d0 */
        static const int pw[4] = { 32, 64, 32, 128 };
        uint32_t cmd = c->d[0], a = c->a[1];
        int w = (int)(c->d[1] & 0xffff), h = (int)(c->d[2] & 0xffff);
        int stride = pw[M.vdp.reg[16] & 3] * 2;
        for (int y = 0; y < h; y++) {
            uint32_t row = cmd + ((uint32_t)(y * stride) << 16);
            vdp_ctrl_write(&M.vdp, (uint16_t)(row >> 16));
            vdp_ctrl_write(&M.vdp, (uint16_t)(row & 0xff7f));
            for (int x = 0; x < w; x++, a += 2) vdp_data_write(&M.vdp, RD16(a));
        }
        c->a[1] = a;
        break;
    }
    case 0x2ac: {
        static const uint16_t def[] = { 0x8004, 0x8124, 0x9011, 0x8b00, 0x8c81, 0x8700, 0x8a00, 0x8f02, 0x9100, 0x9200, 0 };
        for (int i = 0; def[i]; i++) set_vdp_reg((def[i] >> 8) & 0x1f, (uint8_t)def[i]);
        break;
    }
    case 0x2b0: {
        uint32_t a = c->a[1];
        for (uint16_t w; (w = RD16(a)) != 0; a += 2) set_vdp_reg((w >> 8) & 0x1f, (uint8_t)w);
        c->a[1] = a;
        break;
    }
    case 0x2d8: set_vdp_reg(1, (uint8_t)(ram16(VDP_REG_CACHE + 2) | 0x40)); break;
    case 0x2dc: set_vdp_reg(1, (uint8_t)(ram16(VDP_REG_CACHE + 2) & ~0x40)); break;
    case 0x2d0: case 0x2d4: {   /* DMA_XFER / DMA_XFER_WORD_RAM: copy d2 words from d1 to VDP address d0 */
        uint32_t src = c->d[1] & 0xffffff;
        vdp_ctrl_write(&M.vdp, (uint16_t)(c->d[0] >> 16));
        vdp_ctrl_write(&M.vdp, (uint16_t)(c->d[0] & 0xff7f));
        for (uint32_t n = c->d[2] & 0xffff; n; n--, src += 2) vdp_data_write(&M.vdp, c->rd16(c, src));
        c->cycles -= (int)(c->d[2] & 0xffff);
        break;
    }
    case 0x2e0: load_pal(c, 0); break;
    case 0x2e4: load_pal(c, 1); break;
    case 0x2e8: copy_pal(); break;
    case 0x304: case 0x308:
        /* wait for the next vertical interrupt; the game's own handler runs it */
        ret = pop32(c);
        c->ipl = 0;
        c->pc = ret;
        c->halted = 2;
        return 1;
    case 0x368:
        RAM8(0xfffd06) = 0x4e; RAM8(0xfffd07) = 0xf9;
        ram16w(0xfffd08, c->a[1] >> 16); ram16w(0xfffd0a, (uint16_t)c->a[1]);
        break;
    case 0x3f0: {  /* default exception handler: rte */
        uint16_t sr = RD16(c->a[7]);
        c->pc = RD32(c->a[7] + 2); c->a[7] += 6;
        rt_set_sr(c, sr);
        return 1;
    }
    case 0x288:   /* soft reset back to the BIOS: treat as quitting the game */
        hle_log("main: BIOS reset requested\n");
        M.quit = 1;
        return 1;
    default:
        return 0;
    }
    c->pc = pop32(c);
    c->cycles -= 40;
    return 1;
}

/* ------------------------------------------------------------------ sub CPU: CD BIOS */
/* CD data source: sectors are served from the extracted disc files (host provides this). */
int  cd_read_sector(uint32_t lba, uint8_t *dst);   /* returns 0 if the sector is unknown */

static struct {
    uint32_t lba, count;      /* ROMREAD request */
    int      reading;
    uint8_t  buf[2048];
    uint32_t cur;
    int      ready;
} cdc;

void cdc_next(void);
static int host_pos = -1;     /* position in the header+data stream read through $FF8008 */
uint32_t cdc_cur_header(void);

int cdc_host_avail(void) { return host_pos >= 0 && host_pos < 2052; }
uint16_t cdc_host_read16(void)
{
    if (!cdc_host_avail()) return 0;
    uint16_t w;
    if (host_pos < 4) {
        uint32_t h = cdc_cur_header();
        w = (uint16_t)(host_pos == 0 ? h >> 16 : h);
    } else {
        w = (uint16_t)(cdc.buf[host_pos - 4] << 8 | cdc.buf[host_pos - 3]);
    }
    host_pos += 2;
    if (host_pos >= 2052) { host_pos = -1; cdc_next(); }   /* sector fully read through the host port */
    return w;
}

static uint8_t bcd(int v) { return (uint8_t)((v / 10) << 4 | (v % 10)); }

static uint32_t sector_header(uint32_t lba)
{
    uint32_t f = lba + 150;
    return (uint32_t)bcd(f / 4500) << 24 | (uint32_t)bcd((f / 75) % 60) << 16 | (uint32_t)bcd(f % 75) << 8 | 1;
}

/* the drive delivers 75 sectors per second; scd.c calls this once per scanline */
static double cdc_credit;
int port_cdc_hold(void);
void cdc_tick(void)
{
    /* while the movie holds the stream, the drive does not run ahead: after the hold the next
       sector comes one sector time later, as it would have on the real drive */
    if (port_cdc_hold()) { cdc_credit = 0; return; }
    if (cdc.reading && cdc_credit < 4) cdc_credit += 75.0 / (60.0 * 262.0);
}

void cdc_next(void)
{
    cdc.ready = 0;
    cdc.lba++;
    if (cdc.count != 0xffffffff && --cdc.count == 0) cdc.reading = 0;
}

int port_cdc_hold(void);
void port_cdc_command(void);
static void cdc_fill(void)
{
    if (cdc.reading && !cdc.ready && cdc.count && cdc_credit >= 1 && !port_cdc_hold()) {
        cdc_credit -= 1;
        cd_read_sector(cdc.lba, cdc.buf);
        cdc.cur = cdc.lba;
        cdc.ready = 1;
    }
}

uint32_t cdc_cur_header(void) { return sector_header(cdc.cur); }

void cdda_play(int track, int loop);
void cdda_stop(void);
void cdda_pause(int on);
void cdda_fader(int vol);
int  cdda_busy(void);

static uint32_t play_frame;

int hle_sub_bios(M68K *c, uint32_t pc)
{
    if (pc != 0x5f22) return 0;
    uint16_t fn = (uint16_t)c->d[0];
    c->c = 0;
    switch (fn) {
    case 0x02: cdda_stop(); break;                                   /* MSC_STOP */
    case 0x03: cdda_pause(1); break;                                 /* MSC_PAUSEON */
    case 0x04: cdda_pause(0); break;                                 /* MSC_PAUSEOFF */
    case 0x09: break;                                                /* ROM_PAUSEOFF */
    case 0x10: break;                                                /* DRV_INIT */
    case 0x11: case 0x12: cdda_play(RD16(c->a[0]), 0); play_frame = M.frame; break;   /* MSC_PLAY / PLAY1 */
    case 0x13: cdda_play(RD16(c->a[0]), 1); play_frame = M.frame; break;              /* MSC_PLAYR */
    case 0x17: case 0x20: case 0x21:                                 /* ROM_READ / READN / READE */
        cdc.lba = RD32(c->a[0]);
        cdc.count = fn == 0x17 ? 0xffffffff : (fn == 0x20 ? RD32(c->a[0] + 4) : RD32(c->a[0] + 4) - cdc.lba + 1);
        cdc.reading = 1; cdc.ready = 0;
        port_cdc_command();
        hle_log("[f%u] ROMREAD fn %02x lba %u count %d\n", M.frame, fn, cdc.lba, (int)cdc.count);
        break;
    case 0x18: cdc.lba = RD32(c->a[0]); cdc.reading = 0; port_cdc_command(); break;     /* ROM_SEEK */
    case 0x80: c->c = 0; break;                                      /* CDB_CHK: command done */
    case 0x81:                                                       /* CDB_STAT */
        /* the drive needs time to seek before audio starts: report "playing" only after ~0.75 s */
        c->a[0] = 0x5a00;                   /* status block in BIOS work RAM, clear of the stack */
        M.prg[0x5a00] = (cdda_busy() && M.frame - play_frame >= 45) ? 0x01 : 0x00;
        M.prg[0x5a01] = 0;
        break;
    case 0x85: case 0x86: cdda_fader((int)(c->d[1] & 0xffff)); break; /* FDR_SET / FDR_CHG */
    case 0x89: cdc.reading = 0; cdc.ready = 0; port_cdc_command(); break;   /* CDC_STOP */
    case 0x8a: cdc_fill(); c->c = !cdc.ready; break;                 /* CDC_STAT: carry = no data */
    case 0x8b:                                                       /* CDC_READ */
        cdc_fill();
        if (!cdc.ready) { c->c = 1; break; }
        c->d[0] = sector_header(cdc.cur);
        c->d[1] = 0;
        host_pos = 0;                      /* data is now readable through $FF8008 */
        break;
    case 0x8c:                                                       /* CDC_TRN: 2048 bytes to a0, header to a1 */
        for (int i = 0; i < 2048; i++) WR8(c->a[0] + i, cdc.buf[i]);
        WR32(c->a[1], sector_header(cdc.cur));
        c->a[0] += 2048; c->a[1] += 4;
        break;
    case 0x8d:                                                       /* CDC_ACK */
        host_pos = -1;
        cdc_next();
        break;
    default:
        hle_log("sub: CD BIOS function %02x not handled\n", fn);
        break;
    }
    c->pc = pop32(c);
    /* status/poll calls are made in busy-wait loops: charge them more time so those loops
       give the frame back quickly instead of spinning on the host CPU */
    c->cycles -= (fn == 0x80 || fn == 0x81 || fn == 0x8a) ? 400 : 60;
    return 1;
}

