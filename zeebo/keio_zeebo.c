/* Keio Flying Squadron - Zeebo (BREW 4) platform layer.
 *
 * Runs the recompiled Mega Drive / Mega-CD program (runtime/ + gen/) inside a BREW applet:
 *   video  : VDP frame (RGB565) uploaded to an OpenGL ES texture and stretched to the TV
 *   input  : Zeebo controller through IHID, mapped to the Mega Drive pad
 *   audio  : PCM chip (+ CD audio) mixed into a raw PCM stream fed to IMedia through an ISource
 *   disc   : sectors served from keio.dat (only the disc files the game uses)
 */
#include "AEEModGen.h"
#include "AEEAppGen.h"
#include "AEEShell.h"
#include "AEEStdLib.h"
#include "AEEFile.h"
#include "AEEMedia.h"
#include "AEEMediaFormats.h"
#include "AEEISource.h"
#include "EGL_1x.h"
#include "GLES_1x.h"
#include "gles/egl.h"
#include "gles/gl.h"
#include "AEEIHID.h"
#include "AEEHID.bid"
#include "AEEIHIDDevice.h"
#include "AEEHIDButtons.h"
#include "AEEHIDDevice_Joystick.h"
#include "scd.h"
#include "keio_port.h"
#include "port_ui.h"

#define DATA_FILE   "keio.dat"
#define AUDIO_RATE  44100
#define RING_FRAMES 8192                 /* stereo frames in the audio ring (~186 ms) */

typedef struct {
    AEEApplet  a;
    IFileMgr  *fm;
    IFile     *dat;
    uint32     ndir;
    uint32    *dir;                      /* triples: lba, sectors, file offset */
    /* video */
    EGLDisplay dpy; EGLSurface surf; EGLContext ctx;
    GLuint     tex;
    uint16    *tex_buf;
    int        scr_w, scr_h;
    /* input */
    IHID      *hid;
    IHIDDevice *pad;
    uint16     zbuttons;                 /* ZB_* bits from HID button events */
    uint16     zall;                     /* HID + keys + analog stick */
    uint16     picker_prev;
    /* audio */
    IMedia    *media;
    struct { const AEEVTBL(ISource) *pvt; } src;   /* our own ISource object (vtable below) */
    AEEVTBL(ISource) src_vt;
    /* timing */
    uint32     t0, frames;
    AEECallback cb;
    int        running;
} KeioApp;

static KeioApp *g_app;
Machine *g_machine;

/* ------------------------------------------------------------------ logging hooks used by the runtime */
void hle_log(const char *fmt, ...) { (void)fmt; }
void hle_missing(const char *block, uint32_t pc) { DBGPRINTF("keio: missing code %s %06x", block, (int)pc); }

/* ------------------------------------------------------------------ disc data */
static boolean dat_open(KeioApp *p)
{
    char hdr[12];
    p->dat = IFILEMGR_OpenFile(p->fm, DATA_FILE, _OFM_READ);
    if (!p->dat) return FALSE;
    if (IFILE_Read(p->dat, hdr, 12) != 12 || MEMCMP(hdr, "KEIODAT1", 8)) return FALSE;
    p->ndir = (uint32)(hdr[8] & 0xff) | (hdr[9] & 0xff) << 8 | (hdr[10] & 0xff) << 16 | (uint32)(hdr[11] & 0xff) << 24;
    p->dir = (uint32 *)MALLOC(p->ndir * 12);
    if (!p->dir) return FALSE;
    return IFILE_Read(p->dat, p->dir, p->ndir * 12) == (int32)(p->ndir * 12);
}

int cd_read_sector(uint32_t lba, uint8_t *dst)
{
    KeioApp *p = g_app;
    uint32 lo = 0, hi = p->ndir;
    while (lo < hi) {                           /* entries are sorted by LBA */
        uint32 mid = (lo + hi) / 2, *e = &p->dir[mid * 3];
        if (lba < e[0]) hi = mid;
        else if (lba >= e[0] + e[1]) lo = mid + 1;
        else {
            IFILE_Seek(p->dat, _SEEK_START, (int32)(e[2] + (lba - e[0]) * 2048));
            return IFILE_Read(p->dat, dst, 2048) == 2048;
        }
    }
    MEMSET(dst, 0, 2048);
    return 0;
}

