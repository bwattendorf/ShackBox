/* P25 TRUNK (P25TRUNK.BIN): the run side of the P25 Phase 1 trunk-follow
 * card app. RECEIVE ONLY: it tunes the radio to a control channel, reads
 * its trunking messages through the follower engine (app/p25_trunk.h, the
 * library crates/p25trunk), follows the talk groups the operator chose to
 * their voice channel and back, and never keys or transmits. Encrypted
 * calls (a grant's protected bit) are shown and skipped, never decoded;
 * the US cellular bands and any frequency the receiver cannot reach are
 * refused (the kit's can-tune gate). Phase 2 (TDMA) grants are shown, not
 * followed (the half-rate vocoder and live superframe sync are a bench
 * step; see include/shackbox_p25p2.h).
 *
 * Every talk, control and voice channel is tuned on the kit's 12.5 kHz
 * discriminator path (apps/kit/kit_radio.h KIT_DISC_12K5); the follower
 * reads the C4FM off that discriminator (apps/kit/kit_disc.h). While the
 * listener is set every keying is refused (tx_guard TXG_RX_PAGE). This
 * build shows the system and who is talking; hearing the decoded P25 voice
 * (the radio's own P25 receiver) is a bench step, noted in the app's docs.
 *
 * The config is the operator's own card file, \SHACKBOX\CONFIG\TRUNK.CSV
 * (app/p25_trunk.h: CC/TG/NAC/UNLISTED/SET lines, plus NAME,<tg>,<text>
 * which this app reads for talk group names). No frequencies, talk groups
 * or names are shipped. It is read only; nothing is written back. */
#ifndef P25T_RUN_H
#define P25T_RUN_H

#include <stdint.h>
#include "shackbox_p25t.h"

#define P25T_EV_N      12               /* recent events kept for the screen */
#define P25T_RT_LOCK   16               /* talk groups locked out at run time (RAM only) */
#define P25T_NAMES     64               /* talk group names read from TRUNK.CSV */
#define P25T_NAME      20               /* a name's bytes kept */

/* what the screen reads (a snapshot, under a critical section) */
struct p25t_view {
    struct sbx_p25t_status st;          /* the follower's state and counters */
    uint32_t refused;                   /* grants the kit's can-tune refused (out of reach) */
    uint32_t lost;                      /* discriminator samples dropped (the ring full) */
    uint32_t samples;                   /* samples fed */
    uint32_t last_sample_ms;            /* when the last batch came (for "no signal") */
    uint16_t hold_tg;                   /* follow only this talk group, 0 none */
    uint16_t lock[P25T_RT_LOCK];        /* locked out at run time */
    int n_lock;
    struct sbx_p25t_event ev[P25T_EV_N];/* a ring, [head-1 & mask] the newest */
    uint32_t ev_head;
    uint32_t seq;                       /* bumps on any change, for the redraw gate */
    uint8_t listening;                  /* the listener is set */
};

/* the config as read from the card, for the screen */
struct p25t_summary {
    int found;                          /* TRUNK.CSV was on the card */
    int n_cc, n_tg;                     /* control channels and talk groups kept */
    int unlisted;                       /* follow talk groups not in the list */
    uint16_t nac;                       /* 0 any */
    int rows, bad;                      /* lines that named something, of them skipped */
    int err;                            /* a card error reading it (errors.h), 0 none */
    int n_names;                        /* NAME lines read */
};

/* app_def hooks (apps/kit/app_kit.h) */
void p25t_run_start(void);              /* the discriminator task */
void p25t_run_card_ready(void);         /* read TRUNK.CSV (the remote task) */
void p25t_run_card_poll(void);          /* a reload asked for */
void p25t_run_leaving(void);            /* stop listening, the radio let go */

/* the page */
int p25t_run_listen(int on);            /* set/drop the listener (0, never refused) */
void p25t_run_view(struct p25t_view *v);
void p25t_run_summary(struct p25t_summary *s);
const char *p25t_run_name(uint16_t tg); /* a talk group's name, "" if none */

/* the keys (set a request the discriminator task acts on) */
void p25t_run_hold(void);               /* lock to / release the active call's talk group */
void p25t_run_lock(void);               /* lock out the active/last talk group */
void p25t_run_clear(void);              /* clear the run-time locks, hold and the event list */
void p25t_run_reload(void);             /* read TRUNK.CSV again */

#endif
