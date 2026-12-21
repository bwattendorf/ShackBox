/* The RTTY and PSK pages' macro keys (macro_ui.c; the macros themselves
 * macro_set.h): a row of the mode's macros on the page's TX line, over its
 * keyboard. A tap puts the macro's text, tokens filled in, into the TX
 * line's text box; nothing is sent until ENTER, which sends it as typed
 * text is (rtty_tx_send, psk_tx_send: tx_guard, Transmit OFF and the
 * rest decide). A macro refused (a token with no value, a character the
 * mode cannot send, too long) puts nothing in and the note says why.
 *
 * The macros' memory (macro_set_bytes()) is lent from the heap while the
 * page is open: macro_ui_open when it is built, macro_ui_close when it
 * closes. The gui task only. */
#ifndef MACRO_UI_H
#define MACRO_UI_H

#include "lvgl.h"
#include "macro_set.h"

/* the page's macros lent and made: 0, or -1 (no room: no keys, the
 * page works without them) */
int macro_ui_open(void);
/* given back (the page closed) */
void macro_ui_close(void);
/* the lent set (for the KEYER page's rows), 0 none */
struct macro_set *macro_ui_set(void);

/* mode @mode's (SBX_MACRO_RTTY, _PSK) keys in a row in @parent from @x,
 * @y, @w wide and @h high, one per macro that has a label; a tap adds the
 * text to @ta (one line). Nothing drawn without the lent macros. */
void macro_ui_row(lv_obj_t *parent, int x, int y, int w, int h, int mode, lv_obj_t *ta);

/* the station's values for the tokens (SET > My call or the FT8 call, the
 * grid; the UTC time when the GPS has it) and the contact's @call, @rst,
 * @serial (any 0); the strings @call and @rst are kept by pointer */
void macro_ui_ctx(struct sbx_macro_ctx *c, const char *call, const char *rst, uint32_t serial);

/* a refused macro @r (SBX_MACRO_E_*) in words */
const char *macro_ui_why(int r);
/* a refused macro @r (SBX_MACRO_E_*) in words, the macro's @label first */
void macro_ui_note(const char *label, int r);

#endif
