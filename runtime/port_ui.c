/* Port additions built into the game's own menus (shared by the Zeebo build and the test host).
 *
 *  - Title menu: a third item, 終了 / EXIT, below OPTIONS.  The game only knows START GAME (cursor
 *    state 0) and OPTIONS (state 4); the port keeps an extra "EXIT selected" state on top of
 *    state 4 and draws the item in the plane next to the game's own two items.
 *  - Options screen: the text is re-drawn by the port in the game's own font so it can be shown in
 *    English, Spanish or Portuguese; button letters A/B/C become the Zeebo buttons 1/2/3; a
 *    LANGUAGE row is added between VISUALS and EXIT.
 *  - First boot: a language picker shown before the game starts.
 *
 * Hooks are called from the recompiled TITLE program (see HOOKS in recomp/recomp68k.py) and from
 * the VDP sprite renderer. */
#include <string.h>
#include "scd.h"
#include "port_gfx.h"
#include "port_ui.h"
#include "port_subs.h"

static int fmv_on;                 /* opening movie playing */
static uint32_t fmv_frame;
static int movie_chunk_ready;      /* movie: a complete chunk waits for the sub CPU */

int port_lang = LANG_EN;
int port_exit_req;
int port_picker_active;
static int picker_sel;
static void (*lang_saver)(int);

void port_set_lang_saver(void (*fn)(int)) { lang_saver = fn; }
static void lang_set(int l)
{
    port_lang = (l + LANG_COUNT) % LANG_COUNT;
    if (lang_saver) lang_saver(port_lang);
}

/* ------------------------------------------------------------------ text tables */
enum {
    T_HITAREA, T_BUTTONS, T_SPEEDACT, T_FIRE, T_KAMI, T_SPEED, T_SLOW, T_FAST, T_LIVES, T_DIFF,
    T_EASY, T_MEDIUM, T_HARD, T_VISUALS, T_ON, T_OFF, T_LANGUAGE, T_EXIT,
    T_T_START, T_T_OPTIONS, T_T_EXIT, T_PAUSE, T_RESUME, T_TOTITLE, T_QUIT, T_COUNT
};
static const char *const txt[T_COUNT][LANG_COUNT] = {
    { "HIT AREA",        "COLISIÓN",        "COLISÃO" },
    { "BOTTONS",         "BOTONES",         "BOTÕES" },          /* (sic) as on the original screen */
    { "CHANGE SPEED",    "VELOCIDAD",       "VELOCIDADE" },
    { "FIRE",            "DISPARO",         "TIRO" },
    { "KAMIKAZE ATTACK", "ATAQUE KAMIKAZE", "ATAQUE KAMIKAZE" },
    { "SPEED",           "VELOCIDAD",       "VELOCIDADE" },
    { "SLOW",            "LENTO",           "LENTO" },
    { "FAST",            "RÁPIDO",          "RÁPIDO" },
    { "LIVES",           "VIDAS",           "VIDAS" },
    { "DIFFICULTY",      "DIFICULTAD",      "DIFICULDADE" },
    { "EASY",            "FÁCIL",           "FÁCIL" },
    { "MEDIUM",          "NORMAL",          "MÉDIO" },
    { "HARD",            "DIFÍCIL",         "DIFÍCIL" },
    { "VISUALS",         "VISUALES",        "VISUAIS" },
    { "ON",              "SÍ",              "SIM" },
    { "OFF",             "NO",              "NÃO" },
    { "LANGUAGE",        "IDIOMA",          "IDIOMA" },
    { "EXIT",            "SALIR",           "SAIR" },
    { "START GAME",      "INICIAR JUEGO",   "INICIAR JOGO" },
    { "OPTIONS",         "OPCIONES",        "OPÇÕES" },
    { "EXIT",            "SALIR",           "SAIR" },
    { "PAUSE",           "PAUSA",           "PAUSA" },
    { "RESUME",          "CONTINUAR",       "CONTINUAR" },
    { "RETURN TO TITLE", "VOLVER AL TÍTULO", "VOLTAR AO TÍTULO" },
    { "EXIT GAME",       "SALIR DEL JUEGO", "SAIR DO JOGO" },
};
static const char *const lang_name[LANG_COUNT] = { "ENGLISH", "ESPAÑOL", "PORTUGUÊS" };
#define T(i) txt[i][port_lang]

