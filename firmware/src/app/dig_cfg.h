/* The data-mode pages' own settings, kept in the settings file
 * (docs/SETTINGS_DIGITAL.md): what each page's keys choose (RTTY's shift,
 * PSK's mode, the NAVTEX filter, ACARS's channel ...), which until now was
 * "kept while the radio is on (not saved)" and so lost at every start.
 *
 * Bytes 640..727 of struct settings (600..687 on cloud/settings-digital;
 * renumbered past the hotspot and voice modes' bytes in int16,
 * docs/SETTINGS_MAP.md).
 * Every byte reads 0 in a file saved before them, and 0 means "the page's
 * own default" for every field here, so an older file (or a reset) gives
 * each page exactly what it had before. A value out of range reads as the
 * default too: a damaged byte can never give a page a setting it cannot
 * take.
 *
 * Nothing here transmits or touches the transmit settings: dig_cfg_write
 * changes bytes 640..727 only (tests/test_dig_cfg.c checks every other
 * byte, Transmit, Max TX Power and Web PTT among them, is left as it was).
 * RTTY's TX line still goes through rtty_tx.h and tx_guard.
 *
 * No LVGL: host tested. dig_cfg_load / _store from the gui task (the
 * pages'); settings_get/_set themselves are safe from any task. */
#ifndef DIG_CFG_H
#define DIG_CFG_H

#include <stdint.h>
#include "pota.h"
#include "settings.h"

#define DIG_CFG_FIRST 640               /* the first byte of struct settings used here */
#define DIG_CFG_END   728               /* one past the last */

/* a page's choices; -1 in a *save / *autosave field: the receiver's own
 * default, left as it is (nothing saved yet) */
struct dig_cfg {
    struct { int mark, shift_i, baud_i, rev, usos; } rtty;   /* dig_shift_hz[], dig_baud_name[] */
    struct { int pitch, autop; } cw;                         /* the decoder's pitch, Hz; AUTO */
    struct { int hz, mode, afc, sql_i; } psk;                /* PSK_UI_31/63; the squelch step */
    struct { int tone, mode, contrast, autos; } hell;        /* HELL_FELD/FSK/FSKR; HELL_CONTRASTS */
    struct { uint32_t stations, subjects; int autosave;     /* masks as navtex_msg.h's */
             uint8_t scan_off; } navtex;                    /* channels SCAN leaves out: bit 0 518, 1 490, 2 4209.5 kHz */
    struct { int autosave; } sstv;
    struct { int chan, save; } acars;                        /* acars_chan_hz[] index */
    struct { int chan_b, save; } ais;                        /* 1: channel B */
    struct { int baud_i, save; uint32_t ric; } pocsag;       /* pocsag_bauds[]; RIC 0 every page */
    struct {
        int prog, hunter;               /* POTA_PROG_POTA, _SOTA or _WWFF; 1 the hunter's side */
        char ref[3][POTA_REF_MAX + 1];  /* our park [0], summit [1] and WWFF area [2]: valid, or "" */
    } pota;
    struct { int range_i, band_i, ahead; } rptdir;           /* RPTDIR_RANGES, the bands */
    struct { int slots; unsigned off; } scout;               /* slots 0: as scout_init; off: bands not ticked (16 bits) */
    struct { int cut; } kmem;                                /* SBX_KMEM_CUT_* */
};

/* the defaults: what each page had before any of this was saved */
#define DIG_CFG_RTTY_MARK   2125
#define DIG_CFG_CW_PITCH    600         /* when SET's CW pitch is not set either */
#define DIG_CFG_PSK_HZ      1000
#define DIG_CFG_PSK_SQLS    5           /* psk_ui.c's squelch steps */
#define DIG_CFG_PSK_SQL     2           /* .. the decoder's own */
#define DIG_CFG_PSK_LO      200
#define DIG_CFG_PSK_HI      3000
#define DIG_CFG_HELL_TONE   980
#define DIG_CFG_RPT_RANGES  5           /* rptdir.h RPTDIR_N_RANGES */
#define DIG_CFG_RPT_RANGE   1           /* .. 50 km, the page's first */
#define DIG_CFG_RPT_BANDS   5           /* rptdir.h RPTDIR_N_BANDS */
#define DIG_CFG_SCOUT_SLOTS 4           /* scout.h SCOUT_SLOTS_MAX */
#define DIG_CFG_KMEM_CUTS   3           /* SBX_KMEM_CUT_NONE .. _ALL */

/* @s's bytes 640..727 as each page's choices, every one in range */
void dig_cfg_read(const struct settings *s, struct dig_cfg *c);
/* @c into @s's bytes 640..727; nothing else in @s changes. A value out of
 * range is kept as the default (0) */
void dig_cfg_write(struct settings *s, const struct dig_cfg *c);
/* the RTTY page's SHIFT in @s, Hz (dig_shift_hz[], 170 when not set): what
 * MULTI > TPF's second peak follows (voice_radio.c) */
int dig_cfg_rtty_shift_hz(const struct settings *s);
/* the settings now, read; and @c into them (saved SETTINGS_SAVE_DELAY_MS
 * later, settings.h) */
void dig_cfg_load(struct dig_cfg *c);
void dig_cfg_store(const struct dig_cfg *c);

#endif
