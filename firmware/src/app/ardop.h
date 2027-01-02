/* ARDOP on the radio (ardop.c, docs/ARDOP.md), in the card apps ARDOP.BIN
 * and WINLINK.BIN (apps/pages.mk): one ARQ session of
 * shackbox-modes' ARDOP (shackbox_ardop.h) in a task of its own, "ardop",
 * with the VFP (the library is hard-float), made when MENU > PACKET >
 * ARDOP opens and ended when it closes (its stack back to the heap).
 *
 * The task is the library's only caller. It takes the receive audio (the
 * 16 kHz receive audio, kit_rx_audio) to 12 kHz (sstv_pic.c's resampler) for the demodulator,
 * reads the session's events, and keys each frame on the shared transmit
 * path through ardop_tx.c (gen_tx, AUDIO; the CW station ID there too).
 *
 * Only the operator's own sessions: CONNECT (a touch) calls another
 * station; this build never answers calls by itself (the library's
 * "listen" is off), so there is no automatically controlled operation
 * (47 CFR 97.221) to police. A session started so is what tx_guard's one
 * exception covers: ARDOP frames up to 240 an hour while it runs
 * (tx_guard_ardop_session), 60 otherwise.
 *
 * NOT BENCH-TESTED, AND NOT LOCKED: GEN_TX_BENCH_ARDOP is 1 since
 * 2026-12-25 (Bruce), so CONNECT transmits with Transmit ON; the bench
 * checks (docs/TX_STATUS.md, docs/ARDOP_FIRST_CONTACT.md) are still to do.
 * Nothing here has talked to a real gateway yet.
 *
 * Memory: the library's session (about 38 KB) and the two rings (16 KB of
 * receive audio, 12 KB of transmit audio) are the app's; the task's stack
 * (12 KB) from its heap while the page is open. */
#ifndef ARDOP_H
#define ARDOP_H

#include <stdint.h>

#define ARDOP_BW_DEFAULT 500            /* Hz: 200, 500, 1000 or 2000 */
#define ARDOP_TARGET_MAX 10             /* "CALL" or "CALL-SSID", as the library takes */
#define ARDOP_CLOSE_MS   20000          /* the page closed: the DISC and the ID at most this long */

/* where the session is, as the page shows it */
enum { ARDOP_OFF, ARDOP_IDLE, ARDOP_CALLING, ARDOP_CONNECTED, ARDOP_ENDING };

/* how the last session ended */
enum {
    ARDOP_END_NONE,                     /* none yet, or one is on */
    ARDOP_END_NO_ANSWER,                /* the calls used up */
    ARDOP_END_BUSY,                     /* ConRejBusy: the gateway is busy, or its channel is */
    ARDOP_END_BANDWIDTH,                /* ConRejBW: it does not take our bandwidth */
    ARDOP_END_DISC,                     /* disconnected, by either side */
    ARDOP_END_TIMED_OUT,                /* nothing heard from it for 2 minutes */
    ARDOP_END_CHANNEL,                  /* not called (or no more): the frequency never clear */
    ARDOP_END_TX,                       /* a frame refused or stopped (why), or STOP */
};

/* calling, but held: somebody may be on the frequency (ardop_tx.h) */
enum { ARDOP_WAIT_NO, ARDOP_WAIT_LISTEN, ARDOP_WAIT_BUSY };

struct ardop_status {
    int task;                           /* the task runs */
    int no_mem;                         /* the task not made: no room in the heap */
    int no_call;                        /* no usable call of our own (console: ft8 call) */
    int state;                          /* ARDOP_* */
    int lib_state;                      /* SBX_ARDOP_ST_*, -1 none */
    int bandwidth;                      /* Hz: negotiated while connected, else as asked */
    char target[ARDOP_TARGET_MAX + 1];  /* who we called */
    char remote[ARDOP_TARGET_MAX + 1];  /* who answered */
    int frames_heard;                   /* frames the demodulator decoded */
    int quality, snr_db;                /* the last one's */
    int frames_sent;                    /* asked for in this session */
    int on_air;                         /* a frame or the ID on the air */
    int in_session;                     /* tx_guard's 240-an-hour session limit on */
    int why;                            /* the last transmit refusal (TXG_*), TXG_OK none */
    int id_state;                       /* the closing ID (ardop_tx.h ARDOP_ID_*) */
    int last_event;                     /* SBX_ARDOP_EV_* */
    int end;                            /* ARDOP_END_* */
    int wait;                           /* ARDOP_WAIT_* */
    int channel;                        /* CHAN_L_* (chan_listen.h): the frequency now, calling or not */
    int may_anyway;                     /* ardop_call_anyway() may be offered */
    int speed;                          /* bits a second on the air of the data frames in use, 0 none yet */
    uint32_t rx_bytes;                  /* data received in this session */
    uint32_t lost;                      /* receive samples dropped (the task behind) */
    uint32_t stack_free;                /* bytes of the task's stack never used */
};