/* the IP (main boot program) and SP (sub boot program) are stored as pseudo-sectors at LBA 0 */
int scd_boot_images(void)
{
    uint8_t sec[2048];
    int i;
    for (i = 0; i < 2; i++) {                   /* LBA 0-1 hold disc offsets $0000-$0FFF */
        cd_read_sector((uint32_t)i, sec);
        if (i == 0) MEMCPY(M.ram, sec + 0x200, 0x600);
        else MEMCPY(M.ram + 0x600, sec, 0x800);
    }
    for (i = 0; i < 4; i++) {                   /* SP: disc $1000-$2FFF */
        cd_read_sector((uint32_t)(2 + i), sec);
        MEMCPY(M.prg + 0x6000 + i * 2048, sec, 2048);
    }
    return 0;
}

/* ------------------------------------------------------------------ audio */
static int16 ring[RING_FRAMES * 2];
static volatile uint32 ring_w, ring_r;          /* in frames */
static int32 rs_acc;                            /* 32552 Hz -> 44100 Hz resampler phase */
static int16 rs_prev_l, rs_prev_r;

static void ring_put(int16 l, int16 r)
{
    if (ring_w - ring_r >= RING_FRAMES) return;     /* full: drop (emulation running ahead) */
    ring[(ring_w % RING_FRAMES) * 2] = l;
    ring[(ring_w % RING_FRAMES) * 2 + 1] = r;
    ring_w++;
}

/* PCM chip output arrives at 32552 Hz; mix in CD audio and resample to 44100 Hz */
void pcm_audio_out(int16_t l, int16_t r)
{
    rs_acc += AUDIO_RATE;
    while (rs_acc >= 32552) {
        int32 t = (rs_acc - 32552) * 256 / AUDIO_RATE;    /* position between previous and current sample */
        int32 L = rs_prev_l + ((l - rs_prev_l) * (256 - t) >> 8);
        int32 R = rs_prev_r + ((r - rs_prev_r) * (256 - t) >> 8);
        int16 cl, cr;
        cdda_next_frame(&cl, &cr);
        L += cl; R += cr;
        if (L > 32767) L = 32767; if (L < -32768) L = -32768;
        if (R > 32767) R = 32767; if (R < -32768) R = -32768;
        ring_put((int16)L, (int16)R);
        rs_acc -= 32552;
    }
    rs_prev_l = l; rs_prev_r = r;
}

static uint32 src_AddRef(ISource *po) { (void)po; return 1; }
static uint32 src_Release(ISource *po) { (void)po; return 1; }
static int src_QI(ISource *po, AEEIID id, void **pp)
{
    if (id == AEEIID_ISource || id == AEECLSID_QUERYINTERFACE) { *pp = po; return SUCCESS; }
    *pp = NULL;
    return ECLASSNOTSUPPORT;
}
static int32 src_Read(ISource *po, char *buf, int32 len)
{
    int16 *o = (int16 *)buf;
    int32 n = len / 4, i;
    (void)po;
    for (i = 0; i < n; i++) {
        if (ring_r != ring_w) {
            o[2 * i] = ring[(ring_r % RING_FRAMES) * 2];
            o[2 * i + 1] = ring[(ring_r % RING_FRAMES) * 2 + 1];
            ring_r++;
        } else {
            o[2 * i] = o[2 * i + 1] = 0;          /* underrun: silence rather than stalling the player */
        }
    }
    return n * 4;
}
static void src_Readable(ISource *po, AEECallback *pcb) { (void)po; ISHELL_Resume(g_app->a.m_pIShell, pcb); }

