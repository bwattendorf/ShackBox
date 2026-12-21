/* The second settings pass's data-page choices (docs/SETTINGS_DIGITAL.md):
 * what FT8, Olivia, ARDOP, Winlink, APRS's TIMER and the KEYER's NR were
 * left on, which until now was "kept while the radio is on" and lost at
 * every start.
 *
 * Bytes 776..859 of struct settings (800..883 on cloud/settings-digital2;
 * moved past the voice pass's bytes at the int17 merge, docs/SETTINGS_MAP.md).
 * Every byte reads 0 in a file saved before them, and 0 means the page's
 * own default for every field, so an older file (or a reset) gives each
 * page exactly what it had before. A value out of range reads as the
 * default too: a damaged byte can never give a page a value it cannot
 * take.
 *
 * Nothing here transmits, starts anything or touches the transmit
 * settings: dig_cfg2_write changes bytes 776..859 only (tests/test_dig_cfg2.c
 * checks every other byte, Transmit, Max TX Power and Web PTT among them,
 * is left as it was). APRS's minutes are only the number TIMER offers:
 * the timed beacon still starts only from the operator's ENT, behind
 * tx_guard; the Winlink password is never kept (wl_run.c).
 *
 * No LVGL: host tested. dig_cfg2_load / _store from the gui task (the
 * pages'); settings_get/_set themselves are safe from any task. */
#ifndef DIG_CFG2_H
#define DIG_CFG2_H

#include <stdint.h>
#include "settings.h"

#define DIG_CFG2_FIRST 776              /* the first byte of struct settings used here */
#define DIG_CFG2_END   860              /* one past the last (WEATHER's units 860, PSKReporter's 861 after them) */

#define DIG_CFG2_CALL_MAX 10            /* ARDOP's target, Winlink's gateway: "CALL" or "CALL-SSID" */

/* the defaults: what each page had before any of this was saved */
#define DIG_CFG2_FT8_OFF    1500        /* ft8_tx.h FT8_TX_HZ_DEF */
#define DIG_CFG2_FT8_LO     300         /* ft8_tx_set_offset's range */
#define DIG_CFG2_FT8_HI     2600
#define DIG_CFG2_FT8_MODES  3           /* ft8_slot.h FT8_MODES */
#define DIG_CFG2_OLV_MODES  6           /* olivia_rx.h OLIVIA_MODES */
#define DIG_CFG2_OLV_CENTRE 1500        /* olivia_ui.c CENTRE_HZ */
#define DIG_CFG2_OLV_LO     300         /* olivia_tx.h OLIVIA_TX_LOW_HZ .. _HIGH_HZ */
#define DIG_CFG2_OLV_HI     2700
#define DIG_CFG2_ARDOP_BW   500         /* ardop.h ARDOP_BW_DEFAULT */
#define DIG_CFG2_WL_ROUTES  2           /* wl_run.h WL_ROUTES */
#define DIG_CFG2_APRS_MIN   10          /* aprs_tx.c's first TIMER minutes */
#define DIG_CFG2_APRS_LO    5           /* the TIMER key's 5..60 */
#define DIG_CFG2_APRS_HI    60
#define DIG_CFG2_NR_MAX     9999        /* the NR key's four digits */
#define DIG_CFG2_APRS_SSID  7           /* aprs_tx.h APRS_TX_SSID */
#define DIG_CFG2_APRS_PATHS 4           /* dig_cfg2_aprs_path's choices */
#define DIG_CFG2_APRS_SYMS  7           /* dig_cfg2_aprs_symbol's */
#define DIG_CFG2_COMMENT_MAX 36         /* an APRS comment's characters */
#define DIG_CFG2_NAVTEX_DEF 1000        /* navtex_ui.c CENTER */
#define DIG_CFG2_NAVTEX_LO  385         /* .. C_LO, C_HI */
#define DIG_CFG2_NAVTEX_HI  1415
#define DIG_CFG2_WLGW_BANDS 10          /* wlgw_ui.c bands[] */
#define DIG_CFG2_WLGW_FAMS  5           /* .. fams[] */

struct dig_cfg2 {
    struct { int offset, mode; } ft8;                           /* Hz; FT8_M_* */
    struct { int mode, centre; } olivia;                        /* index; Hz */
    struct { int bw; char target[DIG_CFG2_CALL_MAX + 1]; } ardop;  /* Hz; "" none */
    struct { int route; char gw[DIG_CFG2_CALL_MAX + 1]; } wl;   /* WL_ROUTE_*; "" none */
    struct {
        int minutes;                    /* TIMER's offered value */
        int ssid, path_i, sym_i;        /* 0..15; dig_cfg2_aprs_path / _symbol index */
        char comment[DIG_CFG2_COMMENT_MAX + 1];        /* never "": the default's text */
    } aprs;
    struct { uint32_t nr; } kmem;                               /* 1..DIG_CFG2_NR_MAX */
    struct { int center; } navtex;                              /* Hz */
    struct { int band_i, fam_i; } wlgw;                         /* the list's filters, 0 all */
};

/* a station call as these pages take it: 1..DIG_CFG2_CALL_MAX of A-Z, 0-9
 * and '-', NUL-ended within @size bytes. 1 good, 0 not */
int dig_cfg2_call_ok(const char *call, int size);

/* APRS's fixed choices: the path @i ("WIDE1-1,WIDE2-1" first, the
 * default; only short, polite paths) and the symbol @i (table and code,
 * "/[" first) with its name; out of range: the first */
const char *dig_cfg2_aprs_path(int i);
const char *dig_cfg2_aprs_symbol(int i);
const char *dig_cfg2_aprs_symbol_name(int i);
/* an APRS comment as kept: 1..DIG_CFG2_COMMENT_MAX printable ASCII, not
 * '|' or '~' (APRS's own), NUL-ended within @size. 1 good, 0 not */
int dig_cfg2_comment_ok(const char *text, int size);

/* the console's "aprs set NAME VALUE": NAME ssid (0..15), path (1..
 * DIG_CFG2_APRS_PATHS or the path's text), symbol (1..DIG_CFG2_APRS_SYMS,
 * its name or its two characters) or comment (the text; "-" the
 * default), case ignored, into @c. 0 set; -1 no such NAME; -2 VALUE
 * refused (nothing changed: never clamped or cut) */
#define DIG_CFG2_SET_NONAME  -1
#define DIG_CFG2_SET_REFUSED -2
int dig_cfg2_aprs_set(struct dig_cfg2 *c, const char *name, const char *value);

/* @s's bytes 776..859 as each page's choices, every one in range */
void dig_cfg2_read(const struct settings *s, struct dig_cfg2 *c);
/* @c into @s's bytes 776..859; nothing else in @s changes. A value out of
 * range is kept as the default (0) */
void dig_cfg2_write(struct settings *s, const struct dig_cfg2 *c);
/* the settings now, read; and @c into them (saved SETTINGS_SAVE_DELAY_MS
 * later, settings.h) */
void dig_cfg2_load(struct dig_cfg2 *c);
void dig_cfg2_store(const struct dig_cfg2 *c);

#endif
