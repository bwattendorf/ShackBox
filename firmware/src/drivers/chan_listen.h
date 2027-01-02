/* Is anybody on this frequency? For a transmission the radio starts by
 * itself (ARDOP's and XARA's calls, the hotspot's network calls, D-STAR's
 * auto reply): listened for before it is asked for. Pure: the caller's
 * clock and readings, integers only, no hardware (tests/test_chan_listen.c);
 * app/chan_clear.h feeds it from the radio.
 *
 * It changes nothing a hand does: the microphone, the paddle and a page's
 * own send key never ask it. It can only hold a transmission back: after a
 * FREE every check of gen_tx.h and tx_guard.h still comes.
 *
 * NOT YET CHECKED ON A RADIO: every number below is worked out from the DSP
 * program's own arithmetic (src/dsp/status.c) and tested with made-up
 * signals. docs/TX_STATUS.md has the bench steps.
 *
 * What says somebody is there, any one of them:
 *   level   the S-meter's field CHAN_OVER_DB over the noise floor tracked
 *           here, or "loud": over a level no noise reaches (the caller's);
 *           in any mode. Our DSP program measures it as the power in the
 *           receive passband over 10 ms, before the AGC and whatever SQL
 *           is set to, 5.18 units a dB (status.c)
 *   quiet   FM: the noise squelch's reading (fm_sql.h), at the level
 *           radio.channel_busy goes by
 *   call    a digital voice call being received on the air
 *   shape   chan_tone.h, where the sound goes to a modem: something
 *           stands out of the noise's even spectrum
 * For CHAN_TRIP_MS in all, what is over counting up and what is not
 * counting down a quarter as fast: a crash of static of less is nothing, a
 * syllable, a few dits, or DMR's one slot of two is somebody.
 *
 * The floor: the least of the level smoothed over CHAN_SMOOTH_MS, kept
 * through our own transmissions; it rises CHAN_RISE_MS a dB, and sixty
 * times slower under a signal, so one that stays on is not taken for the
 * noise. Gone with a retune, another mode, filter, attenuator or RF gain:
 * readings of one say nothing of the next.
 *
 * And the level falling CHAN_OVER_DB under what it has been: that was no
 * noise but a signal, there since before we came, that stopped just now.
 *
 * Readings count only CHAN_SETTLE_* after the receiver was there (rx_look.h
 * dates them: a retune done, our transmission over), none for CHAN_DEAD_MS
 * is "not known", and not known is never free.
 *
 * What it can NOT know: a station the radio does not hear; and, tuned to
 * in the middle of it, a steady signal as wide as the filter that does not
 * pause (a wide data modem's long burst), which is level and sound of
 * noise. Against that: with the floor of a frequency nearby just left
 * CHAN_DOUBT_DB lower, it listens for CHAN_DOUBT_MS, longer than such a
 * burst. Where the noise itself stands out (a birdie, a buzz from the
 * mains) it says somebody is there: CALL ANYWAY is for that. */
#ifndef CHAN_LISTEN_H
#define CHAN_LISTEN_H

#include <stdint.h>

/* 0 is "not known", so that what is never filled in is never free */
enum { CHAN_L_UNKNOWN, CHAN_L_BUSY, CHAN_L_FREE };

#define CHAN_UNITS_X100   518           /* the S-meter field's units in a dB, x 100 (status.c SM_PER_DB) */
#define CHAN_OVER_DB      6             /* over the floor. Plain noise in 2.4 kHz moves about 1 dB from one 10 ms to
                                           the next, in 250 Hz about 3: 6 is twice the voltage, a weak station */
#define CHAN_TRIP_MS      150           /* longer than a crash of static, shorter than a syllable */
#define CHAN_SMOOTH_MS    100
#define CHAN_RISE_MS      2000          /* the floor up a dB in this long */
#define CHAN_RISE_SLOW    60            /* ... this many times longer under a signal: two minutes a dB */
#define CHAN_SETTLE_SSB   500           /* ms: the AGC back after our own signal (it moves the sound's shape) */
#define CHAN_SETTLE_FM    200           /* FM and digital voice: no AGC in what is read */
#define CHAN_DEAD_MS      250           /* no reading for so long (one comes every 10 ms or so): not known */
#define CHAN_DOUBT_DB     10
#define CHAN_DOUBT_MS     6000          /* an ARDOP, VARA or Pactor data frame is at most about 5 s */
#define CHAN_DOUBT_HZ     250000        /* "nearby" */
#define CHAN_DOUBT_OLD_MS 600000u       /* ... and no older */