static void audio_init(KeioApp *p)
{
    AEEMediaWaveSpec ws;
    AEEMediaDataEx md;
    p->src_vt.AddRef = src_AddRef;
    p->src_vt.Release = src_Release;
    p->src_vt.QueryInterface = src_QI;
    p->src_vt.Read = src_Read;
    p->src_vt.Readable = src_Readable;
    p->src.pvt = &p->src_vt;
    if (ISHELL_CreateInstance(p->a.m_pIShell, AEECLSID_MEDIAPCM, (void **)&p->media) != SUCCESS) return;
    MEMSET(&ws, 0, sizeof ws);
    ws.wSize = sizeof ws;
    ws.clsMedia = AEECLSID_MEDIAPCM;
    ws.wChannels = 2;
    ws.dwSamplesPerSec = AUDIO_RATE;
    ws.wBitsPerSample = 16;
    ws.bUnsigned = FALSE;
    ws.dwBytesPerSec = AUDIO_RATE * 4;
    ws.wBlockSize = 4;
    MEMSET(&md, 0, sizeof md);
    md.clsData = MMD_ISOURCE;
    md.pData = (ISource *)&p->src;
    md.dwStructSize = sizeof md;
    md.bRaw = TRUE;
    md.pSpec = &ws;
    md.dwSpecSize = sizeof ws;
    md.dwBufferSize = 8192;
    if (IMEDIA_SetMediaDataEx(p->media, &md, 1) == SUCCESS) IMEDIA_Play(p->media);
}

/* ------------------------------------------------------------------ input */
static void hid_open_pad(KeioApp *p, int handle);
static void hid_init(KeioApp *p)
{
    int handles[4], n = 0;
    if (ISHELL_CreateInstance(p->a.m_pIShell, AEECLSID_HID, (void **)&p->hid) != SUCCESS) return;
    if (IHID_GetConnectedDevices(p->hid, AEEUID_HID_Joystick_Device, handles, 4, &n) == SUCCESS && n > 0)
        hid_open_pad(p, handles[0]);
}

/* Zeebo controller -> our button bits (ZB_*).  The HID helper library in the SDK rejects some UIDs
   (and stops at the first one it cannot map), so the raw UIDs are translated here; the BREW key
   events are accepted too, because some setups (e.g. emulators) deliver the pad as keys. */
enum { ZB_UP, ZB_DOWN, ZB_LEFT, ZB_RIGHT, ZB_1, ZB_2, ZB_3, ZB_4, ZB_ZL, ZB_ZR, ZB_HOME };

static int uid_to_zb(int uid)
{
    switch (uid) {
    case AEEUID_HIDJoystick_DPad_Up:    return ZB_UP;
    case AEEUID_HIDJoystick_DPad_Down:  return ZB_DOWN;
    case AEEUID_HIDJoystick_DPad_Left:  return ZB_LEFT;
    case AEEUID_HIDJoystick_DPad_Right: return ZB_RIGHT;
    case AEEUID_HIDJoystick_Button_2:   return ZB_1;      /* Zeebo button 1 */
    case AEEUID_HIDJoystick_Button_3:   return ZB_2;      /* Zeebo button 2 */
    case AEEUID_HIDJoystick_Button_4:   return ZB_3;      /* Zeebo button 3 */
    case AEEUID_HIDJoystick_Button_1:   return ZB_4;      /* Zeebo button 4 */
    case AEEUID_HIDJoystick_Left_Shoulder_Upper:  return ZB_ZL;
    case AEEUID_HIDJoystick_Right_Shoulder_Upper: return ZB_ZR;
    case AEEUID_HIDJoystick_Start: case AEEUID_HIDJoystick_Back: return ZB_HOME;
    default: return -1;
    }
}

static int key_to_zb(uint16 k)
{
    switch (k) {
    case AVK_UP: return ZB_UP;      case AVK_DOWN: return ZB_DOWN;
    case AVK_LEFT: return ZB_LEFT;  case AVK_RIGHT: return ZB_RIGHT;
    case AVK_GP_1: case AVK_SELECT: case AVK_1: return ZB_1;
    case AVK_GP_2: case AVK_2: return ZB_2;
    case AVK_GP_3: case AVK_3: return ZB_3;
    case AVK_GP_4: case AVK_4: return ZB_4;
    case AVK_GP_SL: return ZB_ZL;   case AVK_GP_SR: return ZB_ZR;
    case AVK_CLR: case AVK_SOFT1: case AVK_SOFT2: case AVK_STAR: case AVK_POUND: return ZB_HOME;
    default: return -1;
    }
}

