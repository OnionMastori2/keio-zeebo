/* CD audio for the Zeebo port: each CD track is an Ogg Vorbis file (cdNN.ogg, 44.1 kHz stereo)
 * decoded with Tremor (integer Vorbis) as the mixer asks for samples. */
#include "AEEStdLib.h"
#include "AEEFile.h"
#include "keio_port.h"
#include "ivorbisfile.h"

static IFileMgr *fm;
static IFile *trk_file;
static OggVorbis_File vf;
static int have_vf, playing, paused, looping, cur_track = -1;
static int volume = 0x400;                   /* Mega-CD fader: 0..0x400 */
static int16 buf[2048 * 2];
static int buf_len, buf_pos;                 /* in stereo frames */

/* Tremor I/O callbacks on a BREW IFile */
static size_t cb_read(void *ptr, size_t size, size_t n, void *ds)
{
    int32 r = IFILE_Read((IFile *)ds, ptr, (uint32)(size * n));
    return r > 0 ? (size_t)r / size : 0;
}
static int cb_seek(void *ds, ogg_int64_t off, int whence)
{
    FileSeekType t = whence == 0 ? _SEEK_START : whence == 1 ? _SEEK_CURRENT : _SEEK_END;
    return IFILE_Seek((IFile *)ds, t, (int32)off) == SUCCESS ? 0 : -1;
}
static int cb_close(void *ds) { (void)ds; return 0; }
static long cb_tell(void *ds) { return (long)IFILE_Seek((IFile *)ds, _SEEK_CURRENT, 0); }

static void close_track(void)
{
    if (have_vf) { ov_clear(&vf); have_vf = 0; }
    if (trk_file) { IFILE_Release(trk_file); trk_file = NULL; }
    buf_len = buf_pos = 0;
}

void cdda_init(IShell *sh, IFileMgr *f) { (void)sh; fm = f; }
void cdda_free(void) { close_track(); }

static uint32 played;           /* stereo frames handed to the mixer since play (44.1 kHz) */
/* playback position for subtitles; -1 when nothing plays */
int cdda_pos_ms(int *track)
{
    if (!playing) return -1;
    *track = cur_track;
    return (int)(played / 441u * 10u);
}

void cdda_play(int track, int loop)
{
    char name[16];
    ov_callbacks cb = { cb_read, cb_seek, cb_close, cb_tell };
    close_track();
    cur_track = track; looping = loop; paused = 0; playing = 0; played = 0;
    SPRINTF(name, "cd%02d.ogg", track);
    trk_file = IFILEMGR_OpenFile(fm, name, _OFM_READ);
    if (!trk_file) return;
    if (ov_open_callbacks(trk_file, &vf, NULL, 0, cb) != 0) { IFILE_Release(trk_file); trk_file = NULL; return; }
    have_vf = 1;
    playing = 1;
}

void cdda_stop(void) { close_track(); playing = 0; cur_track = -1; }
void cdda_pause(int on) { paused = on; }
void cdda_fader(int vol) { vol &= 0x7fff; volume = vol > 0x400 ? 0x400 : vol; }
int  cdda_busy(void) { return cur_track >= 0; }   /* "busy" also covers a track whose file is missing */

static int refill(void)
{
    int bs, got;
    if (!have_vf) return 0;
    got = (int)ov_read(&vf, (char *)buf, sizeof buf, &bs);
    if (got <= 0) {                           /* end of track */
        if (looping && ov_pcm_seek(&vf, 0) == 0) { played = 0; got = (int)ov_read(&vf, (char *)buf, sizeof buf, &bs); }
        if (got <= 0) { close_track(); playing = 0; return 0; }
    }
    buf_len = got / 4; buf_pos = 0;
    return 1;
}

void cdda_next_frame(int16 *l, int16 *r)
{
    if (!playing || paused || (buf_pos >= buf_len && !refill())) { *l = *r = 0; return; }
    *l = (int16)((buf[buf_pos * 2] * volume) >> 10);
    *r = (int16)((buf[buf_pos * 2 + 1] * volume) >> 10);
    buf_pos++;
    played++;
}

/* ------------------------------------------------------------------ allocator for Tremor/libogg */
void *malloc(size_t n) { return MALLOC((uint32)n); }
void *calloc(size_t a, size_t b) { return MALLOC((uint32)(a * b)); }      /* BREW MALLOC zero-fills */
void *realloc(void *p, size_t n) { return REALLOC(p, (uint32)n); }
void free(void *p) { if (p) FREE(p); }
