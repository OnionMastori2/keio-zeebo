/* Zeebo settings file (keio.cfg in the applet folder): the chosen language.
 * No file yet = first boot: the language picker is shown before the game starts. */
#include "AEEStdLib.h"
#include "AEEFile.h"
#include "port_ui.h"
#include "keio_port.h"

static IFileMgr *cfg_fm;

static void cfg_save(int lang)
{
    IFile *f;
    char b = (char)lang;
    if (!cfg_fm) return;
    IFILEMGR_Remove(cfg_fm, "keio.cfg");
    f = IFILEMGR_OpenFile(cfg_fm, "keio.cfg", _OFM_CREATE);
    if (f) { IFILE_Write(f, &b, 1); IFILE_Release(f); }
}

void port_settings_load(IFileMgr *fm)
{
    IFile *f;
    int found = 0;
    cfg_fm = fm;
    port_set_lang_saver(cfg_save);
    f = IFILEMGR_OpenFile(fm, "keio.cfg", _OFM_READ);
    if (f) {
        char b = 0;
        if (IFILE_Read(f, &b, 1) == 1 && b >= 0 && b < LANG_COUNT) { port_lang = b; found = 1; }
        IFILE_Release(f);
    }
    if (!found) port_picker_start(LANG_EN);
}