static uint16 key_bits;      /* from EVT_KEY_PRESS / EVT_KEY_RELEASE */
static int axis_min_x, axis_max_x, axis_min_y, axis_max_y, have_axes;

static void hid_open_pad(KeioApp *p, int handle)
{
    AEEHIDPositionInfo mn, mx;
    if (IHID_CreateDevice(p->hid, handle, &p->pad) != SUCCESS) { p->pad = NULL; return; }
    if (IHIDDevice_GetMinPositionInfo(p->pad, &mn) == SUCCESS && IHIDDevice_GetMaxPositionInfo(p->pad, &mx) == SUCCESS &&
        mx.nX > mn.nX && mx.nY > mn.nY) {
        axis_min_x = mn.nX; axis_max_x = mx.nX; axis_min_y = mn.nY; axis_max_y = mx.nY; have_axes = 1;
    }
}

static void hid_poll(KeioApp *p)
{
    AEEHIDButtonInfo bi;
    AEEHIDPositionInfo pos;
    uint32 ts;
    boolean dropped;
    int guard = 64;
    uint16 stick = 0;
    if (p->hid && !p->pad) {
        int h, st; boolean d;
        while (IHID_GetNextConnectEvent(p->hid, &h, &st, &d) == SUCCESS)
            if (!p->pad) hid_open_pad(p, h);
    }
    if (p->pad) {
        while (guard-- && IHIDDevice_GetNextButtonEvent(p->pad, &bi, &ts, &dropped) == SUCCESS) {
            int zb = uid_to_zb(bi.nButtonUID);
            if (zb < 0) continue;
            if (bi.nState) p->zbuttons |= (uint16)(1 << zb);
            else p->zbuttons &= (uint16)~(1 << zb);
        }
        /* left analog stick doubles as the d-pad */
        if (have_axes && IHIDDevice_GetPositionState(p->pad, &pos) == SUCCESS) {
            int cx = (axis_min_x + axis_max_x) / 2, cy = (axis_min_y + axis_max_y) / 2;
            int tx = (axis_max_x - axis_min_x) / 4, ty = (axis_max_y - axis_min_y) / 4;
            if (pos.nX < cx - tx) stick |= 1 << ZB_LEFT;
            if (pos.nX > cx + tx) stick |= 1 << ZB_RIGHT;
            if (pos.nY < cy - ty) stick |= 1 << ZB_UP;
            if (pos.nY > cy + ty) stick |= 1 << ZB_DOWN;
        }
    }
    p->zall = p->zbuttons | key_bits | stick;
}

/* Mega Drive pad bits: 0 Up 1 Down 2 Left 3 Right 4 B 5 C 6 A 7 Start
   Keio: A = change speed, B = fire, C = kamikaze attack */
static uint16 map_pad(uint16 z)
{
    uint16 b = 0;
    if (z & (1 << ZB_UP))    b |= 0x01;
    if (z & (1 << ZB_DOWN))  b |= 0x02;
    if (z & (1 << ZB_LEFT))  b |= 0x04;
    if (z & (1 << ZB_RIGHT)) b |= 0x08;
    /* buttons 1/2/3 are the Mega Drive A/B/C, shown as 1/2/3 on the options screen
       (default layout: 1 fire, 2 change speed, 3 kamikaze) */
    if (z & (1 << ZB_1))     b |= 0x40;   /* 1 -> A */
    if (z & (1 << ZB_2))     b |= 0x10;   /* 2 -> B */
    if (z & (1 << ZB_3))     b |= 0x20;   /* 3 -> C */
    if (z & (1 << ZB_4))     b |= 0x40;   /* 4 -> A as well */
    if (z & (1 << ZB_HOME))  b |= 0x80;   /* HOME -> Start */
    return b;
}

