/* The scans' eye (SCAN and SCANNER): is there something on this channel?
 * Said from the DSP's own readings as soon as one is certain, so an empty
 * channel is left at once. The fixed times of scan.h and scanner.h stay
 * the longest a channel without a signal is waited on, and are all there
 * is where the readings cannot say:
 *   - no readings (stock's DSP program in FM, the status words off);
 *   - the squelch open whatever comes in: FM and AM with SQL 0, AM with
 *     SQL below its middle where the DSP's program has no carrier reading
 *     for it (#288), the digital voice modes;
 *   - SSB, CW and the rest: a signal there comes and goes by itself;
 *   - the LO not locked, or the DSP's words not coming.
 * Receive only: it says what was heard, and tunes nothing. Pure logic
 * (tests/test_scan_fast.c).
 *
 * A reading counts once the receiver was on the channel (rx_look.h) for
 * the time below when the DSP was asked for it. What is in that time:
 *   - the sub-CPU takes the frequency, its LO and the FPGA's receiver
 *     move: some ms (docs/ic705/SUBCPU.md 5: passes of at most 2.4 ms,
 *     200 us for the LO's calibration). NOT measured on a radio;
 *   - the DSP's averages forget the channel before: FM's noise reading
 *     10 ms (dsp/nfm.c K_NQ), AM's carrier reading some 30 ms and its
 *     S-meter's 50 ms (dsp/am.c K_SQ, K_COH), FM's S-meter 100 ms
 *     (dsp/nfm.c K_SM).
 * The console's "scan time" measures the two together
 * (docs/SCANNER.md, "How fast it scans").
 *
 * Each such reading says EMPTY, a SIGNAL, or neither. SCAN_EMPTY_N of
 * EMPTY and nothing else since the tune: on. Anything else: the channel
 * gets its full time, as before. A signal is one after SCAN_SIGNAL_N
 * readings of it running, with the squelch open. */
#ifndef SCAN_LOOK_H
#define SCAN_LOOK_H

#include <stdint.h>
#include "rx_look.h"

/* to be set from the radio ("scan time"); wide until then */
#define SCAN_FM_MS      40              /* FM: a reading counts from here */
#define SCAN_AM_MS      75              /* AM, its carrier reading and its S-meter */
#define SCAN_JUMP_MS    60              /* more, after another band or mode (relays, filters, the DSP's start) */
#define SCAN_EMPTY_N    2               /* readings running that must say EMPTY */
/* from the code */
#define SCAN_SIGNAL_N   2               /* ... a signal, before it is called one */
#define SCAN_FM_S_MS    120             /* FM's S-meter (SQL at 50 % and up) counts from here */
#define SCAN_FM_EMPTY   3               /* FM's noise, AM's carrier reading, 0.5 dB: an empty channel's is 3 at most (fm_sql.h) */
#define SCAN_S_NEAR     16              /* the S-meter's field: 3 dB under SQL's level may yet be a signal */
#define SCAN_LONG_MS    600             /* listened to so long at the most: TSQL, DTCS: a carrier, for its tone
                                           (the DSP's 160 ms window, a reading in 40 ms, the gate's 150 ms);
                                           and a channel whose readings are late, none counting yet */
#define SCAN_TONE_FROM_MS 300           /* TSQL, DTCS: open sooner, it is the channel before's tone (the same
                                           window, and the gate's 200 ms to shut) */
#define SCAN_OLD_MS     250             /* a reading this old says nothing of now */

/* what the squelch goes by, at a poll */
struct scan_sql {
    int sql;                            /* radio.sql */
    int tone;                           /* TSQL or DTCS: the squelch opens on a tone */
    int s_over, s_near;                 /* the S-meter over SQL's level; over, or SCAN_S_NEAR under it */
};

enum { SCAN_LOOK_NONE, SCAN_LOOK_EMPTY, SCAN_LOOK_SIGNAL, SCAN_LOOK_NEITHER };

struct scan_look {
    uint32_t hz;                        /* the channel looked at */
    int mode;
    uint32_t n, at;                     /* the last reading taken; when one last said something */
    int last;                           /* what it said */
    int empty, signal;                  /* how many running */
    int seen;                           /* one since the tune was not EMPTY */
    int tone, there;                    /* ... with a tone asked; its there_ms */
};

/* is the squelch open whatever comes in, as @sql is set (@quiet: radio_sql_reading(@mode)),
 * so that a scan stays on an empty channel: the pages say so (#286) */
int scan_look_sql_open(int mode, int sql, int quiet);
/* what a reading says by itself, however soon after the tune:
 * SCAN_LOOK_*, SCAN_LOOK_NEITHER; NONE if it cannot say */
int scan_look_says(const struct radio_look *r, const struct scan_sql *q);
/* a tune asked: the look begins */
void scan_look_begin(struct scan_look *l, uint32_t hz, int mode);
/* every poll, before the scan's own: the last reading (the same one again
 * counts once), what the squelch goes by */
void scan_look_feed(struct scan_look *l, uint32_t now_ms, const struct radio_look *r, const struct scan_sql *q);
/* may the channel be left: nothing on it */
int scan_look_empty(const struct scan_look *l);
/* a signal, sure: no need to wait for the receiver to settle. Never with
 * a tone asked: its gate may still be open from the channel before */
int scan_look_signal(const struct scan_look *l);
/* the readings of just now say there is nothing, or are not of this
 * channel yet: a squelch open is the channel before's, closing (fm_sql.h: 150 ms) */
int scan_look_stale_open(const struct scan_look *l, uint32_t now_ms);
/* how long to listen for the squelch, @ms or more: SCAN_LONG_MS for a
 * carrier whose tone is not there yet, or while no reading counts yet */
uint32_t scan_look_dwell(const struct scan_look *l, uint32_t now_ms, uint32_t ms);

/* The screen while a scan goes from channel to channel. Each channel
 * changes nearly all of it: the spectrum, the waterfall, the frequencies
 * under them, the large digits, the meter. They are drawn in the gui task,
 * and the radio task, which brings the readings, waits for that [HW
 * 2027-01-01: 30 readings a second, and the DSP's stream read 91 to 120 ms
 * late several times a second]. So they are drawn now and then only, and
 * at once when the scan stops on a signal or ends.
 * 1: draw it now. @hopping: a scan runs and is on no signal; @every ms then */
#define SCAN_DRAW_MS 450                /* the scope: every fifth of the 100 ms ticks */
#define SCAN_TEXT_MS 150                /* the frequency, the meter, the keys: every other */
struct scan_draw {
    uint32_t at;                        /* drawn last */
    int held;                           /* @at is good */
};
int scan_draw_due(struct scan_draw *d, int hopping, uint32_t now_ms, uint32_t every);

/* counted since the start, for the console's "scan rate" */
struct scan_look_count {
    uint32_t polls;                     /* scan_look_feed(): the gui task's turns */
    uint32_t tuned, early, full, heard; /* channels: asked for; left early; left at the full time; a signal on */
    uint32_t gui_ms, gui_most;          /* the gui task's loops while a scan runs, less their waits: in all, the longest */
};
extern struct scan_look_count scan_look_count;

#endif
