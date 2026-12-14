/* Mega Drive + Mega-CD system layer for the recompiled Keio code.
 *
 * Two 68000 "threads" (main and sub) run recompiled blocks.  The host interleaves them in slices
 * of a scanline or so, raises interrupts, and services jumps into the BIOS with native code (hle.c).
 */
#include <string.h>
#ifdef KEIO_TEST
#include <stdlib.h>
#endif
#include "scd.h"
#include "port_ui.h"



#define MAIN_CYCLES_PER_LINE 488      /* 7.67 MHz / 60 Hz / 262 lines */
#define SUB_CYCLES_PER_LINE  796      /* 12.5 MHz */
#define LINES 262

/* magic return addresses used to come back from host-raised interrupts on the sub CPU */
#define SUB_IRET_MAGIC 0x00fffff0u

/* ------------------------------------------------------------------ main CPU memory */
static uint8_t io_read(uint32_t a)
{
    switch (a & 0x1f) {
    case 0x01: return 0xa0;                          /* version: overseas NTSC, Mega-CD attached */
    case 0x03: case 0x05: {
        int p = ((a & 0x1f) - 3) / 2;
        uint16_t b = M.pad[p];
        uint8_t v;
        if (M.io_th[p] & 0x40)  /* TH high: ?1CBRLDU */
            v = 0x40 | (~((b & 0x0f) | ((b >> 4) & 1) << 4 | ((b >> 5) & 1) << 5) & 0x3f);
        else                    /* TH low:  ?0SA00DU */
            v = (~((b & 3) | ((b >> 6) & 1) << 4 | ((b >> 7) & 1) << 5) & 0x33);
        return v;
    }
    case 0x09: case 0x0b: return M.io_ctrl[((a & 0x1f) - 9) / 2];
    default: return 0;
    }
}

static void io_write(uint32_t a, uint8_t v)
{
    switch (a & 0x1f) {
    case 0x03: case 0x05: M.io_th[((a & 0x1f) - 3) / 2] = v; break;
    case 0x09: case 0x0b: M.io_ctrl[((a & 0x1f) - 9) / 2] = v; break;
    }
}

static uint8_t ga_main_read8(uint32_t a)
{
    a &= 0x3f;
    M.main.cycles -= 24;     /* status registers are read in busy-wait loops: make those loops yield sooner */
    switch (a) {
    case 0x00: return 0;
    case 0x01: return 0x01;                          /* sub CPU running, bus not requested */
    case 0x02: return 0;
    case 0x03: return M.memmode;
    case 0x0e: return M.main_flag;
    case 0x0f: return M.sub_flag;
    default:
        if (a >= 0x10 && a < 0x20) return M.comm_cmd[a - 0x10];
        if (a >= 0x20 && a < 0x30) return M.comm_stat[a - 0x20];
        return 0;
    }
}

static void ga_main_write8(uint32_t a, uint8_t v)
{
    a &= 0x3f;
    switch (a) {
    case 0x00: if (v & 1) M.ifl2 = 1; break;
    case 0x03:
        if (!(M.memmode & 4)) {                      /* 2M mode: DMNA=1 gives Word RAM to the sub CPU */
            if (v & 2) { M.memmode = (M.memmode & ~1) | 2; M.main_has_wram = 0; }
        } else {
            if (!(v & 2)) M.memmode |= 2;            /* 1M: swap request */
        }
        M.memmode = (M.memmode & 0x3f) | (v & 0xc0);
        break;
    case 0x0e: if ((v ^ M.main_flag) & 0x80) hle_log("[f%u] main flag bit7 -> %d (pc %06x)\n", M.frame, v >> 7, M.main.pc); M.main_flag = v; break;
    default:
        if (a >= 0x10 && a < 0x20) M.comm_cmd[a - 0x10] = v;
        break;
    }
}

/* The Boot ROM's vector table sends exceptions to the RAM jump table at $FFFD00 (6 bytes per entry). */
static uint32_t boot_vector(int v)
{
    switch (v) {
    case 0: return 0xfffd00;
    case 1: return 0xfffd00;
    case 30: return 0xfffd06;             /* level 6: VBLANK */
    case 28: return 0xfffd0c;             /* level 4: HBLANK */
    case 26: return 0xfffd12;             /* level 2 */
    default:
        if (v >= 32 && v < 48) return 0xfffd18 + (v - 32) * 6;   /* TRAP #n */
        return 0xfffd00;
    }
}