/* ------------------------------------------------------------------ video */
static boolean gl_init(KeioApp *p)
{
    EGLConfig cfg;
    EGLint n;
    static const EGLint attrs[] = { EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5, EGL_DEPTH_SIZE, 0, EGL_NONE };
    IBitmap *dev = NULL;
    IDIB *dib = NULL;
    AEEBitmapInfo bi;
    if (EGL_Init(p->a.m_pIShell) != SUCCESS || GLES_Init(p->a.m_pIShell) != SUCCESS) return FALSE;
    p->dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(p->dpy, NULL, NULL)) return FALSE;
    if (!eglChooseConfig(p->dpy, attrs, &cfg, 1, &n) || n < 1) return FALSE;
    if (IDISPLAY_GetDeviceBitmap(p->a.m_pIDisplay, &dev) != SUCCESS) return FALSE;
    if (IBITMAP_QueryInterface(dev, AEECLSID_DIB, (void **)&dib) != SUCCESS) { IBITMAP_Release(dev); return FALSE; }
    IBITMAP_GetInfo(dev, &bi, sizeof bi);
    p->scr_w = (int)bi.cx; p->scr_h = (int)bi.cy;
    p->surf = eglCreateWindowSurface(p->dpy, cfg, (NativeWindowType)dib, NULL);
    IDIB_Release(dib); IBITMAP_Release(dev);
    if (p->surf == EGL_NO_SURFACE) return FALSE;
    p->ctx = eglCreateContext(p->dpy, cfg, EGL_NO_CONTEXT, NULL);
    if (p->ctx == EGL_NO_CONTEXT || !eglMakeCurrent(p->dpy, p->surf, p->surf, p->ctx)) return FALSE;
    glViewport(0, 0, p->scr_w, p->scr_h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glOrthox(0, 1 << 16, 1 << 16, 0, -(1 << 16), 1 << 16);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glGenTextures(1, &p->tex);
    glBindTexture(GL_TEXTURE_2D, p->tex);
    glTexParameterx(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterx(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 512, 256, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    return TRUE;
}

static void gl_present(KeioApp *p)
{
    /* the active picture is 320 (H40) or 256 (H32) pixels wide, centred in the 320-wide frame buffer;
       stretch it to the full 4:3 screen like a TV would */
    int w = M.vdp.width, x0 = (320 - w) / 2;
    GLfixed u0 = (x0 << 16) / 512, u1 = ((x0 + w) << 16) / 512, v1 = (224 << 16) / 256;
    GLfixed verts[8] = { 0, 0, 1 << 16, 0, 0, 1 << 16, 1 << 16, 1 << 16 };
    GLfixed uv[8] = { u0, 0, u1, 0, u0, v1, u1, v1 };
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 224, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, M.vdp.fb);
    glClear(GL_COLOR_BUFFER_BIT);
    glVertexPointer(2, GL_FIXED, 0, verts);
    glTexCoordPointer(2, GL_FIXED, 0, uv);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    eglSwapBuffers(p->dpy, p->surf);
}

/* ------------------------------------------------------------------ main loop */
static void tick(void *user)
{
    KeioApp *p = (KeioApp *)user;
    uint32 now = GETUPTIMEMS();
    uint32 due = (now - p->t0) * 60 / 1000;
    int ran = 0;
    if (!p->running) return;
    hid_poll(p);
    if (port_picker_active) {
        /* first boot: language picker before the game starts */
        uint16 b = map_pad(p->zall);
        port_picker_frame((uint8)(b & ~p->picker_prev));
        p->picker_prev = b;
        gl_present(p);
        p->t0 = now; p->frames = 0;
        ISHELL_SetTimer(p->a.m_pIShell, 16, tick, p);
        return;
    }
    while (p->frames < due && ran < 3) {
        M.pad[0] = map_pad(p->zall);
        /* frame skip: when behind, only draw the last frame of the batch */
        M.no_render = (p->frames + 1 < due && ran < 2) ? 1 : 0;
        scd_run_frame();
        p->frames++; ran++;
        if (M.quit) break;
    }
    if (p->frames < due - 6) p->frames = due;        /* far behind (e.g. after suspend): resync */
    if (ran) gl_present(p);
    if (M.quit || port_exit_req) {
        p->running = 0;
        ISHELL_CloseApplet(p->a.m_pIShell, FALSE);
        return;
    }
    ISHELL_SetTimer(p->a.m_pIShell, 2, tick, p);
}

static boolean app_start(KeioApp *p)
{
    if (ISHELL_CreateInstance(p->a.m_pIShell, AEECLSID_FILEMGR, (void **)&p->fm) != SUCCESS) return FALSE;
    if (!dat_open(p)) return FALSE;
    g_machine = (Machine *)MALLOC(sizeof(Machine));
    if (!g_machine) return FALSE;
    if (!gl_init(p)) return FALSE;
    hid_init(p);
    cdda_init(p->a.m_pIShell, p->fm);
    audio_init(p);
    port_settings_load(p->fm);
    scd_init("");
    p->t0 = GETUPTIMEMS();
    p->frames = 0;
    p->running = 1;
    ISHELL_SetTimer(p->a.m_pIShell, 2, tick, p);
    return TRUE;
}

static void app_free(IApplet *pa)
{
    KeioApp *p = (KeioApp *)pa;
    p->running = 0;
    ISHELL_CancelTimer(p->a.m_pIShell, tick, p);
    if (p->media) { IMEDIA_Stop(p->media); IMEDIA_Release(p->media); }
    cdda_free();
    if (p->pad) IHIDDevice_Release(p->pad);
    if (p->hid) IHID_Release(p->hid);
    if (p->ctx) { eglMakeCurrent(p->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroyContext(p->dpy, p->ctx); }
    if (p->surf) eglDestroySurface(p->dpy, p->surf);
    if (p->dpy) eglTerminate(p->dpy);
    GLES_Release(); EGL_Release();
    if (p->dat) IFILE_Release(p->dat);
    if (p->fm) IFILEMGR_Release(p->fm);
    FREEIF(p->dir);
    FREEIF(g_machine);
}

static boolean app_event(KeioApp *p, AEEEvent e, uint16 w, uint32 dw)
{
    (void)dw;
    switch (e) {
    case EVT_APP_START:
        if (!app_start(p)) { ISHELL_CloseApplet(p->a.m_pIShell, FALSE); }
        return TRUE;
    case EVT_APP_STOP:
        p->running = 0;
        return TRUE;
    case EVT_APP_SUSPEND:
        p->running = 0;
        ISHELL_CancelTimer(p->a.m_pIShell, tick, p);
        if (p->media) IMEDIA_Pause(p->media);
        return TRUE;
    case EVT_APP_RESUME:
        p->running = 1;
        p->t0 = GETUPTIMEMS() - p->frames * 1000 / 60;
        if (p->media) IMEDIA_Resume(p->media);
        ISHELL_SetTimer(p->a.m_pIShell, 2, tick, p);
        return TRUE;
    case EVT_KEY_PRESS: case EVT_KEY_RELEASE: {
        int zb = key_to_zb(w);
        if (zb < 0) return FALSE;
        if (e == EVT_KEY_PRESS) key_bits |= (uint16)(1 << zb); else key_bits &= (uint16)~(1 << zb);
        return TRUE;
    }
    case EVT_KEY:
        return key_to_zb(w) >= 0;
    default:
        return FALSE;
    }
}

int AEEClsCreateInstance(AEECLSID cls, IShell *sh, IModule *mod, void **pp)
{
    *pp = NULL;
    if (cls != KEIO_CLASS_ID) return EFAILED;
    if (!AEEApplet_New(sizeof(KeioApp), cls, sh, mod, (IApplet **)pp, (AEEHANDLER)app_event, (PFNFREEAPPDATA)app_free))
        return ENOMEMORY;
    g_app = (KeioApp *)*pp;
    return AEE_SUCCESS;
}
