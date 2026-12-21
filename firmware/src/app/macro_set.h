/* The text macros of the RTTY, PSK and KEYER pages (macro_set.c, the
 * keys in macro_ui.c; shackbox-modes' crates/macros through
 * shackbox_macro.h). Eight macros a mode, the library's shipped set
 * (MACROS.TXT on the card is not read yet), with <MYCALL>, <CALL>, <RST>,
 * <SERIAL>, <UTC> and the rest filled in from the station and the
 * contact.
 *
 * The library keeps the macros in memory its caller lends
 * (sbx_macro_work_size(), about 6.8 KB): a page lends it while it is open
 * (macro_set_open with the memory, macro_set_close gives it back) and
 * nothing is kept while no such page is open.
 *
 * TEXT ONLY: nothing here sends. A macro's text goes into the page's own
 * TX line (RTTY, PSK: sent with ENTER as typed text is, rtty_tx_send and
 * psk_tx_send) or through kmem_send_text (KEYER: cw_key_send, as a
 * memory), so the page's send path and tx_guard decide as for anything
 * else: Transmit OFF refuses it. No LVGL and no RTOS here: host tested
 * (tests/test_macro_set.c). */
#ifndef MACRO_SET_H
#define MACRO_SET_H

#include <stdint.h>
#include "shackbox_macro.h"

#define MACRO_SLOTS SBX_MACRO_SLOTS     /* 8 a mode */

struct macro_set {
    void *work;                         /* the library's macros: the page's lent memory, 0 none */
    void *mem;                          /* what was lent (given back by macro_set_close) */
};

/* the bytes a page lends */
uint32_t macro_set_bytes(void);

/* the shipped macros made in @mem (@len bytes, any alignment): 0, or
 * -1 (no memory, or too little: @m has none, every call refused) */
int macro_set_open(struct macro_set *m, void *mem, uint32_t len);

/* the macros gone; the memory to give back (0 if none was lent) */
void *macro_set_close(struct macro_set *m);

/* slot @slot's (0..7) label in mode @mode (SBX_MACRO_RTTY, _PSK, _CW)
 * into @out (SBX_MACRO_LABEL_MAX + 1 bytes): 0, or < 0 (none: "" then) */
int macro_set_label(struct macro_set *m, int mode, int slot, char *out);

/* what slot @slot sends, the tokens filled in from @c: its length, or
 * SBX_MACRO_E_* (out "": a token with no value, a character the mode
 * cannot send, too long, an empty slot, no macros) */
int macro_set_text(struct macro_set *m, int mode, int slot, const struct sbx_macro_ctx *c, char *out, int cap);

/* a macro's text for a one-line TX line (RTTY, PSK): each line break a
 * space, no space first or last, none twice */
void macro_set_one_line(char *s);

/* the tokens' values: our call (@mycall), our locator (@grid, its first 4
 * or 6 characters as given), the contact's @call, @rst and @serial (0
 * none), the UTC time @unix_s (0 not known: <UTC> and <DATE> have no
 * value then). Any text may be 0 or "": its token has no value. The
 * strings are kept by pointer: they must outlast @c's use. */
void macro_set_ctx(struct sbx_macro_ctx *c, const char *mycall, const char *grid, const char *call, const char *rst,
                   uint32_t serial, uint32_t unix_s);

#endif