/* next code point of a UTF-8 string */
static uint16_t utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint16_t c = *p++;
    if (c >= 0xc0 && c < 0xe0) c = (uint16_t)((c & 0x1f) << 6 | (*p++ & 0x3f));
    else if (c >= 0xe0) { c = (uint16_t)((c & 0x0f) << 12 | (p[0] & 0x3f) << 6 | (p[1] & 0x3f)); p += 2; }
    *s = (const char *)p;
    return c;
}

static const OptGlyph *opt_glyph(uint16_t ch)
{
    for (unsigned i = 0; i < sizeof opt_glyphs / sizeof opt_glyphs[0]; i++)
        if (opt_glyphs[i].ch == ch) return &opt_glyphs[i];
    return 0;
}
static const SmallGlyph *small_glyph(uint16_t ch)
{
    for (unsigned i = 0; i < sizeof small_glyphs / sizeof small_glyphs[0]; i++)
        if (small_glyphs[i].ch == ch) return &small_glyphs[i];
    return 0;
}

static int opt_width(const char *s)
{
    int w = 0;
    while (*s) {
        uint16_t c = utf8(&s);
        const OptGlyph *g = c == ' ' ? 0 : opt_glyph(c);
        w += g ? g->w + 1 : 4;
    }
    return w ? w - 1 : 0;
}

/* ------------------------------------------------------------------ RAM helpers (main CPU work RAM) */
static uint16_t rd16(uint32_t a) { a &= 0xffff; return (uint16_t)(M.ram[a] << 8 | M.ram[a + 1]); }
static void wr16(uint32_t a, uint16_t v) { a &= 0xffff; M.ram[a] = (uint8_t)(v >> 8); M.ram[a + 1] = (uint8_t)v; }

#define PAD_EDGE   0xfe21u      /* buttons pressed this frame (Boot ROM pad handler) */
#define TITLE_CUR  0x3917u      /* title cursor object frame: 0 = START GAME, 4 = OPTIONS */
#define OPT_ITEM   0x4014u      /* options: current item 0..7 */
#define OPT_FRAME(i) (0x3d95u + (i) * 0x40u)   /* options item i: value */
#define ATTRACT    0x1276u      /* nonzero when the title timed out to the demo */

static uint32_t title_seen = 0x80000000u, opt_seen = 0x80000000u;
static int exit_sel, lang_sel, opt_prev, cfg_done, opt_fading;
static int pause_on, pause_sel;
static uint32_t pause_input_frame = 0xffffffffu;

static int title_active(void) { return M.frame - title_seen <= 2; }
static int opt_active(void) { return opt_fading || M.frame - opt_seen <= 2; }

/* ------------------------------------------------------------------ title menu (plane A) */
#define NT_A      0xc000u
#define PLANE_W   64
#define KANJI_T   0x500     /* 32 tiles for 終了 */
#define SMALL_T   0x520     /* caption tiles: 3 strings x 2 shades x up to 14 tiles */
#define CAP_TILES 14

static void nt(int row, int col, uint16_t v)
{
    uint32_t a = NT_A + (uint32_t)(row * PLANE_W + col) * 2;
    M.vdp.vram[a] = (uint8_t)(v >> 8);
    M.vdp.vram[a + 1] = (uint8_t)v;
}
static uint16_t nt_get(int row, int col)
{
    uint32_t a = NT_A + (uint32_t)(row * PLANE_W + col) * 2;
    return (uint16_t)(M.vdp.vram[a] << 8 | M.vdp.vram[a + 1]);
}

