/* Job 02's mode settings (docs/SETTINGS_DIGITAL.md, docs/cloud/rc1-02-mode-settings.md):
 * the data-mode choices that used to be fixed in the code and are now kept,
 * in bytes 976..979 of struct settings (SETTINGS_MAP.md):
 *
 *   976 ft8_slot      FT8 CQ slot: 0 auto, 1 even, 2 odd
 *   977 ft8_cq_tries  FT8 CQ tries before giving up: 0 default (5), 1..5
 *   978 wspr_off      WSPR TX offset: 0 default 1500 Hz, 1..201 = 1400..1600
 *   979 pad_j02r      reserved (0)
 *
 * Every byte reads 0 in a file saved before them, and 0 means the field's
 * own old default, so an older file (or a reset) gives each page exactly
 * what it had before. A value out of range reads as the default too: a
 * damaged byte can never give a page a value it cannot take.
 *
 * Nothing here keys the radio or changes a transmit check. FT8's slot and
 * tries, and WSPR's offset, only shape transmissions the operator starts
 * by hand on the FT8 / WSPR page, through the shared transmit path
 * (gen_tx.h / tx_guard, both bench-locked): mode_cfg_write touches only
 * 976..979 (tests/test_mode_cfg.c checks every other byte, Transmit, Max
 * TX Power and Web PTT among them, is left as it was); the tries can only
 * go DOWN from the library's 5, never above tx_guard's FT8 try limit.
 *
 * No LVGL, no VFP: host tested. mode_cfg_load / _store from the gui task;
 * settings_get/_set are safe from any task. */
#ifndef MODE_CFG_H
#define MODE_CFG_H

#include <stdint.h>
#include "settings.h"

/* FT8 CQ slot */
enum { MODE_FT8_SLOT_AUTO, MODE_FT8_SLOT_EVEN, MODE_FT8_SLOT_ODD, MODE_FT8_SLOTS };

#define MODE_FT8_TRIES_DEF  5           /* ft8_tx.c CQ_TIMES, = tx_guard's FT8 try limit */
#define MODE_FT8_TRIES_MIN  1
#define MODE_FT8_TRIES_MAX  5           /* never above tx_guard's limit */

#define MODE_WSPR_OFF_DEF   1500        /* wspr_tx.h WSPR_TX_HZ_DEF */
#define MODE_WSPR_OFF_LO    1400        /* WSPR's 200 Hz window */
#define MODE_WSPR_OFF_HI    1600

struct mode_cfg {
    int ft8_slot;                       /* MODE_FT8_SLOT_* */
    int ft8_tries;                      /* MODE_FT8_TRIES_MIN .. _MAX */
    int wspr_offset;                    /* Hz, MODE_WSPR_OFF_LO .. _HI */
};

/* @s's bytes 976..979 as the fields, every one in range */
void mode_cfg_read(const struct settings *s, struct mode_cfg *c);
/* @c into @s's bytes 976..979; nothing else in @s changes. A value out of
 * range is kept as the default (byte 0) */
void mode_cfg_write(struct settings *s, const struct mode_cfg *c);
/* the settings now, read; and @c into them (saved SETTINGS_SAVE_DELAY_MS
 * later, settings.h) */
void mode_cfg_load(struct mode_cfg *c);
void mode_cfg_store(const struct mode_cfg *c);

#endif