/* what the radio says now */
struct chan_read {
    uint32_t ms;                        /* a running count */
    int on;                             /* receiving: nothing of ours on the air, or asked for */
    uint32_t hz;                        /* the channel and the mode (RADIO_*) */
    int mode;
    uint32_t set;                       /* the filter, the preamplifier ...: any other number is another receiver */
    int settle_ms;                      /* CHAN_SETTLE_* */
    /* the S-meter's last reading, of this channel: */
    uint32_t n;                         /* its number; the same: not a new one */
    int there_ms;                       /* rx_look.h: the receiver there this long when it was measured; -1 not */
    int level;                          /* the field, 0..0x3FF; -1 none */
    int loud;                           /* 1: no noise is so strong here */
    int quiet;                          /* 1: FM's noise squelch says a carrier */
    int call;                           /* 1: a call received on the air */
};

struct chan_listen {
    uint32_t hz, set;
    int mode;
    uint8_t known, on;                  /* a place; receiving there */
    uint8_t fresh;                      /* a reading taken since it listens (read_at) */
    uint8_t busy;                       /* busy_at holds */
    uint8_t floor_ok, was_ok;
    uint32_t n, since, read_at;         /* since: receiving from here on, here */
    uint32_t heard_ms;                  /* readings without a gap, settled: this long */
    uint32_t busy_at;                   /* somebody, last */
    int over_ms4;                       /* quarter ms */
    uint32_t rise_ms;                   /* under a signal: toward the next step of the floor */
    int32_t avg, floor;                 /* 1/256 of the field's units */
    int32_t high;                       /* what it has been lately: the floor, falling a dB in CHAN_RISE_MS at most */
    int32_t was;                        /* the floor of the place before, */
    uint32_t was_at, was_hz;            /* ... left then; where it was */
};

void chan_listen_init(struct chan_listen *l);
/* often (every 10 ms or so) */
void chan_listen_step(struct chan_listen *l, const struct chan_read *r);
/* the sound's shape says somebody (chan_tone.h), or not */
void chan_listen_shape(struct chan_listen *l, uint32_t ms, int found);
/* settled: what is heard now counts */
int chan_listen_settled(const struct chan_listen *l);
/* the last @want_ms, all of them listened to: CHAN_L_* */
int chan_listen_state(const struct chan_listen *l, uint32_t ms, uint32_t want_ms);

/* ---------------- a call held until the frequency is clear */

#define CHAN_FIRST_MS     2500          /* clear this long before the first call: over a pause between words or the
                                           time a data station waits for its answer */
#define CHAN_AGAIN_MS     1000          /* before a repeat, if nobody was heard since the last: what fits with
                                           CHAN_SETTLE_SSB in the 2 s ARDOP leaves between its calls */
#define CHAN_REPEAT_MS    2500          /* a repeat is not held before this long after the last call */
#define CHAN_GIVE_UP_MS   30000u        /* held this long in all: no call */
#define CHAN_ANYWAY_MS    1000          /* somebody there, and held this long: CALL ANYWAY is offered, */
#define CHAN_ANYWAY_LATE_MS 3500        /* ... and where nobody is, but it can not be said */

enum { CHAN_W_LISTEN, CHAN_W_BUSY, CHAN_W_GO, CHAN_W_GIVE_UP };

struct chan_wait {
    uint8_t calls;                      /* one was made: the next is a repeat */
    uint8_t heard;                      /* somebody since: the long look again */
    uint8_t anyway;                     /* the operator's CALL ANYWAY, to the end of this call and its repeats */
    uint8_t going;                      /* at is a time */
    uint32_t hz, at, last, held;
    int now;                            /* the last answer, CHAN_W_* */
};

void chan_wait_begin(struct chan_wait *w);
/* may the call go out now? CHAN_W_GO; CHAN_W_LISTEN or _BUSY: ask again at
 * the next round; CHAN_W_GIVE_UP: not at all, for good. Time counts as
 * held only when the call would have gone. Another frequency starts anew */
int chan_wait_step(struct chan_wait *w, const struct chan_listen *l, uint32_t ms);
void chan_wait_sent(struct chan_wait *w, uint32_t ms);  /* a call is over, unkeyed */
void chan_wait_anyway(struct chan_wait *w);
int chan_wait_offer(const struct chan_wait *w);         /* 1: CALL ANYWAY may be offered */

/* ---------------- the readings after our own transmission (radio.c) */

/* radio.channel_busy was worked out once more from the reading before the
 * transmission, and said "clear" of a channel nobody had listened to since
 * (#308). 1 from our transmission on, until a reading measured
 * CHAN_OWN_MS after it: @tx transmitting; @reading a new one came,
 * @there_ms as chan_read's */
#define CHAN_OWN_MS 30
struct chan_own { uint8_t wait; };
int chan_own_step(struct chan_own *o, int tx, int reading, int there_ms);

#endif