/* rasterise a caption in the title's small font into tiles (colour index ci) */
static int caption_tiles(int tile0, const char *s, int ci)
{
    uint8_t px[8][CAP_TILES * 8];
    memset(px, 0, sizeof px);
    int x = 1;
    while (*s) {
        uint16_t c = utf8(&s);
        if (c == ' ') { x += 5; continue; }
        const SmallGlyph *g = small_glyph(c);
        if (!g) continue;
        for (int y = 0; y < 8; y++)
            for (int i = 0; i < g->w; i++)
                if ((g->rows[y] >> i & 1) && x + i < CAP_TILES * 8) px[y][x + i] = (uint8_t)ci;
        x += g->w + 1;
    }
    int n = (x + 7) / 8;
    if (n > CAP_TILES) n = CAP_TILES;
    for (int t = 0; t < n; t++)
        for (int y = 0; y < 8; y++)
            for (int i = 0; i < 4; i++)
                M.vdp.vram[(tile0 + t) * 32 + y * 4 + i] = (uint8_t)(px[y][t * 8 + i * 2] << 4 | px[y][t * 8 + i * 2 + 1]);
    return n;
}

static void caption(int row, int col, int tile0, int n, int pal)
{
    for (int i = 0; i < CAP_TILES; i++) nt(row, col + i, i < n ? (uint16_t)(pal << 13 | (tile0 + i)) : 0);
}

static void title_patch(void)
{
    /* 終了: same tiles bright (palette 1) or dim (palette 2), like the game's 設定 */
    memcpy(&M.vdp.vram[KANJI_T * 32], kanji_exit_tiles, sizeof kanji_exit_tiles);
    int nb[3], nd[3];
    for (int k = 0; k < 3; k++) {
        const char *s = txt[T_T_START + k][port_lang];
        nb[k] = caption_tiles(SMALL_T + k * 2 * CAP_TILES, s, 0xf);
        nd[k] = caption_tiles(SMALL_T + (k * 2 + 1) * CAP_TILES, s, 0x3);
    }
#define CAP_B(k) (SMALL_T + (k) * 2 * CAP_TILES)
#define CAP_D(k) (SMALL_T + ((k) * 2 + 1) * CAP_TILES)
    for (int half = 0; half < 2; half++) {
        int c0 = 9 + half * 32;
        /* half 0 is shown with START GAME selected, half 1 with OPTIONS (or, for the port, EXIT) */
        int opt_bright = half == 1 && !exit_sel, exit_bright = half == 1 && exit_sel;
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 8; c++) {
                nt(21 + r, c0 + c, (uint16_t)((exit_bright ? 1 : 2) << 13 | (KANJI_T + r * 8 + c)));
                /* OPTIONS kanji: the game's tiles, palette by state */
                uint16_t e = nt_get(15 + r, c0 + c);
                if (half == 1 && (e & 0x7ff)) nt(15 + r, c0 + c, (uint16_t)((e & 0x9fff) | (opt_bright ? 1 : 2) << 13));
            }
        }
        if (port_lang == LANG_EN) {
            /* the game's own START GAME / OPTIONS captions; only the OPTIONS one changes for EXIT */
            if (half == 1)
                for (int i = 0; i < 7; i++) nt(19, c0 + i, (uint16_t)(0x6000 | ((opt_bright ? 0x160 : 0x1e0) + i)));
        } else {
            caption(13, c0, half == 0 ? CAP_B(0) : CAP_D(0), nb[0], half == 0 ? 0 : 3);
            caption(19, c0, opt_bright ? CAP_B(1) : CAP_D(1), nb[1], 3);
        }
        caption(25, c0, exit_bright ? CAP_B(2) : CAP_D(2), exit_bright ? nb[2] : nd[2], exit_bright ? 0 : 3);
    }
}

/* ------------------------------------------------------------------ options screen (sprites) */
enum { ST_LABEL, ST_VALUE, ST_WORD, ST_ONE };
typedef struct { int16_t x, y; uint8_t pal, style, ci, hi; const char *s; char buf[4]; } Run;
static Run runs[64];
static int nruns;
static uint32_t runs_frame = 0xffffffffu;

