/* MENU > FIELD > EMERGENCY, the logic apart from the screen and the
 * card (emg.c), so the host tests check it (tests/test_emg.c):
 *
 *   - the optional quick-press start (SET > Function > Emergency Key): the
 *     setting's byte, and the CALL key's edges to shackbox-modes' detector
 *     (shackbox_emergency.h sbx_emg_key);
 *   - the confirm screen: CANCEL unless CONFIRM is touched, a CONFIRM in
 *     its first second ignored, closed by itself after 10 s;
 *   - what entering changes (the backlight dimmed, the screen saver on)
 *     and what leaving puts back (the backlight, the screen saver, the
 *     frequency and mode the page found);
 *   - the net list file's bytes to the library (a size cap first), a net's
 *     mode as the radio's, the error as a line for the screen;
 *   - the battery: the operator's voltage table (EMBATT.CSV) to a level,
 *     and the library's estimate as a line;
 *   - the time a log entry gets: the GPS's, or the last GPS time carried
 *     on by the radio's tick count.
 *
 * Emergency mode never transmits: nothing here keys, asks for transmit or
 * changes a transmit setting (tools/test_tx_paths.py checks). Docs:
 * docs/EMERGENCY_MODE.md. */
#ifndef EMG_H
#define EMG_H

#include <stdint.h>
#include "gps.h"
#include "shackbox_emergency.h"

/* ---- SET > Function > Emergency Key: settings.h emg_key */
#define EMG_KEY_OFF     0               /* the default; every older file reads 0 */
#define EMG_KEY_CALL5   1               /* CALL pressed quickly 5 times */
#define EMG_KEY_CALL4   2               /* ... 4 times */
int emg_key_of(uint8_t code);           /* the key (enum key), KEY_NONE when OFF or not valid */
int emg_presses_of(uint8_t code);       /* 4 or 5; 0 when OFF */
uint8_t emg_key_next(uint8_t code);     /* OFF -> CALL x5 -> CALL x4 -> OFF */

/* the quick presses: the settings' code they were set up for */
struct emg_trig {
    uint32_t down_ms;                   /* the trigger key's last going down */
    uint32_t last_ms;                   /* the last time given to the detector */
    uint8_t code;                       /* the detector set up for this code */
    uint8_t ready;                      /* sbx_emg_init done for it */
};
/* a press whose going down and up come at the same ms (the console's and
 * the web page's "key", or both read in one pass of the GUI task) is given
 * to the detector as this long; the times it is given never go back */
#define EMG_PRESS_MIN   20
/* key @key going down (@down 1) or up at @t_ms, with the setting @code:
 *   1  the presses are complete: open the confirm screen
 *   0  the trigger key, taken (not passed on: its own "not yet" note
 *      would come with each press)
 *  -1  not the trigger key (or OFF): pass it on as ever */
int emg_trig_key(struct emg_trig *t, uint8_t code, int key, int down, uint32_t t_ms);

/* ---- the confirm screen */
#define EMG_CONFIRM_MS  10000           /* unanswered: cancelled */
#define EMG_ARM_MS      1000            /* a CONFIRM sooner is ignored */
struct emg_confirm {
    uint32_t opened;                    /* ms */
    uint8_t open;
};
void emg_confirm_open(struct emg_confirm *c, uint32_t now);
/* 1 once it has timed out (and is closed), else 0 */
int emg_confirm_tick(struct emg_confirm *c, uint32_t now);
/* CONFIRM touched: 0 go (closed), -1 not open, -2 too soon (still open),
 * -3 timed out (closed) */
int emg_confirm_yes(struct emg_confirm *c, uint32_t now);
void emg_confirm_cancel(struct emg_confirm *c);
int emg_confirm_secs(const struct emg_confirm *c, uint32_t now);  /* seconds left, rounded up */

/* ---- entering and leaving */
#define EMG_DIM_PCT     15              /* the backlight in emergency mode, % */
#define EMG_SAVER_MIN   15              /* the screen saver, minutes, when it was OFF or longer */
struct emg_look {                       /* display.h's two, as the page found them */
    int backlight;                      /* DISPLAY_AUTO or 0..100 */
    int saver_min;                      /* 0 OFF, 15, 30, 60 */
};
struct emg_saved {
    struct emg_look look;
    uint32_t hz;                        /* the frequency and mode before the first tune */
    int mode;
    uint8_t on;                         /* entered */
    uint8_t tuned;                      /* hz and mode hold what to go back to */
};
/* entering, with the screen as it is (@now): kept in @s, and what to set
 * into *@set (dimmer only: a fixed backlight already lower stays) */
