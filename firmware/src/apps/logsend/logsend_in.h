/* What LOG SEND's screens share (logsend_ui.c has it): the page they draw
 * on, its keys and lines, and going from one to the next. The gui task. */
#ifndef LOGSEND_IN_H
#define LOGSEND_IN_H

#include <stdint.h>
#include "lang.h"
#include "lvgl.h"

#define T(id) tr(STR_LOGSEND_##id)      /* this app's words (ui/lang/en.txt LOGSEND_*) */

#define LS_KEY_X   (LV_HOR_RES - 92)    /* the keys' column at the right */
#define LS_KEY_W   88
#define LS_KEY_H   30
#define LS_KEY_GAP 5
#define LS_LEFT_W  (LS_KEY_X - 10)      /* the text left of it */
#define LS_ALL_W   (LV_HOR_RES - 10)

lv_obj_t *ls_root(void);
int ls_top(void);                       /* the first free line of the page's root */
/* a key with @text, @ud its callback's user data */
lv_obj_t *ls_key(int x, int y, int w, int h, const char *text, lv_event_cb_t cb, void *ud);
/* @t in lines of @w pixels from (@x, @y): the y under its last line */
int ls_para(int x, int y, int w, const lv_font_t *font, uint32_t colour, const char *t);
void ls_title(const char *t, int step); /* "step @step of 6" beside it; 0 none */
void ls_again(void);                    /* the screen drawn again as things are now */
/* why something was not done: amber on the screen that comes next, until
 * the one after it; it stays to be read (a note goes after 1.5 s) */
void ls_why(const char *t);
int ls_why_line(int y, int w);          /* drawn there if there is one: the y under it */

/* FROM THE WEB PAGE (logsend_web.c, wifi/cert_web.h) */
const char *ls_web_why_not(void);       /* why it can not be used now, in words; 0: it can */
int ls_web_changed(void);               /* 1 if that is not what the last ls_web_why_not said */
void ls_web_build(lv_event_cb_t go_on); /* WAITING FOR THE FILE, or that it came: CONTINUE */
int ls_web_update(void);                /* the screen's, every turn: 0 it is over (ls_why has why) */

/* step 5, the station location (logsend_loc.c) */
void ls_loc_start(int32_t dxcc);        /* a certificate of entity @dxcc: LOCS.TXT read, the first guess made */
void ls_loc_build(void (*done)(lv_event_t *e));
int ls_loc_save(char *name, int size);  /* onto the card, and its name for the record: 0, or -1 (said) */
void ls_loc_forget(void);

#endif
