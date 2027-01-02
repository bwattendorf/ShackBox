/* FM's noise squelch (ShackBox, #116): the decision alone, from our
 * SHARC program's quieting reading (src/dsp/nfm.c nfm_quiet(), sent in
 * the S-meter's status word, dsp/armlink.h), so it runs under the host
 * tests (tests/test_fm_sql.c). radio.c's squelch() asks it in FM.
 *
 * Stock's FM: SQL up to 30 % always open, 30..50 % a noise squelch, from
 * 50 % up the S-meter squelch with the tightest noise test as well
 * (docs/ic705/DSP.md, "FM squelch"). Before this, ShackBox had only the
 * S-meter squelch (stock's WFM rule) in FM: always open below 50 %.
 * Here, with our program:
 *   SQL 0            open (as before)
 *   SQL 1 .. 126     (to 49 %) the noise squelch: open once the reading
 *                    is at the threshold or above in FM_SQL_OPEN_N polls
 *                    running; the threshold from FM_SQL_T_LO (2 dB of
 *                    quieting, at 1) to FM_SQL_T_HI (10 dB, at 126) in a
 *                    straight line; closed once it is more than
 *                    FM_SQL_HYST (3 dB) under the threshold for
 *                    FM_SQL_HANG_MS (150 ms) running; at SQL 1 to 11 %
 *                    (1..28) once it is under FM_SQL_SHUT_LEAST (1 dB)
 *                    so long, where 3 dB under is 0.5 dB, 0 or less
 *   SQL 127 .. 255   (50 % up) the noise test at FM_SQL_T_HI, and the
 *                    S-meter squelch too (radio.c), as stock
 * No reading (stock's SHARC program, or not FM: @quiet -1): open, the
 * S-meter squelch alone above 50 % as before.
 *
 * Measured on the host (nfm.c on synthetic FM, a 1 kHz tone at 3 kHz
 * deviation, FIL1; the reading in dB): an empty channel 0 (at most 1 dB
 * over 1 s); C/N 6 dB (SINAD about 7 dB) 7.6; C/N 8 dB (SINAD about 20)
 * 10.5; a strong signal at 5 kHz deviation 13 dB for a 3 kHz tone (the
 * channel filter's distortion above 6 kHz), 16.5 at 2.1 kHz, 30 and more
 * from 1.2 kHz down. So the tightest threshold, 10 dB, opens on about
 * 20 dB SINAD, and a strong station's speech never takes the reading
 * under its 7 dB closing point.
 *
 * TSQL (tone squelch, the ctcss branch) is ANDed with this in radio.c's
 * squelch(), where it says so. Any task; one state per receiver. */
#ifndef FM_SQL_H
#define FM_SQL_H

#include <stdint.h>

#define FM_SQL_T_LO 4                   /* the reading's units (0.5 dB) at SQL 1: 2 dB */
#define FM_SQL_T_HI 20                  /* ... at SQL 126 and up: 10 dB */
#define FM_SQL_HYST 6                   /* 3 dB */
/* The least closing point (#294): at 0 it never closed again on an empty
 * channel, and at 1 late, as the noise reads 0 to 1 but for 1 to 5 % of the
 * polls (the narrow filters read higher). It is the one FM_BUSY_SQL has
 * had all along, so "somebody on the channel" is never clear where SQL 0
 * says busy. The weakest signal that opens it holds it, but for SQL 1 % in
 * the two narrow filters and 2 to 5 % in the narrowest: there it opens by
 * chance, on signals under the noise (C/N about -6 dB in the filter), and
 * such a one may close it again; 3 dB stronger it holds
 * (tests/test_fm_sql.c, simulated) */
#define FM_SQL_SHUT_LEAST 2
#define FM_SQL_OPEN_N 2                 /* polls (about 10 ms each) at the threshold to open */
#define FM_SQL_HANG_MS 150              /* under the closing point this long to close */

struct fm_sql {
    uint8_t open;                       /* the noise test passes */
    uint8_t above;                      /* polls in a row at the threshold, while closed */
    uint16_t below_ms;                  /* ms in a row under the closing point, while open */
    uint8_t live;                       /* a reading was judged since the last reset */
};

/* the opening threshold for @sql (0..255), in the reading's units; 0 for
 * SQL 0 (none) */
int fm_sql_threshold(int sql);

/* One poll: @sql 0..255, @quiet the reading 0..255 or -1 none, @dt_ms
 * since the last poll. 1 the noise test passes (open), 0 closed. */
int fm_sql_step(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms);

/* Is somebody on the channel (#238)? For what waits for a clear one before
 * it sends (packet, the APRS timer, the digipeater), whatever SQL is set
 * to: with SQL 0 the squelch is open on plain noise and says nothing.
 * @carrier the noise test at FM_BUSY_SQL (4 dB of quieting: a weak signal,
 * well over an empty channel's 1 dB); @quiet the reading, -1 none: then
 * the open squelch alone counts, as before. An open squelch with SQL set
 * counts too. */
#define FM_BUSY_SQL 32
int fm_sql_busy(int quiet, int carrier, int sql, int squelch_open);

/* AM's carrier squelch (#288): the same decision, from our SHARC program's
 * carrier reading (src/dsp/am.c am_carrier()) in place of FM's quieting.
 * Before, AM had the S-meter squelch alone: open on everything below 50 %,
 * and on an empty channel's noise to about 60 %.
 *
 * The reading c is how evenly the phase goes on, 0..255 for 0..1. With
 * noise of power N and a carrier C in the receive filter it is the square
 * of a Rice variable's mean unit vector,
 *   sqrt(pi r) / 2 x exp(-r / 2) x (I0(r / 2) + I1(r / 2)),  r = C / N.
 * am_sql_quiet() turns that round into (C + N) / N, 0.5 dB a unit, so that
 * the two modes have one scale and one set of thresholds: an empty channel
 * 0 to 3, a carrier as strong as the noise 6, 10 dB over it 20,
 * AM_SQL_MOST and no more above (c is all but 1 there). Under 6 dB it
 * reads up to 1 dB high: am.c leaves the weak moments out.
 * The thresholds, the hysteresis, the polls and the hang are FM's; the
 * closing point is over AM_SQL_EMPTY at least (FM: FM_SQL_SHUT_LEAST), so
 * it never stays open on an empty channel.
 * The same fm_sql state; no reading (-1) is open, as fm_sql_step(). */
#define AM_SQL_MOST 30
#define AM_SQL_EMPTY 3                  /* an empty channel reads this at the most */
int am_sql_quiet(int c);                /* @c 0..255, or -1 none: -1 */
int am_sql_step(struct fm_sql *s, int sql, int quiet, uint32_t dt_ms);
/* Is somebody on the channel, in AM? What waits for a clear channel before
 * it sends went by the squelch as it was before the carrier test: by the
 * S-meter alone, below 50 % never clear (@s_over: below 50 %, or the
 * S-meter over SQL's level). That stays, and a carrier (am_sql_step() at
 * FM_BUSY_SQL) is somebody too. So never clear where it was not before */
int am_sql_busy(int s_over, int quiet, int carrier);

/* open, as at the start or a new frequency; the first reading after it
 * decides at once (an empty channel closes without the hang) */
void fm_sql_reset(struct fm_sql *s);

#endif