static uint8_t main_rd8(M68K *c, uint32_t a)
{
    (void)c;
    if (a >= 0xff0000) return M.ram[a & 0xffff];
    if (a < 0x100) return (uint8_t)(boot_vector(a >> 2) >> (8 * (3 - (a & 3))));
    if (a >= 0x200000 && a < 0x240000) return M.wram[a & 0x3ffff];
    if (a >= 0x020000 && a < 0x040000) return M.prg[((M.memmode >> 6) & 3) * 0x20000 + (a & 0x1ffff)];
    if (a >= 0xc00000 && a < 0xc00020) {
        uint16_t w;
        if ((a & 0x1f) < 4) w = vdp_data_read(&M.vdp);
        else if ((a & 0x1f) < 8) w = vdp_status(&M.vdp);
        else w = vdp_hv(&M.vdp);
        return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
    }
    if (a >= 0xa12000 && a < 0xa12040) return ga_main_read8(a);
    if (a >= 0xa10000 && a < 0xa10020) return io_read(a);
    if (a == 0xa11100 || a == 0xa11101) return 0;   /* Z80 bus always granted */
    return 0;
}

static uint16_t main_rd16(M68K *c, uint32_t a)
{
    if (a >= 0xff0000) return (uint16_t)(M.ram[a & 0xffff] << 8 | M.ram[(a + 1) & 0xffff]);
    if (a >= 0xc00000 && a < 0xc00020) {
        if ((a & 0x1f) < 4) return vdp_data_read(&M.vdp);
        if ((a & 0x1f) < 8) return vdp_status(&M.vdp);
        return vdp_hv(&M.vdp);
    }
    return (uint16_t)(main_rd8(c, a) << 8 | main_rd8(c, a + 1));
}

static void main_wr8(M68K *c, uint32_t a, uint8_t v)
{
    (void)c;
    if (a >= 0xff0000) { M.ram[a & 0xffff] = v; return; }
    if (a >= 0x200000 && a < 0x240000) { M.wram[a & 0x3ffff] = v; return; }
    if (a >= 0x020000 && a < 0x040000) { M.prg[((M.memmode >> 6) & 3) * 0x20000 + (a & 0x1ffff)] = v; return; }
    if (a >= 0xc00000 && a < 0xc00020) {
        if ((a & 0x1f) == 0x11) return;              /* PSG: not used by the game's music */
        uint16_t w = v | v << 8;
        if ((a & 0x1f) < 4) vdp_data_write(&M.vdp, w); else if ((a & 0x1f) < 8) vdp_ctrl_write(&M.vdp, w);
        return;
    }
    if (a >= 0xa12000 && a < 0xa12040) { ga_main_write8(a, v); return; }
    if (a >= 0xa10000 && a < 0xa10020) { io_write(a, v); return; }
}

static void main_wr16(M68K *c, uint32_t a, uint16_t v)
{
    if (a >= 0xff0000) { M.ram[a & 0xffff] = v >> 8; M.ram[(a + 1) & 0xffff] = (uint8_t)v; return; }
    if (a >= 0xc00000 && a < 0xc00020) {
        if ((a & 0x1f) < 4) vdp_data_write(&M.vdp, v); else if ((a & 0x1f) < 8) vdp_ctrl_write(&M.vdp, v);
        return;
    }
    if (a >= 0xa12000 && a < 0xa12040) {
        /* word writes to $A12002 only touch the low byte (memory mode); others write both */
        if ((a & 0x3e) == 0x02) { ga_main_write8(a + 1, (uint8_t)v); return; }
        ga_main_write8(a, v >> 8); ga_main_write8(a + 1, (uint8_t)v);
        return;
    }
    main_wr8(c, a, v >> 8); main_wr8(c, a + 1, (uint8_t)v);
}

/* ------------------------------------------------------------------ sub CPU memory */
int cdc_host_avail(void);
uint16_t cdc_host_read16(void);
static uint16_t cdc_word; static int cdc_word_half;