static void add(int x, int y, int pal, int style, const char *s)
{
    if (nruns >= (int)(sizeof runs / sizeof runs[0])) return;
    Run *r = &runs[nruns++];
    r->x = (int16_t)x; r->y = (int16_t)y; r->pal = (uint8_t)pal; r->style = (uint8_t)style; r->ci = 0; r->hi = 0; r->s = s;
}
static void add_label(int x, int y, int pal, const char *s)
{
    add(x, y, pal, ST_LABEL, "[");
    add(x + 4, y, pal, ST_LABEL, s);
    add(x + 4 + opt_width(s) + 2, y, pal, ST_LABEL, "]");
}
static void add_char(int x, int y, int pal, int ci, char ch)
{
    add(x, y, pal, ST_ONE, 0);
    Run *r = &runs[nruns - 1];
    r->buf[0] = ch; r->buf[1] = 0; r->s = r->buf; r->ci = (uint8_t)ci;
}
static void add_digit(int x, int y, int pal, int d)
{
    add(x, y, pal, ST_VALUE, 0);
    Run *r = &runs[nruns - 1];
    r->buf[0] = (char)('0' + d); r->buf[1] = 0; r->s = r->buf;
}

static void build_runs(void)
{
    nruns = 0;
    int item = lang_sel ? -1 : rd16(OPT_ITEM);
#define PAL(cond) ((cond) ? 0 : 1)
    add_label(16, 16, PAL(item == 0), T(T_HITAREA));
    add_label(112, 16, PAL(item == 1), T(T_BUTTONS));
    /* button rows: the Zeebo buttons 1/2/3 drive the Mega Drive A/B/C; table at $FF3CA8 gives the
       button bit for speed / fire / kamikaze of the chosen layout */
    int cfg = M.ram[OPT_FRAME(1)] % 6;
    uint32_t tb = 0x3ca8 + cfg * 8;
    static const uint16_t bit[3] = { 0x40, 0x10, 0x20 };      /* A, B, C */
    static const uint8_t ci[3] = { 0xc, 0x4, 0x5 };           /* the letters' own colours */
    for (int b = 0; b < 3; b++) {
        int y = 40 + b * 16, p = PAL(item == 1);
        const char *act = T(T_KAMI);
        if (rd16(tb) == bit[b]) act = T(T_SPEEDACT);
        else if (rd16(tb + 2) == bit[b]) act = T(T_FIRE);
        add_char(113, y, p, ci[b], (char)('1' + b));
        add_char(122, y, p, 0xb, '>');
        add(130, y, p, ST_VALUE, act);
    }
    add_label(16, 104, PAL(item == 2 || item == 3), T(T_SPEED));
    int w = opt_width(T(T_SLOW)), w2 = opt_width(T(T_FAST)) + (port_lang == LANG_EN ? 2 : 0);
    int ax = 112 + (w > w2 ? w : w2) + 8;
    if (ax < 154) ax = 154;
    add(112, 104, PAL(item == 2), ST_WORD, T(T_SLOW));
    add_char(ax, 104, PAL(item == 2), 0xb, '>');
    add_digit(ax + 14, 104, PAL(item == 2), M.ram[OPT_FRAME(2)] + 1);
    add(port_lang == LANG_EN ? 114 : 112, 120, PAL(item == 3), ST_WORD, T(T_FAST));
    add_char(ax, 120, PAL(item == 3), 0xb, '>');
    add_digit(ax + 14, 120, PAL(item == 3), M.ram[OPT_FRAME(3)] + 1);
    add_label(16, 136, PAL(item == 4), T(T_LIVES));
    add_digit(112, 136, PAL(item == 4), M.ram[OPT_FRAME(4)] + 1);
    add_label(16, 152, PAL(item == 5), T(T_DIFF));
    add(114, 152, PAL(item == 5), ST_VALUE, T(T_EASY + M.ram[OPT_FRAME(5)] % 3));
    add_label(16, 168, PAL(item == 6), T(T_VISUALS));
    add(114, 168, PAL(item == 6), ST_VALUE, T(M.ram[OPT_FRAME(6)] ? T_OFF : T_ON));
    add_label(16, 184, PAL(lang_sel), T(T_LANGUAGE));
    add(114, 184, PAL(lang_sel), ST_VALUE, lang_name[port_lang]);
    runs[nruns - 1].hi = 1;                     /* keep it readable in front of Rami's arm */
    add_label(16, 208, PAL(item == 7), T(T_EXIT));
}

