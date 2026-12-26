/* The hotspot's hand on the receiver in RF MODE AUTO (hs_tune.c): the
 * finder (hs_auto.h) with what it needs to be let near a radio somebody is
 * using. Pure: the hotspot task (hotspot.c) and the tests
 * (tests/test_hs_tune.c, test_hs_e2e.c) call it with the radio's state and
 * a request function. docs/HOTSPOT_AUTO.md.
 *
 *  - Off, or FIXED: it does nothing at all; the operator sets the
 *    frequency and mode by hand, as the hotspot has always worked.
 *  - AUTO starts: the operator's frequency and mode are kept (home), and
 *    the radio goes to SETUP's FREQ (none set: it stays where it is) and
 *    through the enabled modes between calls.
 *  - AUTO ends (LINK off, FIXED chosen, switching off, no mode possible):
 *    home again, asked up to HS_TUNE_TRIES times.
 *  - The operator takes the radio (another request, another frequency or
 *    mode): it is theirs at once. AUTO goes on only when the radio is on
 *    the hotspot's frequency in a digital voice mode and has been left
 *    alone for HS_TUNE_HAND_MS. Ended meanwhile, it goes home only from the
 *    hotspot's own frequency, when that was not the operator's before;
 *    else their own choice is the newest and stays.
 *  - A mode the radio refuses is left out of the turn.
 *  - NOTHING is asked while the radio is keyed or about to be, nor on a
 *    code plug channel; what is asked is a frequency and a mode, never a
 *    transmission. While it owns the radio (hs_tune_owned) the settings
 *    keep the operator's frequency and mode, so a power cut puts them back
 *    too. */
#ifndef HS_TUNE_H
#define HS_TUNE_H

#include <stdint.h>
#include "hs_auto.h"

#define HS_TUNE_WAIT_MS   700u          /* a request not carried out by then: refused */
#define HS_TUNE_HAND_MS 10000u          /* the operator's last touch until AUTO goes on */
#define HS_TUNE_QUIET_MS  200u          /* the radio still this long before AUTO begins */
#define HS_TUNE_SYNC_MS   600u          /* a decoder's sync keeps its mode this long */
#define HS_TUNE_TRIES       5

enum hs_tune_state {
    HST_OFF,            /* FIXED, or the hotspot off */
    HST_START,          /* AUTO asked for, the radio not ready (keyed, moving) */
    HST_CHANNEL,        /* AUTO asked for: a code plug channel, left alone */
    HST_RUN,
    HST_HAND,           /* the operator has the radio */
    HST_NONE,           /* no enabled mode the radio can take there */
    HST_BACK,           /* going home */
    HST_N
};

/* the radio as the caller sees it; modes are radio.h's RADIO_* */
struct hs_tune_in {
    int on;                             /* the hotspot runs in AUTO */
    unsigned modes;                     /* hs_core.h HSM_BIT()s enabled */
    uint32_t freq;                      /* SETUP FREQ, Hz; 0 none */
    uint32_t hz;                        /* radio.hz, radio.mode */
    int mode;
    unsigned seq;                       /* radio_want_seq: any task's requests, counted */
    int rx;                             /* the receiver is up */
    int channel;                        /* on a code plug channel (or a pick under way) */
    int keyed;                          /* transmitting, asked to, or the PTT held */
    int busy;                           /* a call either way, the hang time, Terminal ... */
    uint32_t syncs;                     /* the mode's decoder's count (scanner_found.h) */
};
struct hs_tune_ops {
    int (*mode_ok)(int mode, uint32_t hz);          /* radio_mode_ok */
    /* radio_request, unless another request came since @seq: 1 asked and
     * the count now in *@now_seq; 0 not asked */
    int (*request)(uint32_t hz, int mode, unsigned seq, unsigned *now_seq);
};

struct hs_tune {
    struct hs_auto a;
    uint8_t state;                      /* HST_* */
    uint8_t waiting;                    /* a request not seen carried out yet */
    uint8_t tries;
    uint8_t refused;                    /* HSM_BIT()s the radio did not take */
    uint8_t failed;                     /* going home because nothing was left */
    uint8_t n96;                        /* NXDN: the 9600 bit/s one (the operator's was) */
    int8_t next;                        /* HSM_* to go to at once (hs_tune_go, _heard); -1 none */
    uint32_t home_hz;
    int home_mode;
    uint32_t hz;                        /* where AUTO has the radio */
    int mode;                           /* RADIO_* */
    unsigned seq;
    uint32_t asked_ms, hand_ms, quiet_ms, sync_ms;
    uint32_t syncs;
    uint32_t steps, hands, refusals;    /* counters */
};

void hs_tune_init(struct hs_tune *t);
/* every tick */
void hs_tune_poll(struct hs_tune *t, const struct hs_tune_in *in, const struct hs_tune_ops *ops, uint32_t now);
/* 1: the radio is where the hotspot put it, so its frequency and mode are
 * not the operator's (nothing of them is saved) */
int hs_tune_owned(const struct hs_tune *t);
/* an RF call begun in HSM_* @m, or over */
void hs_tune_heard(struct hs_tune *t, int m, uint32_t now);
void hs_tune_over(struct hs_tune *t, uint32_t now);
/* a network call wants the handheld's mode @m: 1 the radio is in it and
 * settled, 0 on its way (ask again next tick), -1 it can not go there */
int hs_tune_go(struct hs_tune *t, int m, uint32_t now);
/* the mode to call the handheld in: the last one heard, else @tx_mode */
int hs_tune_tx_mode(const struct hs_tune *t, int tx_mode);

int hs_tune_hsm(int radio_mode);        /* RADIO_* -> HSM_*, -1 not a digital voice mode */
int hs_tune_radio(int hsm, int n96);    /* HSM_* -> RADIO_* */
const char *hs_tune_text(int state);    /* for the console */

#endif