void emg_enter(struct emg_saved *s, const struct emg_look *now, struct emg_look *set);
/* the page tunes for the first time: the radio as it was (@hz, @mode) */
void emg_tuning(struct emg_saved *s, uint32_t hz, int mode);
/* leaving: 0 nothing to put back (never entered); else bit 1 the look
 * (*@look), bit 2 the frequency and mode (*@hz, *@mode). Once. */
#define EMG_BACK_LOOK  1
#define EMG_BACK_RADIO 2
int emg_leave(struct emg_saved *s, struct emg_look *look, uint32_t *hz, int *mode);

/* ---- the net list */
#define EMG_NETS_MAX    8192u           /* a bigger EMNETS.CSV is not read (32 nets of 160 bytes fit) */
#define EMG_E_TOO_BIG   100             /* error kinds of our own, after the library's */
#define EMG_E_NO_FILE   101
#define EMG_E_NO_CARD   102
#define EMG_E_CARD      103
/* the file's @n bytes to the library: nets (0..32), or -1 with *@err
 * (the library's, or EMG_E_TOO_BIG with line 0); the list empty then */
int emg_nets_load(const uint8_t *data, uint32_t n, struct sbx_emg_error *err);

/* The library's net list and net log (about 12.6 KB) live in an area lent
 * from the heap while emergency mode is on (sbx_emg_work_*, the *_in
 * functions), not in its statics: emg_ui.c takes it at CONFIRM and gives
 * it back when the page closes. With none attached the *_in calls refuse
 * (SBX_EMG_BAD_WORK) and emg_nets_load says -1.
 *   size: bytes to take; attach: 0, or -1 (mem NULL or refused: not
 *   attached, the caller frees it); detach: the area marked unused, for
 *   vPortFree (0 if none); work: the area, or 0. */
uint32_t emg_work_size(void);
int emg_work_attach(void *mem);
void *emg_work_detach(void);
void *emg_work(void);
/* a net's mode (the library's code) as RADIO_*, -1 none the radio has */
int emg_radio_mode(uint8_t code);
/* "EMNETS.CSV line 3, field 2: bad frequency" into @out */
void emg_net_error_text(char *out, int size, const struct sbx_emg_error *err);
/* a net as a row: "ARES VHF  146.940000 FM T100.0 -0.600" */
void emg_net_row(char *out, int size, const struct sbx_emg_net *n);

/* ---- the battery */
#define EMG_CURVE_MAX   16              /* points in EMBATT.CSV */
#define EMG_BATT_MAX    1024u           /* a bigger EMBATT.CSV is not read */
struct emg_curve {
    uint16_t mv[EMG_CURVE_MAX];         /* rising */
    uint16_t pm[EMG_CURVE_MAX];         /* per mille, not falling */
    int n;
};
/* EMBATT.CSV: "mv,percent" lines (# comments, blank lines and a first
 * line "mv,percent" skipped), at least 2 points, the volts rising, the
 * percent not falling. Points, or -line of the first bad line (the curve
 * empty then). */
int emg_curve_parse(struct emg_curve *c, const char *text, uint32_t n);
/* @mv as a level, per mille (clamped to the table's ends); -1 no table */
int emg_curve_level(const struct emg_curve *c, int mv);
/* the library's answer (sbx_emg_batt_estimate) as a line; @table 0: no
 * EMBATT.CSV, so no estimate */
void emg_batt_text(char *out, int size, int table, int answer, uint32_t minutes);

/* ---- the time of a log entry */
/* UTC into *@date (YYYYMMDD) and *@time (HHMMSS): 0 the GPS's (current),
 * 1 its last time carried on by @now (ms, gps.rmc_ms's clock), -1 none
 * since the start */
int emg_stamp(const struct gps_state *g, uint32_t now, uint32_t *date, uint32_t *time);

#endif