static uint8_t style_index(int style, int ci, int row)
{
    static const uint8_t grp[3][3] = { { 1, 2, 3 }, { 0xa, 0xb, 0xc }, { 0xd, 0xe, 0xf } };
    if (style == ST_ONE) return (uint8_t)ci;
    int g = row < 6 ? 0 : row < 10 ? 1 : 2;
    return grp[style][g];
}

static void draw_runs(VDP *v, int line, uint8_t *lo, uint8_t *hi, uint8_t *drawn)
{
    if (runs_frame != M.frame) { build_runs(); runs_frame = M.frame; }
    for (int k = 0; k < nruns; k++) {
        Run *r = &runs[k];
        int row = line - r->y;
        if (row < 0 || row >= 16) continue;
        const char *s = r->s;
        int x = r->x;
        uint8_t base = (uint8_t)(0x40 | r->pal << 4);
        uint8_t *dst = r->hi ? hi : lo;
        while (*s) {
            uint16_t c = utf8(&s);
            if (c == '>') c = 0x25b8;
            if (c == ' ') { x += 4; continue; }
            const OptGlyph *g = opt_glyph(c);
            if (!g) continue;
            uint16_t m = g->rows[row];
            for (int i = 0; i < g->w; i++) {
                int px = x + i;
                if (!(m >> i & 1) || px < 0 || px >= v->width || (drawn[px] && !r->hi)) continue;
                uint8_t idx = g->fixed ? g->idx[row][i] : style_index(r->style, r->ci, row);
                dst[px] = (uint8_t)(base | idx);
                drawn[px] = 1;
            }
            x += g->w + 1;
        }
    }
}

/* ------------------------------------------------------------------ VDP hooks */
int port_sprite_filter(int tile, int *y)
{
    if (title_active() && exit_sel && tile < 0x80) *y += 48;        /* Rami's head cursor */
    if (opt_active() && tile >= 0x100 && tile < 0x200) return 0;     /* game text: re-drawn */
    return 1;
}

void port_sprite_extra(VDP *v, int line, uint8_t *lo, uint8_t *hi, uint8_t *drawn)
{
    if (opt_active()) draw_runs(v, line, lo, hi, drawn);
}

