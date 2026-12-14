/* Ricoh RF5C164 PCM chip (8 channels, 64 KB wave RAM) as used by the Mega-CD.
 * Sub CPU view: $FF0001.. odd bytes.  Registers 0-8 at byte offsets 0-$11, channel addresses read back
 * at $FF0021 + 4n (low) / $FF0023 + 4n (high), wave RAM window at $FF2001-$FF3FFF (4 KB bank). */
#include <string.h>
#include "scd.h"

typedef struct {
    uint8_t env, pan;
    uint16_t fd, ls;
    uint8_t st;
    uint32_t addr;        /* 16.11 fixed point */
} PcmCh;

static struct {
    PcmCh ch[8];
    uint8_t ctrl;         /* bit7 sounding enable, bit6 mod, bits 0-3 bank / channel */
    uint8_t bank, chan;   /* latched by ctrl writes with MOD=0 / MOD=1 */
    uint8_t off;          /* channel disable bits (1 = off) */
    uint8_t ram[0x10000];
    double  acc;
} P = { .off = 0xff };

static int cur_ch(void) { return P.chan; }

void pcm_write(uint32_t a, uint8_t v)
{
    uint32_t off = (a & 0x3fff) >> 1;
    if (off >= 0x1000) { P.ram[(P.bank << 12) | (off & 0xfff)] = v; return; }
    PcmCh *c = &P.ch[cur_ch()];
    switch (off & 0x1f) {
    case 0: c->env = v; break;
    case 1: c->pan = v; break;
    case 2: c->fd = (c->fd & 0xff00) | v; break;
    case 3: c->fd = (uint16_t)((c->fd & 0xff) | v << 8);
        break;
    case 4: c->ls = (c->ls & 0xff00) | v; break;
    case 5: c->ls = (uint16_t)((c->ls & 0xff) | v << 8); break;
    case 6: c->st = v; break;
    case 7: P.ctrl = v; if (v & 0x40) P.chan = v & 7; else P.bank = v & 15; break;
    case 8: {
        uint8_t turned_on = P.off & ~v;
        for (int i = 0; i < 8; i++)
            if (turned_on & (1 << i)) P.ch[i].addr = (uint32_t)P.ch[i].st << 19;
        P.off = v;
        break;
    }
    }
}

uint8_t pcm_read(uint32_t a)
{
    uint32_t off = (a & 0x3fff) >> 1;
    if (off >= 0x1000) return P.ram[(P.bank << 12) | (off & 0xfff)];
    if (off >= 0x10 && off < 0x20) {
        PcmCh *c = &P.ch[(off - 0x10) >> 1];
        uint16_t pos = (uint16_t)(c->addr >> 11);
        return (off & 1) ? pos >> 8 : (uint8_t)pos;
    }
    return 0;
}

/* run the chip for one scanline; mixes into the host audio buffer if one is provided */
void pcm_audio_out(int16_t l, int16_t r);
void pcm_tick_line(void)
{
    P.acc += 32552.0 / (60.0 * 262.0);
    while (P.acc >= 1.0) {
        P.acc -= 1.0;
        int32_t L = 0, R = 0;
        if (P.ctrl & 0x80) {
            for (int i = 0; i < 8; i++) {
                PcmCh *c = &P.ch[i];
                if (P.off & (1 << i)) continue;
                uint8_t s = P.ram[(c->addr >> 11) & 0xffff];
                if (s == 0xff) {                       /* loop marker */
                    c->addr = (uint32_t)c->ls << 11;
                    s = P.ram[c->ls];
                    if (s == 0xff) continue;
                }
                int v = (s & 0x80) ? (s & 0x7f) : -(s & 0x7f);   /* sign-magnitude, bit 7 set = positive */
                v *= c->env;
                L += (v * (c->pan & 15)) >> 6;
                R += (v * (c->pan >> 4)) >> 6;
                c->addr = (c->addr + c->fd) & 0x7ffffff;
            }
        }
        if (L > 32767) L = 32767; if (L < -32768) L = -32768;
        if (R > 32767) R = 32767; if (R < -32768) R = -32768;
        pcm_audio_out((int16_t)L, (int16_t)R);
    }
}
#ifdef KEIO_TEST
#include <stdio.h>
void pcm_debug(void)
{
    fprintf(stderr, "PCM ctrl %02x off %02x\n", P.ctrl, P.off);
    for (int i = 0; i < 8; i++)
        fprintf(stderr, "  ch%d env %02x pan %02x fd %04x ls %04x st %02x addr %05x\n", i, P.ch[i].env, P.ch[i].pan, P.ch[i].fd, P.ch[i].ls, P.ch[i].st, P.ch[i].addr >> 11);
    int nz = 0; for (int i = 0; i < 0x10000; i++) nz += P.ram[i] != 0;
    fprintf(stderr, "  wave RAM nonzero %d\n", nz);
}
#endif
