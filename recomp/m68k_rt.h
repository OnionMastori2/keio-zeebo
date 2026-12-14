/* Runtime support for code produced by the Keio 68000 static recompiler. */
#ifndef M68K_RT_H
#define M68K_RT_H
#include <stdint.h>

typedef struct M68K {
    uint32_t d[8];
    uint32_t a[8];          /* a[7] is the active stack pointer */
    uint32_t osp;           /* the inactive stack pointer (USP when in supervisor mode, SSP otherwise) */
    uint32_t pc;
    uint8_t  x, n, z, v, c; /* condition flags, each 0/1 */
    uint8_t  s, t, ipl;     /* supervisor, trace, interrupt mask */
    int32_t  cycles;        /* time budget; generated code returns to the host when it runs out */
    int      halted;        /* set by STOP */
    void    *host;          /* owner (main / sub machine) */
    /* memory interface */
    uint8_t  (*rd8)(struct M68K *, uint32_t);
    uint16_t (*rd16)(struct M68K *, uint32_t);
    void     (*wr8)(struct M68K *, uint32_t, uint8_t);
    void     (*wr16)(struct M68K *, uint32_t, uint16_t);
} M68K;

/* Fast paths: generated code for the main CPU reads/writes work RAM ($FF0000-$FFFFFF) directly and
   code for the sub CPU does the same for PRG-RAM ($000000-$07FFFF); everything else goes through
   the machine's memory handlers. */
extern uint8_t *rt_main_ram, *rt_sub_prg;
static inline uint8_t rt_rd8(M68K *c, uint32_t a) {
    a &= 0xffffff;
#if defined(RT_CPU_MAIN)
    if (a >= 0xff0000) return rt_main_ram[a & 0xffff];
#elif defined(RT_CPU_SUB)
    if (a < 0x80000) return rt_sub_prg[a];
#endif
    return c->rd8(c, a);
}
static inline uint16_t rt_rd16(M68K *c, uint32_t a) {
    a &= 0xffffff;
#if defined(RT_CPU_MAIN)
    if (a >= 0xff0000) { const uint8_t *p = rt_main_ram + (a & 0xffff); return (uint16_t)(p[0] << 8 | p[1]); }
#elif defined(RT_CPU_SUB)
    if (a < 0x7ffff) { const uint8_t *p = rt_sub_prg + a; return (uint16_t)(p[0] << 8 | p[1]); }
#endif
    return c->rd16(c, a);
}
static inline void rt_wr8(M68K *c, uint32_t a, uint8_t v) {
    a &= 0xffffff;
#if defined(RT_CPU_MAIN)
    if (a >= 0xff0000) { rt_main_ram[a & 0xffff] = v; return; }
#elif defined(RT_CPU_SUB)
    if (a < 0x80000) { rt_sub_prg[a] = v; return; }
#endif
    c->wr8(c, a, v);
}
static inline void rt_wr16(M68K *c, uint32_t a, uint16_t v) {
    a &= 0xffffff;
#if defined(RT_CPU_MAIN)
    if (a >= 0xff0000) { uint8_t *p = rt_main_ram + (a & 0xffff); p[0] = v >> 8; p[1] = (uint8_t)v; return; }
#elif defined(RT_CPU_SUB)
    if (a < 0x7ffff) { uint8_t *p = rt_sub_prg + a; p[0] = v >> 8; p[1] = (uint8_t)v; return; }
#endif
    c->wr16(c, a, v);
}
#define RD8(a)   rt_rd8(c, (a))
#define RD16(a)  rt_rd16(c, (a))
#define WR8(a,v) rt_wr8(c, (a), (uint8_t)(v))
#define WR16(a,v) rt_wr16(c, (a), (uint16_t)(v))
static inline uint32_t rt_rd32(M68K *c, uint32_t a) { return ((uint32_t)RD16(a) << 16) | RD16(a + 2); }
static inline void rt_wr32(M68K *c, uint32_t a, uint32_t v) { WR16(a, v >> 16); WR16(a + 2, v); }
#define RD32(a)  rt_rd32(c, (a))
#define WR32(a,v) rt_wr32(c, (a), (v))

static inline uint16_t rt_get_sr(M68K *c) {
    return (uint16_t)((c->t << 15) | (c->s << 13) | (c->ipl << 8) |
                      (c->x << 4) | (c->n << 3) | (c->z << 2) | (c->v << 1) | c->c);
}
static inline void rt_set_ccr(M68K *c, uint16_t v) {
    c->x = (v >> 4) & 1; c->n = (v >> 3) & 1; c->z = (v >> 2) & 1; c->v = (v >> 1) & 1; c->c = v & 1;
}
static inline void rt_set_sr(M68K *c, uint16_t v) {
    uint8_t s = (v >> 13) & 1;
    rt_set_ccr(c, v);
    c->t = (v >> 15) & 1; c->ipl = (v >> 8) & 7;
    if (s != c->s) { uint32_t t = c->a[7]; c->a[7] = c->osp; c->osp = t; c->s = s; }
}