/* ------------------------------------------------------------------ hooks from the TITLE program */
int port_hook(M68K *c, uint32_t addr)
{
    (void)c;
    switch (addr) {
    case 0xbd4c:            /* movie: a sector was stored; $BE06 is its index in the 10-sector chunk */
        if ((M.prg[0xbe06] << 8 | M.prg[0xbe07]) == 8) movie_chunk_ready = 1;   /* chunk complete */
        break;
    case 0xb390:            /* movie: the sub CPU took the chunk */
        movie_chunk_ready = 0;
        break;
    case 0xff36b4:          /* title menu set-up */
        exit_sel = 0;
        if (!cfg_done) {
            /* default button layout 3 (A fire, B change speed, C kamikaze) so that Zeebo button 1
               fires; the player can still change it on the options screen */
            cfg_done = 1;
            wr16(0xf884, 3);
            wr16(0xf824, 0x10);
            wr16(0xf81a, 0x40); wr16(0xf816, 0x40); wr16(0xf818, 0x40);
        }
        break;
    case 0xff36e8:          /* title menu, every frame */
        if (!title_active()) exit_sel = 0;
        title_seen = M.frame;
        title_patch();
        break;
    case 0xff3788: {        /* title menu input */
        uint8_t e = M.ram[PAD_EDGE];
        if (!exit_sel) {
            if (M.ram[TITLE_CUR] == 4 && (e & 2)) { exit_sel = 1; M.ram[PAD_EDGE] = (uint8_t)(e & ~2); }
        } else if (e & 1) {
            exit_sel = 0; M.ram[PAD_EDGE] = (uint8_t)(e & ~1);
        } else if (e & 0xf0) {
            port_exit_req = 1; M.ram[PAD_EDGE] = (uint8_t)(e & 0x0f);
        } else {
            M.ram[PAD_EDGE] = (uint8_t)(e & ~2);
        }
        break;
    }
    case 0xff3852:          /* title menu left (selection or attract timeout) */
        exit_sel = 0;
        break;
    case 0xff3a80:          /* options screen, every frame */
        if (!opt_active()) lang_sel = 0;
        opt_seen = M.frame;
        opt_prev = rd16(OPT_ITEM);
        break;
    case 0xff3b9c:          /* options left: the screen fades out over several frames */
        opt_fading = 1;
        break;
    case 0xff3bbc:          /* options routine returns */
        opt_fading = 0;
        opt_seen = 0x80000000u;
        break;
    case 0xff6054:          /* stage: game paused (Start) */
        pause_on = 1; pause_sel = 0; pause_input_frame = M.frame;
        break;
    case 0xff606e:          /* stage: pause loop, waits for $FFCA54 (set by Start in VBlank) */
        if (pause_input_frame != M.frame) {
            uint8_t e = M.ram[PAD_EDGE];
            pause_input_frame = M.frame;
            if (e & 1) pause_sel = (pause_sel + 2) % 3;
            if (e & 2) pause_sel = (pause_sel + 1) % 3;
            if (e & 0x70) {
                if (pause_sel == 2) port_exit_req = 1;
                else {
                    if (pause_sel == 1) wr16(0xf8a0, 1);   /* the game's A+B+C+Start reset */
                    wr16(0xca54, 1);                      /* leave the pause loop */
                }
            }
        }
        break;
    case 0xff607a:          /* stage: pause over */
        pause_on = 0;
        break;
    case 0xff3b38: {        /* options: after the game moved the cursor */
        uint8_t e = M.ram[PAD_EDGE];
        int cur = rd16(OPT_ITEM);
        if (lang_sel) {
            if (e & 1) { lang_sel = 0; cur = 6; }
            else if (e & 2) { lang_sel = 0; cur = 7; }
            else {
                cur = 8;
                if (e & 4) lang_set(port_lang - 1);
                else if (e & (8 | 0x70)) lang_set(port_lang + 1);
            }
            M.ram[PAD_EDGE] = (uint8_t)(e & 0x0f);       /* A/B/C must not change an item */
        } else if ((opt_prev == 6 && cur == 7) || (opt_prev == 7 && cur == 6)) {
            lang_sel = 1; cur = 8;
        }
        wr16(OPT_ITEM, (uint16_t)cur);
        break;
    }
    }
    return 0;
}

/* ------------------------------------------------------------------ pause menu (drawn over the frame) */
static void text_rgb(int x, int y, const char *s, int sel, int scale);

/* ------------------------------------------------------------------ cutscene subtitles */

/* The movie's audio runs ~0.6% slower than the CD stream, and its sub CPU loop only takes a chunk
   while the chunk counter shows the last sector (one sector time).  Once the loop drifts late it
   keeps missing every other chunk (stuttering sound, half-rate picture).  Hold the next sector
   while a complete chunk has not been taken, so the stream follows the movie's own pace. */
int port_cdc_hold(void) { return fmv_on && movie_chunk_ready; }
void port_cdc_command(void) { movie_chunk_ready = 0; }   /* a new CD read: no chunk pending */
#define PROG_FMV 56     /* opening movie (DEMO2), narrated over PCM audio */