static uint8_t ga_sub_read8(uint32_t a)
{
    a &= 0x1ff;
    M.sub.cycles -= 24;      /* see ga_main_read8 */
    switch (a) {
    case 0x04: return (uint8_t)((M.ga[4] & 0x07) | (cdc_host_avail() ? 0x40 : 0x80));
    case 0x08: cdc_word = cdc_host_read16(); cdc_word_half = 1; return cdc_word >> 8;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: {
        /* font bit expansion: each set/clear bit of $804E becomes the colour nibble from $804D */
        uint16_t bits = (uint16_t)(M.ga[0x4e] << 8 | M.ga[0x4f]);
        uint8_t col = M.ga[0x4d];
        int group = (a - 0x50) >> 1;               /* $8050 = bits 15..12 ... $8056 = bits 3..0 */
        uint16_t w = 0;
        for (int k = 0; k < 4; k++) {
            int bit = (bits >> (15 - group * 4 - k)) & 1;
            w = (uint16_t)(w << 4 | (bit ? (col >> 4) : (col & 15)));
        }
        return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
    }
    case 0x09: if (!cdc_word_half) cdc_word = cdc_host_read16(); cdc_word_half = 0; return (uint8_t)cdc_word;
    case 0x03: return M.memmode;
    case 0x0e: return M.main_flag;
    case 0x0f: return M.sub_flag;
    case 0x30: return M.timer >> 8;
    case 0x31: return (uint8_t)M.timer;
    case 0x33: return M.sub_int_mask;
    default:
        if (a >= 0x10 && a < 0x20) return M.comm_cmd[a - 0x10];
        if (a >= 0x20 && a < 0x30) return M.comm_stat[a - 0x20];
        if (a < 0x80) return M.ga[a];
        return 0;
    }
}

void asic_write(uint32_t reg, uint8_t v);

static void ga_sub_write8(uint32_t a, uint8_t v)
{
    a &= 0x1ff;
    switch (a) {
    case 0x03:
        if (!(v & 4)) {                              /* 2M mode: RET=1 gives Word RAM back to main */
            if (v & 1) { M.memmode = (M.memmode & ~2) | 1; M.main_has_wram = 1; }
            M.memmode &= ~4;
        } else {
            M.memmode = (M.memmode & ~5) | (v & 5);
            M.memmode &= ~2;                         /* swap done */
        }
        M.memmode = (M.memmode & 0xc7) | (v & 0x18);
        break;
    case 0x0f: M.sub_flag = v; break;
    case 0x31: M.timer = M.timer_count = v; break;
    case 0x33: M.sub_int_mask = v; break;
    default:
        if (a >= 0x20 && a < 0x30) { M.comm_stat[a - 0x20] = v; break; }
        if (a >= 0x58 && a < 0x68) { asic_write(a, v); break; }
        if (a < 0x80) M.ga[a] = v;
        break;
    }
}

static uint8_t sub_rd8(M68K *c, uint32_t a)
{
    (void)c;
    if (a < 0x80000) return M.prg[a];
    if (a < 0x0c0000) return M.wram[a & 0x3ffff];
    if (a < 0x0e0000) return M.wram[a & 0x1ffff];   /* 1M view: TODO bank select */
    if (a >= 0xff8000 && a < 0xff8200) return ga_sub_read8(a);
    if (a >= 0xff0000 && a < 0xff4000) { uint8_t pcm_read(uint32_t); return (a & 1) ? pcm_read(a) : 0; }
    if (a >= 0xfe0000 && a < 0xfe4000) return 0;    /* backup RAM: not emulated yet */
    return 0;
}

static uint16_t sub_rd16(M68K *c, uint32_t a)
{
    if (a < 0x80000) return (uint16_t)(M.prg[a] << 8 | M.prg[a + 1]);
    return (uint16_t)(sub_rd8(c, a) << 8 | sub_rd8(c, a + 1));
}

void pcm_write(uint32_t a, uint8_t v);

static void sub_wr8(M68K *c, uint32_t a, uint8_t v)
{
    (void)c;
    if (a < 0x80000) { M.prg[a] = v; return; }
    if (a < 0x0c0000) { M.wram[a & 0x3ffff] = v; return; }
    if (a < 0x0e0000) { M.wram[a & 0x1ffff] = v; return; }
    if (a >= 0xff8000 && a < 0xff8200) { ga_sub_write8(a, v); return; }
    if (a >= 0xff0000 && a < 0xff4000) { if (a & 1) pcm_write(a, v); return; }
}