/* sign extension helpers */
#define SX8(v)  ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v) ((uint32_t)(int32_t)(int16_t)(v))

/* flag helpers: res/src/dst already masked to the operand size */
#define MSB(v, bits) (((v) >> ((bits) - 1)) & 1)
static inline void rt_logic(M68K *c, uint32_t res, int bits) {
    c->n = MSB(res, bits); c->z = res == 0; c->v = 0; c->c = 0;
}
static inline uint32_t rt_add(M68K *c, uint32_t s, uint32_t d, int bits, int setx) {
    uint32_t mask = bits == 32 ? 0xffffffffu : ((1u << bits) - 1);
    uint64_t r64 = (uint64_t)(s & mask) + (d & mask);
    uint32_t r = (uint32_t)r64 & mask;
    c->n = MSB(r, bits); c->z = r == 0;
    c->v = MSB((s ^ r) & (d ^ r), bits);
    c->c = (r64 >> bits) & 1;
    if (setx) c->x = c->c;
    return r;
}
static inline uint32_t rt_sub(M68K *c, uint32_t s, uint32_t d, int bits, int setx) {  /* d - s */
    uint32_t mask = bits == 32 ? 0xffffffffu : ((1u << bits) - 1);
    uint32_t r = (d - s) & mask;
    c->n = MSB(r, bits); c->z = r == 0;
    c->v = MSB((s ^ d) & (r ^ d), bits);
    c->c = (s & mask) > (d & mask);
    if (setx) c->x = c->c;
    return r;
}
static inline uint32_t rt_addx(M68K *c, uint32_t s, uint32_t d, int bits) {
    uint32_t mask = bits == 32 ? 0xffffffffu : ((1u << bits) - 1);
    uint64_t r64 = (uint64_t)(s & mask) + (d & mask) + c->x;
    uint32_t r = (uint32_t)r64 & mask;
    c->n = MSB(r, bits); if (r) c->z = 0;
    c->v = MSB((s ^ r) & (d ^ r), bits);
    c->x = c->c = (r64 >> bits) & 1;
    return r;
}
static inline uint32_t rt_subx(M68K *c, uint32_t s, uint32_t d, int bits) {
    uint32_t mask = bits == 32 ? 0xffffffffu : ((1u << bits) - 1);
    uint64_t r64 = (uint64_t)(d & mask) - (s & mask) - c->x;
    uint32_t r = (uint32_t)r64 & mask;
    c->n = MSB(r, bits); if (r) c->z = 0;
    c->v = MSB((s ^ d) & (r ^ d), bits);
    c->x = c->c = (r64 >> bits) & 1;
    return r;
}
static inline int rt_cond(M68K *c, int cc) {
    switch (cc) {
    case 0: return 1;                 case 1: return 0;
    case 2: return !c->c && !c->z;    case 3: return c->c || c->z;
    case 4: return !c->c;             case 5: return c->c;
    case 6: return !c->z;             case 7: return c->z;
    case 8: return !c->v;             case 9: return c->v;
    case 10: return !c->n;            case 11: return c->n;
    case 12: return c->n == c->v;     case 13: return c->n != c->v;
    case 14: return !c->z && c->n == c->v;
    default: return c->z || c->n != c->v;
    }
}

/* shifts and rotates: value masked to size; returns the result and sets flags */
uint32_t rt_shift(M68K *c, int kind, int left, uint32_t val, uint32_t cnt, int bits);
uint8_t rt_abcd(M68K *c, uint8_t s, uint8_t d);
uint8_t rt_sbcd(M68K *c, uint8_t s, uint8_t d);
int rt_divu(M68K *c, uint32_t *dreg, uint16_t src);   /* returns 0 on divide by zero */
int rt_divs(M68K *c, uint32_t *dreg, uint16_t src);

/* exceptions raised by generated code: returns the handler PC */
uint32_t rt_exception(M68K *c, int vector, uint32_t return_pc);
int port_hook(M68K *c, uint32_t addr);   /* port UI hooks (runtime/port_ui.c) */

#ifdef RT_TRACE_ON
void rt_trace(M68K *c, uint32_t pc);
#define RT_TRACE(c, pc) rt_trace(c, pc)
#else
#define RT_TRACE(c, pc) ((void)0)
#endif

/* host hook: generated code returns this to the host when it leaves the compiled region */
#endif
