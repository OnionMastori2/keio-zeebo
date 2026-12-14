/* Linux test host: runs the recompiled game headless and dumps frames as PPM. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "scd.h"
#include "port_ui.h"

static Machine machine_storage;
Machine *g_machine = &machine_storage;
void hle_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); }
void hle_missing(const char *block, uint32_t pc)
{
    FILE *f = fopen("missing.txt", "a");
    if (f) { fprintf(f, "%s %06x\n", block, pc); fclose(f); }
}

static FILE *iso;
#ifdef RT_TRACE_ON
static uint32_t tr[2][64]; static int tri[2];
void rt_trace(M68K *c, uint32_t pc) { int k = c == &M.sub; tr[k][tri[k]++ & 63] = pc; }
static void dump_trace(void) {
    for (int k = 0; k < 2; k++) { fprintf(stderr, "%s trace:", k ? "sub" : "main");
        for (int i = 0; i < 64; i++) fprintf(stderr, " %06x", tr[k][(tri[k] + i) & 63]); fprintf(stderr, "\n"); }
}
#else
static void dump_trace(void) {}
#endif
static uint8_t ipbin[0xe00], spbin[0x7000];

int scd_boot_images(void)
{
    memcpy(M.ram, ipbin, sizeof ipbin);
    memcpy(M.prg + 0x6000, spbin, sizeof spbin);
    return 0;
}

int cd_read_sector(uint32_t lba, uint8_t *dst)
{
    if (fseek(iso, (long)lba * 2048, SEEK_SET) || fread(dst, 1, 2048, iso) != 2048) {
        memset(dst, 0, 2048);
        return 0;
    }
    return 1;
}

static FILE *wav;
void pcm_audio_out(int16_t l, int16_t r) { if (wav) { int16_t s[2] = { l, r }; fwrite(s, 2, 2, wav); } }
static int cur_track = -1;
static uint32_t play_frame;
int cdda_pos_ms(int *track) { if (cur_track < 0) return -1; *track = cur_track; return (int)((M.frame - play_frame) * 1000u / 60u); }
void cdda_play(int track, int loop) { if (track != cur_track) play_frame = M.frame; if (track != cur_track) fprintf(stderr, "[f%u] CDDA play track %d%s\n", M.frame, track, loop ? " (loop)" : ""); cur_track = track; }
void cdda_stop(void) { if (cur_track >= 0) fprintf(stderr, "[f%u] CDDA stop\n", M.frame); cur_track = -1; }
void cdda_pause(int on) { (void)on; }
void cdda_fader(int vol) { (void)vol; }
int  cdda_busy(void) { return cur_track >= 0; }

static void dump(const char *fn)
{
    FILE *f = fopen(fn, "wb");
    fprintf(f, "P6 320 224 255\n");
    for (int y = 0; y < 224; y++)
        for (int x = 0; x < 320; x++) {
            uint16_t p = M.vdp.fb[y][x];
            uint8_t rgb[3] = { (uint8_t)((p >> 11) * 255 / 31), (uint8_t)(((p >> 5) & 63) * 255 / 63), (uint8_t)((p & 31) * 255 / 31) };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

/* pad script: "start@100-110,a@300-305" */
static uint16_t script_pad(const char *s, unsigned frame)
{
    uint16_t b = 0;
    char name[16]; unsigned a0, a1; int n;
    while (s && sscanf(s, "%15[a-z]@%u-%u%n", name, &a0, &a1, &n) == 3) {
        if (frame >= a0 && frame <= a1) {
            static const char *names[] = { "up", "down", "left", "right", "b", "c", "a", "start" };
            for (int i = 0; i < 8; i++) if (!strcmp(name, names[i])) b |= 1 << i;
        }
        s += n; if (*s == ',') s++;
    }
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: %s track1.iso frames dump_every [padscript]\n", argv[0]); return 1; }
    iso = fopen(argv[1], "rb");
    if (!iso) { perror(argv[1]); return 1; }
    fseek(iso, 0x200, SEEK_SET); fread(ipbin, 1, sizeof ipbin, iso);
    fseek(iso, 0x1000, SEEK_SET); fread(spbin, 1, sizeof spbin, iso);
    wav = fopen("pcm.raw", "wb");
    scd_init(".");
    if (getenv("KEIO_LANG")) port_lang = atoi(getenv("KEIO_LANG"));
    int frames = atoi(argv[2]), every = atoi(argv[3]);
    const char *script = argc > 4 ? argv[4] : "";
    const CodeBlock *lm = NULL, *ls = NULL;
    for (int i = 0; i < frames && !M.quit; i++) {
        M.pad[0] = script_pad(script, M.frame);
        scd_run_frame();
        /* KEIO_PCLOG=<frame>: print both CPUs' PCs for 600 frames from there (rough profiling) */
        if (getenv("KEIO_PCLOG") && M.frame >= (unsigned)atoi(getenv("KEIO_PCLOG")) && M.frame < (unsigned)atoi(getenv("KEIO_PCLOG")) + 600)
            fprintf(stderr, "pc %u sub %06x main %06x\n", M.frame, M.sub.pc, M.main.pc);
        if (port_exit_req) { printf("port: exit requested at frame %u\n", M.frame); M.quit = 1; }
        {   /* KEIO_DUMP=f1,f2,...: dump main RAM at those frames */
            const char *d = getenv("KEIO_DUMP");
            char key[16]; sprintf(key, "%u", M.frame);
            if (d) { const char *q = d; while ((q = strstr(q, key))) { if ((q == d || q[-1] == ',') && (q[strlen(key)] == 0 || q[strlen(key)] == ',')) {
                char fn[64]; sprintf(fn, "ram_%u.bin", M.frame); FILE *f = fopen(fn, "wb"); fwrite(M.ram, 1, 0x10000, f); fclose(f);
                sprintf(fn, "vram_%u.bin", M.frame); f = fopen(fn, "wb"); fwrite(M.vdp.vram, 1, 0x10000, f); fwrite(M.vdp.reg, 1, 32, f); fwrite(M.vdp.cram, 2, 64, f); fclose(f); break; } q++; } }
        }
        if (every && M.frame % every == 0) { char fn[64]; sprintf(fn, "frames/f%05u.ppm", M.frame); dump(fn); }
        (void)lm; (void)ls;
    }
    dump_trace(); { void dbg_state(void); dbg_state(); void dbg_blocks(void); dbg_blocks(); void pcm_debug(void); pcm_debug(); }
    fprintf(stderr, "stopped at frame %u  main pc %06x  sub pc %06x\n", M.frame, M.main.pc, M.sub.pc);
    return 0;
}
void dbg_state(void)
{
    int nz = 0, cz = 0;
    for (int i = 0; i < 0x10000; i++) nz += M.vdp.vram[i] != 0;
    for (int i = 0; i < 64; i++) cz += M.vdp.cram[i] != 0;
    fprintf(stderr, "VDP regs:"); for (int i = 0; i < 24; i++) fprintf(stderr, " %02x", M.vdp.reg[i]);
    fprintf(stderr, "\nVRAM blocks:"); for (int b = 0; b < 16; b++) { int n = 0; for (int i = 0; i < 0x1000; i++) n += M.vdp.vram[b * 0x1000 + i] != 0; fprintf(stderr, " %x:%d", b, n); }
    { int n = 0; for (int i = 0; i < 0x40000; i++) n += M.wram[i] != 0; fprintf(stderr, " wram nz %d", n); }
    fprintf(stderr, "\nCRAM:"); for (int i = 0; i < 64; i++) fprintf(stderr, " %03x", M.vdp.cram[i]);
    fprintf(stderr, "\nVRAM nonzero %d, CRAM nonzero %d, memmode %02x cmd", nz, cz, M.memmode);
    for (int i = 0; i < 16; i++) fprintf(stderr, " %02x", M.comm_cmd[i]);
    fprintf(stderr, " stat"); for (int i = 0; i < 16; i++) fprintf(stderr, " %02x", M.comm_stat[i]);
    fprintf(stderr, " mflag %02x sflag %02x main ipl %d s %d halted %d sub ipl %d halted %d mask %02x\n", M.main_flag, M.sub_flag, M.main.ipl, M.main.s, M.main.halted, M.sub.ipl, M.sub.halted, M.sub_int_mask);
}
void dbg_blocks(void)
{
    for (int i = 0; i < n_main_blocks; i++) {
        const CodeBlock *b = &main_blocks[i];
        if (!memcmp(M.ram + (b->base - 0xff0000) + b->sig_off, b->sig, 32)) fprintf(stderr, "main RAM holds %s\n", b->name);
    }
    for (int i = 0; i < n_sub_blocks; i++) {
        const CodeBlock *b = &sub_blocks[i];
        if (!memcmp(M.prg + b->base + b->sig_off, b->sig, 32)) fprintf(stderr, "PRG-RAM holds %s\n", b->name);
    }
}
