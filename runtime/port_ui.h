#pragma once
#include <stdint.h>
#include "scd.h"

enum { LANG_EN, LANG_ES, LANG_PT, LANG_COUNT };
extern int port_lang;           /* current language */
extern int port_exit_req;       /* set when EXIT is chosen on the title menu */
extern int port_picker_active;  /* first-boot language picker is showing */

void port_set_lang_saver(void (*fn)(int));
void port_picker_start(int initial);
void port_picker_frame(uint8_t edge);

/* VDP renderer hooks */
int  port_sprite_filter(int tile, int *y);
void port_sprite_extra(VDP *v, int line, uint8_t *lo, uint8_t *hi, uint8_t *drawn);
void port_frame_overlay(void);   /* after a frame is drawn: pause menu */
int  cdda_pos_ms(int *track);    /* platform: CD audio position, -1 when stopped */
void port_program_start(int index);  /* sub CPU started program <index> (file number) */
int  port_cdc_hold(void);         /* CD drive: hold the next sector for now */
void port_cdc_command(void);      /* CD BIOS read/seek/stop issued */