static void sub_wr16(M68K *c, uint32_t a, uint16_t v)
{
    if (a < 0x80000) { M.prg[a] = v >> 8; M.prg[a + 1] = (uint8_t)v; return; }
    if (a >= 0xff8000 && a < 0xff8200 && (a & 0x1fe) == 0x02) { ga_sub_write8(a + 1, (uint8_t)v); return; }
    sub_wr8(c, a, v >> 8); sub_wr8(c, a + 1, (uint8_t)v);
}

/* ------------------------------------------------------------------ overlays */
uint8_t *rt_main_ram, *rt_sub_prg;

static const CodeBlock *find_block(const CodeBlock *tab, int n, M68K *c, uint32_t pc, const uint8_t *mem, uint32_t mem_base)
{
    /* one-entry cache per CPU: re-check the signature only when the PC leaves the cached block's
       range or once per frame (an overlay may have been loaded over it) */
    static const CodeBlock *cache[2][2];
    static uint32_t cache_frame[2][2];
    int k = c == &M.sub;
    for (int j = 0; j < 2; j++) {
        const CodeBlock *b0 = cache[k][j];
        if (b0 && pc >= b0->base && pc < b0->base + b0->size && cache_frame[k][j] == M.frame) return b0;
    }
    for (int i = 0; i < n; i++) {
        const CodeBlock *b = &tab[i];
        if (pc < b->base || pc >= b->base + b->size) continue;
        if (b->sig && memcmp(mem + (b->base - mem_base) + b->sig_off, b->sig, 32)) continue;
        cache[k][1] = cache[k][0]; cache_frame[k][1] = cache_frame[k][0];
        cache[k][0] = b; cache_frame[k][0] = M.frame;
        return b;
    }
    return NULL;
}

/* follow a `jmp xxxxxx.l` in the RAM jump table */
static int follow_ram_jump(M68K *c)
{
    uint32_t a = c->pc & 0xffff;
    if ((M.ram[a] << 8 | M.ram[a + 1]) != 0x4ef9) return 0;
    c->pc = ((uint32_t)M.ram[a + 2] << 24 | M.ram[a + 3] << 16 | M.ram[a + 4] << 8 | M.ram[a + 5]) & 0xffffff;
    return 1;
}

static uint32_t run_main_slice(M68K *c)
{
    while (c->cycles > 0 && !c->halted) {
        uint32_t pc = c->pc & 0xffffff;
        if (pc < 0x400) {
            if (!hle_main_bios(c, pc)) { hle_log("main: unhandled BIOS call %06x\n", pc); M.quit = 1; return 0; }
            continue;
        }
        if (pc >= 0xfffd00 && pc < 0xfffe00) {
            if (follow_ram_jump(c)) continue;
            hle_log("main: bad RAM jump table entry %06x\n", pc); M.quit = 1; return 0;
        }
        const CodeBlock *b = find_block(main_blocks, n_main_blocks, c, pc, M.ram, 0xff0000);
        if (!b) { hle_log("main: no compiled code at %06x\n", pc); M.quit = 1; return 0; }
        int32_t before = c->cycles;
        uint32_t r = b->fn(c, pc);
        if (r == RT_FAULT) { hle_log("main: fault at %06x\n", c->pc); M.quit = 1; return 0; }
        if (r == pc && c->cycles == before) {
            hle_log("main: %06x is not compiled in block %s\n", pc, b->name); hle_missing(b->name, pc); M.quit = 1; return 0;
        }
        if (r >= RT_TRAP_BASE && r < RT_TRAP_BASE + 16) {
            c->pc = rt_exception(c, 32 + (r - RT_TRAP_BASE), c->pc + 2);
            continue;
        }
        c->pc = r;
    }
    return 0;
}

static uint32_t run_sub_slice(M68K *c);

/* ------------------------------------------------------------------ interrupts */
static void main_irq(int level)
{
    M68K *c = &M.main;
    if (level <= c->ipl && level != 7) return;
    c->halted = 0;
    c->pc = rt_exception(c, 24 + level, c->pc);
    c->ipl = level;
}