/* the gui task: the page opened, the task made (receiving starts). 0, or
 * -1 (no room in the heap, or the last one not ended yet) */
int ardop_open(void);
/* the gui task: the page closed. A session is ended in order (its DISC
 * and the closing ID, ARDOP_CLOSE_MS at most, then aborted), then the
 * task ends. */
void ardop_close(void);
/* the gui task, the operator's CONNECT (a touch on the panel): call
 * @target at @bw_hz. TXG_OK asked; else why not, nothing asked:
 *   TXG_TX_OFF       Transmit OFF
 *   TXG_LOCKED       the bench lock (GEN_TX_BENCH_ARDOP 0, not unlocked),
 *                    no task, no call of our own or one too long to ID,
 *                    a session already running, a bad @target or @bw_hz
 *   TXG_BUDGET       too few frames left in the hour to end a session in order
 *   TXG_NO_OPERATOR  no touch on the panel just now */
int ardop_connect(const char *target, int bw_hz);
/* the gui task, the operator's CALL ANYWAY (a touch) while the call is held
 * (ardop_status.may_anyway): this CONNECT's calls go out, the frequency
 * clear or not. TXG_OK, or a refusal as ardop_connect's */
int ardop_call_anyway(void);
/* the gui task: DISCONNECT, an orderly end (DISC, then the closing ID) */
void ardop_disconnect(void);
/* the gui task: STOP, at once: no more frames, no ID (the page asks the
 * operator to identify) */
void ardop_abort(void);
void ardop_status(struct ardop_status *out);    /* any task */
/* any task: the task still runs. After ardop_close(): the session's DISC and
 * its closing ID go out first, ARDOP_CLOSE_MS at most; an app that goes back
 * to ShackBox waits for it (app_kit.h card_busy) */
int ardop_busy(void);
/* any task: CONNECT still locked by GEN_TX_BENCH_ARDOP (not unlocked from the console) */
int ardop_locked(void);

/* The session's data as a byte stream for another module (Winlink's B2F,
 * wl_run.c): attached (two ARDOP_DATA_RING rings from the heap) before
 * or after the operator's CONNECT; what the other station sends comes
 * out of ardop_data_read, and ardop_data_write's bytes go to the library
 * (sbx_ardop_send) while the session is connected, so they go on the air
 * only as the session's own frames, through ardop_tx.c and every one of
 * its locks (Transmit, GEN_TX_BENCH_ARDOP, tx_guard). Nothing
 * here keys or connects by itself. Any task, one user at a time. */
#define ARDOP_DATA_RING 4096
enum { ARDOP_LINK_WAIT, ARDOP_LINK_UP, ARDOP_LINK_ENDED };
int ardop_data_attach(void);            /* 0, or -1 (attached already, no heap) */
void ardop_data_detach(void);           /* its rings back to the heap */
int ardop_data_read(uint8_t *out, int cap);
int ardop_data_write(const uint8_t *d, int n);  /* taken: 0 unless the session is up */
/* ARDOP_LINK_*: waiting for the session, connected, or over (the session
 * ended, failed, or the page closed: the stream is over for good); *@idle
 * 1 when nothing written is waiting or unacknowledged */
int ardop_data_link(int *idle);

/* the radio task: a 16 kHz sample of the receive audio */
void ardop_rx_sample(int16_t s);

/* the console: "ardop" (its state) */
int ardop_cmd(int argc, char **argv);

#endif
