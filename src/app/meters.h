/* The METER and SWR pages' arithmetic (meters.c), without the screen or
 * the radio: a reading as a position along its bar, as figures, a peak
 * held a while, and what is known of the last transmission's SWR.
 *
 * The readings come from the backend, in its units (radio.h, charger.h):
 * the S-meter in dB over S9 (radio_smeter_db), Po in mW, the reflection
 * as |G| x 1023 and SWR x 10, ALC in % of its scale, volts and amps in
 * mV and mA. -1 (or METERS_S_NONE) is "not known": its bar stays dark
 * and its figures read "--". */
#ifndef METERS_H
#define METERS_H

#include <stdint.h>

#define METERS_FULL     1000            /* a bar's positions: 0..METERS_FULL */
#define METERS_S_NONE   (-1000)         /* no S-meter reading (as UI_METER_S_NONE) */
/* radio_tx_gamma() reads 0 at or under this FORL: too little power to say */
#define METERS_FORL_MIN 20
#define METERS_HOLD_MS  1000            /* a peak stays this long ... */
#define METERS_FALL_MS  1               /* ... then falls a position each this many ms */

/* positions 0..METERS_FULL; -1 for a reading not known */
int meters_s_pos(int db);               /* S1 0 .. S9 550 .. +60 dB 1000, as the main meter */
int meters_po_pos(int mw);              /* 0..10 W */
int meters_swr_pos(int g);              /* |G| x 1023 on stock's SWR scale: 1.5 200, 2 333, 3 500 */
int meters_pct_pos(int pct);            /* ALC: 0..100 % */
int meters_vd_pos(int mv);              /* 5..15 V, as the main meter's VD */
int meters_amp_pos(int ma);             /* 0..4 A, as the main meter's ID */

/* figures, into @out (@size bytes); @out back */
const char *meters_s_text(char *out, int size, int db);            /* "S7", "S9+20", "--" */
/* @milli thousandths with @decimals (1 or 2) figures after the point and
 * @unit: "1.15 W", "8.1 V"; "--" when negative */
const char *meters_milli_text(char *out, int size, int milli, int decimals, const char *unit);
const char *meters_swr_text(char *out, int size, int swr_x10);      /* "1.3", ">9.9", "--" */
const char *meters_pct_text(char *out, int size, int pct);          /* "40%", "--" */

/* A peak, held METERS_HOLD_MS, then falling to the reading */
struct meters_peak {
    int pos;                            /* -1 none */
    uint32_t at;                        /* when it was reached, ms */
};
void meters_peak_reset(struct meters_peak *p);
/* a new position @pos (-1 not known) at @now_ms; the peak to draw back */
int meters_peak_feed(struct meters_peak *p, int pos, uint32_t now_ms);

/* What the last transmission's SWR can say */
enum meters_last {
    METERS_LAST_NONE,                   /* none since the radio was switched on */
    METERS_LAST_LIVE,                   /* transmitting now */
    METERS_LAST_LOW,                    /* too little power to read it */
    METERS_LAST_NOCAL,                  /* no SWR calibration for its band */
    METERS_LAST_OK,                     /* @gamma is it */
};
/* @on transmitting; @hz where the last one was (0: none yet); @forl its
 * forward reading; @gamma radio_tx_gamma() of it (-1 no calibration) */
enum meters_last meters_last(int on, uint32_t hz, int forl, int gamma);

/* The S-meter field over a while, for the console's "smeter S" (ui_cmd.c):
 * how many readings, the least, the most and the sum. Negative readings
 * (no status word yet) are left out. */
struct meters_stat {
    int n, min, max;
    int64_t sum;
};
void meters_stat_reset(struct meters_stat *s);
void meters_stat_feed(struct meters_stat *s, int v);
int meters_stat_avg(const struct meters_stat *s);  /* rounded; -1 with no reading */

/* @hz's place across a graph @w wide from @lo to @hi Hz; -1 outside */
int meters_graph_x(uint32_t hz, uint32_t lo, uint32_t hi, int w);

#endif