/* sub CPU level-2 interrupt: the BIOS handler saves all registers and calls the third SP entry */
static M68K sub_saved;
static int sub_in_irq;

static void sub_irq2(void)
{
    M68K *c = &M.sub;
    if (sub_in_irq || !(M.sub_int_mask & 4)) return;
    sub_saved = *c;
    sub_in_irq = 1;
    c->halted = 0;
    c->ipl = 2;
    c->a[7] -= 4; WR32(c->a[7], SUB_IRET_MAGIC);
    c->pc = 0x6032;                       /* SP entry 2 (from the SP header) */
}

static void sub_irq(int level)
{
    M68K *c = &M.sub;
    if (level <= c->ipl || !(M.sub_int_mask & (1 << level))) return;
    c->halted = 0;
    c->pc = rt_exception(c, 24 + level, c->pc);
    c->ipl = level;
    c->pc = 0x5f76 + (level - 1) * 6;     /* the CD BIOS vectors point at its jump table */
}

static uint32_t run_sub_slice(M68K *c)
{
    while (c->cycles > 0 && !c->halted) {
        uint32_t pc = c->pc & 0xffffff;
        if (pc >= 0x5f40 && pc < 0x6000 && (M.prg[pc] << 8 | M.prg[pc + 1]) == 0x4ef9) {
            c->pc = ((uint32_t)M.prg[pc + 2] << 24 | M.prg[pc + 3] << 16 | M.prg[pc + 4] << 8 | M.prg[pc + 5]) & 0xffffff;
            continue;
        }
        if (pc == SUB_IRET_MAGIC) {
            int32_t cyc = c->cycles;
            *c = sub_saved; c->cycles = cyc; sub_in_irq = 0;
            continue;
        }
        if (pc >= 0x5e00 && pc < 0x6000) {
            if (!hle_sub_bios(c, pc)) { hle_log("sub: unhandled BIOS call %06x\n", pc); M.quit = 1; return 0; }
            continue;
        }
#ifdef KEIO_TEST
        if (pc == 0x615a && c->d[0] == 5) {            /* test hook: KEIO_STAGE=n starts stage n instead of 1 */
            const char *st = getenv("KEIO_STAGE");
            if (st && atoi(st) > 0) {
                int k = atoi(st);
                c->d[0] = (uint32_t)(5 + k);
                M.ram[0xf802] = 0; M.ram[0xf803] = (uint8_t)k;
                hle_log("test hook: forcing stage program %d\n", 5 + k);
            }
        }
#endif
        if (pc == 0xb008) port_program_start(M.prg[0x620a] << 8 | M.prg[0x620b]);
        if (pc == 0xb008) hle_log("[f%u] sub program start: index %u (d0=%x d1=%x)\n", M.frame, (M.prg[0x620a] << 8 | M.prg[0x620b]), c->d[0], c->d[1]);
        const CodeBlock *b = find_block(sub_blocks, n_sub_blocks, c, pc, M.prg, 0);
        if (!b) { hle_log("sub: no compiled code at %06x\n", pc); M.quit = 1; return 0; }
        int32_t before = c->cycles;
        uint32_t r = b->fn(c, pc);
        if (r == RT_FAULT) { hle_log("sub: fault at %06x\n", c->pc); M.quit = 1; return 0; }
        if (r == pc && c->cycles == before) {
            hle_log("sub: %06x is not compiled in block %s\n", pc, b->name); hle_missing(b->name, pc); M.quit = 1; return 0;
        }
        if (r >= RT_TRAP_BASE && r < RT_TRAP_BASE + 16) {
            c->pc = rt_exception(c, 32 + (r - RT_TRAP_BASE), c->pc + 2);
            continue;
        }
        c->pc = r;
    }
    return 0;
}

