/* Keio Flying Squadron native runtime: Mega Drive + Mega-CD hardware layer used by the recompiled code. */
#ifndef SCD_H
#define SCD_H
#include <stdint.h>
#include "m68k_rt.h"

#define RT_FAULT     0xfffffffeu
#define RT_TRAP_BASE 0xffffff00u

typedef uint32_t (*block_fn)(M68K *c, uint32_t pc);

typedef struct {
    const char *name;
    uint32_t base, size;     /* where the block lives in CPU address space */
    uint32_t sig_off;        /* offset of a 32-byte code window unique to this block */
    const uint8_t *sig;      /* first 32 bytes of the block, used to recognise which overlay is loaded */
    block_fn fn;
} CodeBlock;

/* VDP */
typedef struct {
    uint8_t  vram[0x10000];
    uint16_t cram[64];
    uint16_t vsram[40];
    uint8_t  reg[32];
    uint16_t addr;
    uint8_t  code;
    int      pending;        /* first half of a control word written */
    uint8_t  dma_fill;       /* VRAM fill armed */
    int      line;           /* current scanline */
    int      vint_pending, hint_pending, hcounter;
    uint16_t fb[224][320];   /* RGB565 output */
    int      width;
} VDP;

typedef struct Machine {
    M68K main, sub;
    uint8_t ram[0x10000];          /* main work RAM $FF0000 */
    uint8_t prg[0x80000];          /* sub PRG-RAM */
    uint8_t wram[0x40000];         /* Word RAM */
    uint8_t pcm_ram[0x10000];
    uint8_t ga[0x80];              /* gate array registers as seen by the sub CPU ($FF8000) */
    uint8_t comm_cmd[16], comm_stat[16];
    uint8_t main_flag, sub_flag;
    uint8_t memmode;               /* RET/DMNA/MODE as visible to both sides */
    int     main_has_wram;
    uint8_t sub_int_mask;
    uint8_t ifl2;                  /* main -> sub level 2 interrupt request */
    uint16_t timer, timer_count;
    VDP vdp;
    uint16_t pad[2];               /* active-high: U D L R B C A Start in bits 0..7 */
    uint8_t  io_th[2], io_ctrl[2];
    uint32_t frame;
    /* program overlays */
    const CodeBlock *main_cur, *sub_cur;
    /* files */
    const char *data_dir;
    int  quit;
    int  no_render;                /* set by the host to skip drawing a frame (frame skip) */
    /* CD audio */
    int  cdda_track, cdda_playing, cdda_loop;
} Machine;

extern Machine *g_machine;
#define M (*g_machine)

void scd_init(const char *data_dir);
void scd_run_frame(void);
int  scd_load_file(int index, uint8_t *dst, uint32_t max);
uint32_t scd_file_size(int index);

/* VDP */
void vdp_reset(VDP *v);
void vdp_ctrl_write(VDP *v, uint16_t w);
void vdp_data_write(VDP *v, uint16_t w);
uint16_t vdp_data_read(VDP *v);
uint16_t vdp_status(VDP *v);
void vdp_render_line(VDP *v, int line);
uint16_t vdp_hv(VDP *v);

/* HLE */
int hle_main_bios(M68K *c, uint32_t pc);      /* returns 1 if pc was handled */
int hle_sub_bios(M68K *c, uint32_t pc);
void hle_log(const char *fmt, ...);            /* provided by the platform layer */
void hle_missing(const char *block, uint32_t pc);   /* records a code address found only at run time */

/* registries provided by generated code */
extern const CodeBlock main_blocks[], sub_blocks[];
extern const int n_main_blocks, n_sub_blocks;
#endif