void port_program_start(int index)
{
    fmv_on = index == PROG_FMV;
    fmv_frame = M.frame;
    movie_chunk_ready = 0;
}
/* active picture: 320 or 256 wide, centred in the 320-wide frame buffer */
#define ACT_W  (M.vdp.width)
#define ACT_X0 ((320 - M.vdp.width) / 2)
static const SubGlyph *sub_glyph(uint16_t ch)
{
    for (unsigned i = 0; i < sizeof sub_glyphs / sizeof sub_glyphs[0]; i++)
        if (sub_glyphs[i].ch == ch) return &sub_glyphs[i];
    return 0;
}
static int sub_width(const char *s, const char *end)
{
    int w = 0;
    while (s < end && *s) { uint16_t c = utf8(&s); const SubGlyph *g = sub_glyph(c); if (g) w += g->adv; }
    return w;
}
static void sub_draw(int x, int y, const char *s, const char *end)
{
    int x0 = ACT_X0, w = x0 + ACT_W;
    for (int pass = 0; pass < 2; pass++) {          /* black outline, then white text */
        int cx = x;
        const char *p = s;
        uint16_t col = pass ? 0xffff : 0x0000;
        while (p < end && *p) {
            uint16_t c = utf8(&p);
            const SubGlyph *g = sub_glyph(c);
            if (!g) continue;
            for (int row = 0; row < SUB_H; row++)
                for (int i = 0; i < 16; i++) {
                    if (!(g->rows[row] >> i & 1)) continue;
                    for (int dy = pass ? 0 : -1; dy <= (pass ? 0 : 1); dy++)
                        for (int dx = pass ? 0 : -1; dx <= (pass ? 0 : 1); dx++) {
                            int px = cx + i + dx, py = y + row + dy;
                            if (px >= x0 && px < w && py >= 0 && py < 224) M.vdp.fb[py][px] = col;
                        }
                }
            cx += g->adv;
        }
    }
}
static void subtitles(void)
{
    int track, ms;
    if (fmv_on) { track = 100; ms = (int)((M.frame - fmv_frame) * 1000u / 60u); }
    else if ((ms = cdda_pos_ms(&track)) < 0) return;
    const char *t = 0;
    for (unsigned i = 0; i < sizeof sub_lines / sizeof sub_lines[0]; i++)
        if (sub_lines[i].track == track && ms >= sub_lines[i].start_ms && ms < sub_lines[i].end_ms) { t = sub_lines[i].txt[port_lang]; break; }
    if (!t) return;
    /* greedy word wrap into at most 3 lines */
    int maxw = ACT_W - 16;
    const char *ls[3], *le[3];
    int n = 0;
    const char *p = t;
    while (*p && n < 3) {
        const char *start = p, *brk = 0, *q = p;
        while (*q) {
            const char *nx = q;
            utf8(&nx);
            if (*q == ' ') brk = q;
            if (sub_width(start, nx) > maxw && brk) break;
            q = nx;
        }
        if (!*q) { ls[n] = start; le[n++] = q; p = q; break; }
        ls[n] = start; le[n++] = brk; p = brk + 1;
    }
    int y = 222 - n * (SUB_H + 1);
    for (int i = 0; i < n; i++, y += SUB_H + 1)
        sub_draw(ACT_X0 + (ACT_W - sub_width(ls[i], le[i])) / 2, y, ls[i], le[i]);
}

void port_frame_overlay(void)
{
    subtitles();
    if (!pause_on) return;
    int w = ACT_W, x0 = ACT_X0;
    /* darken the frozen picture */
    for (int y = 0; y < 224; y++)
        for (int x = x0; x < x0 + w; x++) M.vdp.fb[y][x] = (uint16_t)((M.vdp.fb[y][x] >> 1) & 0x7bef);
    const char *items[3] = { T(T_RESUME), T(T_TOTITLE), T(T_QUIT) };
    int bw = opt_width(T(T_PAUSE));
    for (int i = 0; i < 3; i++) if (opt_width(items[i]) > bw) bw = opt_width(items[i]);
    bw += 40;
    int bx = x0 + (w - bw) / 2, by = 56, bh = 112;
    uint16_t panel = (uint16_t)(1 << 11 | 2 << 5 | 8), edge = (uint16_t)(14 << 11 | 30 << 5 | 31);
    for (int y = by; y < by + bh; y++)
        for (int x = bx; x < bx + bw; x++)
            M.vdp.fb[y][x] = (y == by || y == by + bh - 1 || x == bx || x == bx + bw - 1) ? edge : panel;
    text_rgb(x0 + (w - opt_width(T(T_PAUSE))) / 2, by + 10, T(T_PAUSE), 2, 1);
    for (int i = 0; i < 3; i++) {
        int y = by + 40 + i * 22;
        text_rgb(bx + 24, y, items[i], i == pause_sel, 1);
        if (i == pause_sel) text_rgb(bx + 10, y, ">", 1, 1);
    }
}