/* ------------------------------------------------------------------ frame loop */
void scd_run_frame(void)
{
    VDP *v = &M.vdp;
    for (int line = 0; line < LINES && !M.quit; line++) {
        v->line = line;
        if (line < 224) {
            if (v->reg[0] & 0x10) {
                if (--v->hcounter < 0) { v->hcounter = v->reg[10]; v->hint_pending = 1; main_irq(4); }
            }
        } else {
            v->hcounter = v->reg[10];
        }
        if (line == 224) {
            v->vint_pending = 1;
            if (v->reg[1] & 0x20) main_irq(6);
        }
        M.main.cycles += MAIN_CYCLES_PER_LINE;
        run_main_slice(&M.main);
        if (M.ifl2) { M.ifl2 = 0; sub_irq2(); }
        { int asic_tick(void); if (asic_tick()) sub_irq(1); }
        { void cdc_tick(void); cdc_tick(); }
        { void pcm_tick_line(void); pcm_tick_line(); }
        /* GA timer: one tick per 30.72 us, interrupt (level 3) when the count expires */
        if (M.timer && (M.sub_int_mask & 8)) {
            static double acc;
            acc += 63.56;
            double period = (M.timer + 1) * 30.72;
            if (acc >= period) { acc -= period; sub_irq(3); }
        }
        M.sub.cycles += SUB_CYCLES_PER_LINE;
        run_sub_slice(&M.sub);
        if (line < 224 && !M.no_render) {
            vdp_render_line(v, line);
            if (line == 223) port_frame_overlay();
        }
    }
    M.frame++;
}

/* ------------------------------------------------------------------ boot */
static void cpu_setup(M68K *c, int is_main)
{
    memset(c, 0, sizeof *c);
    c->s = 1; c->ipl = 7;
    if (is_main) { c->rd8 = main_rd8; c->rd16 = main_rd16; c->wr8 = main_wr8; c->wr16 = main_wr16; }
    else         { c->rd8 = sub_rd8;  c->rd16 = sub_rd16;  c->wr8 = sub_wr8;  c->wr16 = sub_wr16; }
}

int scd_boot_images(void);   /* host: loads IP/SP images into RAM */

void scd_init(const char *data_dir)
{
    memset(g_machine, 0, sizeof *g_machine);
    rt_main_ram = M.ram;
    rt_sub_prg = M.prg;
    M.data_dir = data_dir;
    cpu_setup(&M.main, 1);
    cpu_setup(&M.sub, 0);
    vdp_reset(&M.vdp);
    M.memmode = 1; M.main_has_wram = 1;
    M.io_th[0] = M.io_th[1] = 0x40;
    scd_boot_images();
    /* the Boot ROM leaves the VDP in its default state (VINT enabled, display off) */
    {
        static const uint16_t def[] = { 0x8004, 0x8124, 0x9011, 0x8b00, 0x8c81, 0x8700, 0x8a00, 0x8f02, 0x9100, 0x9200,
                                        0x8230, 0x8407, 0x8578, 0x8d3f, 0 };
        for (int i = 0; def[i]; i++) {
            vdp_ctrl_write(&M.vdp, def[i]);
            M.ram[0xfdb4 + ((def[i] >> 8) & 0x1f) * 2] = def[i] >> 8;
            M.ram[0xfdb5 + ((def[i] >> 8) & 0x1f) * 2] = (uint8_t)def[i];
        }
    }
    /* main: the IP proper starts after the security block, stack at $FFFD00, interrupts enabled */
    M.main.a[7] = 0xfffd00; M.main.pc = 0xff0584; M.main.ipl = 0;
    /* RAM jump table entries used by the IP: level 6 (VINT) and level 4 (HINT) */
    /* RAM jump table: every entry defaults to the Boot ROM's "return from exception" stub at $3F0 */
    for (int e = 0; e < 0x60; e += 6) {
        M.ram[0xfd00 + e] = 0x4e; M.ram[0xfd01 + e] = 0xf9;
        M.ram[0xfd02 + e] = 0; M.ram[0xfd03 + e] = 0; M.ram[0xfd04 + e] = 0x03; M.ram[0xfd05 + e] = 0xf0;
    }
    /* sub: BIOS calls SP entry 0 (init) then entry 1 (main loop) */
    M.sub.a[7] = 0x5e80; M.sub.ipl = 0;
    M.sub.a[7] -= 4; M.sub.wr16(&M.sub, M.sub.a[7], 0x0000); M.sub.wr16(&M.sub, M.sub.a[7] + 2, 0x605e);
    M.sub.pc = 0x602a;
    M.sub_int_mask = 0x04;
}
