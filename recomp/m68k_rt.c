/* Out-of-line runtime helpers for recompiled 68000 code. */
#include "m68k_rt.h"

uint32_t rt_shift(M68K *c, int kind, int left, uint32_t val, uint32_t cnt, int bits)
{
    uint32_t mask = bits == 32 ? 0xffffffffu : ((1u << bits) - 1);
    uint32_t msb = 1u << (bits - 1);
    val &= mask;
    cnt &= 63;
    c->v = 0;
    if (cnt == 0) {
        c->c = (kind == 2) ? c->x : 0;          /* ROXd by 0 copies X into C */
        c->n = (val & msb) != 0; c->z = val == 0;
        return val;
    }
    switch (kind) {
    case 0: /* ASd */
        if (left) {
            uint32_t r = val, vflag = 0;
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t out = (r & msb) != 0;
                r = (r << 1) & mask;
                if (((r & msb) != 0) != out) vflag = 1;
                c->c = c->x = out;
            }
            c->v = vflag; val = r;
        } else {
            uint32_t sign = val & msb;
            for (uint32_t i = 0; i < cnt; i++) {
                c->c = c->x = val & 1;
                val = (val >> 1) | sign;
            }
        }
        break;
    case 1: /* LSd */
        for (uint32_t i = 0; i < cnt; i++) {
            if (left) { c->c = c->x = (val & msb) != 0; val = (val << 1) & mask; }
            else      { c->c = c->x = val & 1; val >>= 1; }
        }
        break;
    case 2: /* ROXd */
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t out;
            if (left) { out = (val & msb) != 0; val = ((val << 1) | c->x) & mask; }
            else      { out = val & 1; val = (val >> 1) | (c->x ? msb : 0); }
            c->x = out;
        }
        c->c = c->x;
        break;
    default: /* ROd */
        for (uint32_t i = 0; i < cnt; i++) {
            if (left) { uint32_t out = (val & msb) != 0; val = ((val << 1) | out) & mask; c->c = out; }
            else      { uint32_t out = val & 1; val = (val >> 1) | (out ? msb : 0); c->c = out; }
        }
        break;
    }
    c->n = (val & msb) != 0; c->z = val == 0;
    return val;
}

uint8_t rt_abcd(M68K *c, uint8_t s, uint8_t d)
{
    unsigned lo = (s & 15) + (d & 15) + c->x;
    unsigned res = (s & 0xf0) + (d & 0xf0) + lo;
    if (lo > 9) res += 6;
    c->x = c->c = res > 0x99;
    if (c->c) res -= 0xa0;
    res &= 0xff;
    if (res) c->z = 0;
    c->n = (res >> 7) & 1;
    c->v = 0;
    return (uint8_t)res;
}

uint8_t rt_sbcd(M68K *c, uint8_t s, uint8_t d)
{
    int lo = (d & 15) - (s & 15) - c->x;
    int res = (d & 0xf0) - (s & 0xf0) + lo;
    if (lo < 0) res -= 6;
    c->x = c->c = res < 0;
    if (c->c) res += 0xa0;
    res &= 0xff;
    if (res) c->z = 0;
    c->n = (res >> 7) & 1;
    c->v = 0;
    return (uint8_t)res;
}

int rt_divu(M68K *c, uint32_t *dreg, uint16_t src)
{
    if (!src) return 0;
    uint32_t q = *dreg / src, r = *dreg % src;
    c->c = 0;
    if (q > 0xffff) { c->v = 1; return 1; }
    c->v = 0; c->n = (q >> 15) & 1; c->z = q == 0;
    *dreg = (r << 16) | q;
    return 1;
}

int rt_divs(M68K *c, uint32_t *dreg, uint16_t src)
{
    if (!src) return 0;
    int32_t dv = (int32_t)*dreg, sv = (int16_t)src;
    if (dv == INT32_MIN && sv == -1) { c->v = 1; c->c = 0; return 1; }
    int32_t q = dv / sv, r = dv % sv;
    c->c = 0;
    if (q < -32768 || q > 32767) { c->v = 1; return 1; }
    c->v = 0; c->n = (q >> 15) & 1; c->z = (q & 0xffff) == 0;
    *dreg = ((uint32_t)(r & 0xffff) << 16) | (q & 0xffff);
    return 1;
}

uint32_t rt_exception(M68K *c, int vector, uint32_t return_pc)
{
    uint16_t sr = rt_get_sr(c);
    if (!c->s) { uint32_t t = c->a[7]; c->a[7] = c->osp; c->osp = t; c->s = 1; }
    c->t = 0;
    c->a[7] -= 4; WR32(c->a[7], return_pc);
    c->a[7] -= 2; WR16(c->a[7], sr);
    return RD32(vector * 4);
}