/* ------------------------------------------------------------------ first-boot language picker */
static uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

static void text_rgb(int x, int y, const char *s, int sel, int scale)
{
    static const uint8_t c_head[3][3] = { { 0xff, 0xff, 0xff }, { 0xdd, 0xdd, 0xff }, { 0xbb, 0xbb, 0xee } };
    static const uint8_t c_norm[3][3] = { { 0x99, 0x99, 0xff }, { 0x77, 0x77, 0xee }, { 0x55, 0x55, 0xcc } };
    static const uint8_t c_sel[3][3] = { { 0xff, 0x55, 0x55 }, { 0xff, 0x99, 0x55 }, { 0xff, 0xdd, 0x55 } };
    while (*s) {
        uint16_t c = utf8(&s);
        if (c == '>') c = 0x25b8;
        if (c == ' ') { x += 4 * scale; continue; }
        const OptGlyph *g = opt_glyph(c);
        if (!g) continue;
        for (int row = 0; row < 16; row++)
            for (int i = 0; i < g->w; i++) {
                if (!(g->rows[row] >> i & 1)) continue;
                int grp = row < 6 ? 0 : row < 10 ? 1 : 2;
                const uint8_t *k = sel == 2 ? c_head[grp] : sel ? c_sel[grp] : c_norm[grp];
                if (g->fixed) k = c_norm[0];
                uint16_t col = rgb(k[0], k[1], k[2]);
                /* scale 2 horizontally on the 320-wide picker keeps the font's proportions on 4:3 */
                for (int dx = 0; dx < scale; dx++) {
                    int px = x + i * scale + dx, py = y + row;
                    if (px >= 0 && px < 320 && py >= 0 && py < 224) M.vdp.fb[py][px] = col;
                }
            }
        x += (g->w + 1) * scale;
    }
}
static int pick_width(const char *s) { return opt_width(s) * 2; }
static void pick_text(int x, int y, const char *s, int sel) { text_rgb(x, y, s, sel, 2); }

void port_picker_start(int initial)
{
    port_picker_active = 1;
    picker_sel = initial;
}

/* one frame of the picker; pad uses Mega Drive bits (up 1, down 2, B 0x10, C 0x20, A 0x40, start 0x80),
   edges only.  Draws into the frame buffer at full 320 width. */
void port_picker_frame(uint8_t edge)
{
    if (edge & 1) picker_sel = (picker_sel + LANG_COUNT - 1) % LANG_COUNT;
    if (edge & 2) picker_sel = (picker_sel + 1) % LANG_COUNT;
    if (edge & 0xf0) { lang_set(picker_sel); port_picker_active = 0; }
    uint16_t bg = rgb(0x08, 0x08, 0x28);
    for (int y = 0; y < 224; y++) for (int x = 0; x < 320; x++) M.vdp.fb[y][x] = bg;
    M.vdp.width = 320;
    const char *head = "LANGUAGE / IDIOMA";
    pick_text((320 - pick_width(head)) / 2, 40, head, 0);
    for (int i = 0; i < LANG_COUNT; i++) {
        int y = 96 + i * 28;
        pick_text((320 - pick_width(lang_name[i])) / 2, y, lang_name[i], i == picker_sel);
        if (i == picker_sel) pick_text((320 - pick_width(lang_name[i])) / 2 - 24, y, ">", 1);
    }
    static const char *const ok[LANG_COUNT] = { "1 > OK", "1 > ACEPTAR", "1 > OK" };
    pick_text((320 - pick_width(ok[picker_sel])) / 2, 190, ok[picker_sel], 0);
}
