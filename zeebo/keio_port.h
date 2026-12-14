/* Port-level features shared by the Zeebo build: overlay menu, settings, CD audio. */
#ifndef KEIO_PORT_H
#define KEIO_PORT_H
#include "AEEShell.h"
#include "AEEFile.h"

#define KEIO_CLASS_ID 0x01092F89

/* overlay menu (opened with the Zeebo HOME button): returns 1 while it is open and consuming input */
void port_settings_load(IFileMgr *fm);

/* CD audio: tracks stored as Ogg Vorbis, decoded into the mixer at 44.1 kHz */
void cdda_init(IShell *sh, IFileMgr *fm);
void cdda_free(void);
void cdda_next_frame(int16 *l, int16 *r);
#endif
