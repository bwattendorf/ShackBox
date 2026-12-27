/* The packet link in the firmware (pkt_link.c): shackbox-modes' AX.25
 * connected-mode link (include/shackbox_ax25.h, already linked with the
 * APRS modem: its state, about 4.4 kB, is in APP.BIN's .data whether used
 * or not) run in the aprs task, its frames sent on the shared transmit
 * path (gen_tx.h, FREQ, in FM: the APRS beacon's Bell 202 AFSK as FM
 * deviation) and heard on the APRS receive path (aprs_rx.h: the BBS's
 * monitor). Two uses, one link at a time:
 *
 *   - the BBS answering by itself (automatic control, FCC 97.221): only
 *     with AUTO ON (the BBS page, OFF at every start and whenever
 *     Transmit goes OFF or the BBS's arming is lost), the dial inside
 *     tx_guard's 97.221 segments (6 m and up) and pkt_auto.h's limits; a
 *     caller gets the BBS's commands (bbs_cmd.h) on the mailbox kept on
 *     the card (bbs.h);
 *   - the operator's own connection (attended): CONNECT on the BBS page's
 *     TERM view, the lines typed sent with SEND, BYE; held by tx_guard
 *     alone (Transmit ON, the band plan, the BBS source's rule, the
 *     watchdog), wherever packet is allowed.
 *
 * NOT BENCH-TESTED. Locked by GEN_TX_BENCH_BBS (gen_tx.h) until the bench
 * check against a second TNC (docs/TX_STATUS.md); "gen_tx unlock bbs" on
 * the USB console unlocks it for that check (not saved).
 *
 * How a transmission goes: the link has a frame (sbx_ax25_has_tx) and may
 * send now (AUTO's checks, or the operator's connection, Transmit ON,
 * armed); the channel is clear (pkt_csma.h: the squelch closed, no frame
 * heard for 300 ms, p-persistence on 100 ms slots); then gen_tx_start in
 * FM with TXG_SRC_BBS's limits and PKT_ASK_S. Once keyed the voc task
 * runs the library's modulator; between frames it waits, sending the
 * carrier, while the aprs task moves the link's next frame into the
 * modulator (sbx_aprs_tx_pending: the library is the aprs task's; the voc
 * task never calls it while waiting, the aprs task never touches the
 * modulator while the voc task runs it). TXDELAY PKT_TXDELAY flags before
 * the first frame, PKT_TXDELAY_NEXT before each next; at most
 * PKT_FRAMES_MAX frames and PKT_ASK_S - 1 seconds a transmission.
 *
 * The link's call: the BBS's (My Call and the BBS SSID) only while it may
 * answer or the operator connects; else PKT_DEAF_CALL, a call no station
 * has (ITU gives no amateur prefix starting with Q), so that nothing is
 * addressed to it and the link never answers (shackbox_ax25.h has no way
 * to stop it answering a connect with DM otherwise).
 *
 * Who calls what: the aprs task pkt_link_poll (every 100 ms),
 * pkt_link_fast (every 20 ms) and pkt_link_frame (each frame heard, from
 * the BBS's hook, bbs.c); the gui task the rest; the voc task the mode. */
#ifndef PKT_LINK_H
#define PKT_LINK_H

#include <stdint.h>
#include "pkt_auto.h"

#define PKT_ASK_S        6              /* a transmission at most (TXG_SRC_BBS's key-down is 10) */
#define PKT_FRAMES_MAX   (PKT_WINDOW + 2)    /* frames a transmission */
#define PKT_TXDELAY      45             /* flags before the first frame: 300 ms */
#define PKT_TXDELAY_NEXT 8              /* before each next: 53 ms */
#define PKT_DEV_HZ       3000           /* the tones' peak deviation */
#define PKT_N2           4              /* the link's retries (TXG_SRC_BBS's tries are 5) */
#define PKT_T1_MS        6000           /* the link's wait for an answer (1200 Bd) */
#define PKT_T3_MS        120000         /* the link's keep-alive */
#define PKT_DEAF_CALL    "Q0DEAF"
#define PKT_HOLD_MS      5000           /* a start refused: the next try no sooner */
#define PKT_CLOSE_MS     30000          /* closing: the goodbye's time */
#define PKT_OUT          2048           /* the BBS's text waiting for the link */
#define PKT_TERM_LINES   8              /* the TERM view's lines */
#define PKT_TERM_W       64
#define PKT_LINE         80             /* a line the operator sends */

enum { PKT_NONE, PKT_AUTO, PKT_HAND, PKT_DATA };  /* who has the link */

/* Winlink over packet (wl_run.c): a raw byte stream over the same AX.25
 * connected mode, the operator's own OUTGOING connection to a packet RMS
 * gateway. The B2F bytes flow through the aprs task (the only task that
 * may call the library); another task (the Winlink remote task) attaches
 * the stream, asks to connect, then reads and writes it. One owner at a
 * time: it is refused while the BBS has the link (AUTO or the TERM
 * connection), and the BBS is refused while it is in use. It keys through
 * the very same path as the BBS and the TERM connection (gen_tx,
 * TXG_SRC_BBS, GEN_TX_BENCH_BBS): bench-locked until that bench check,
 * and started only by the operator's CONNECT on the Winlink page. */
#define PKT_DATA_RING   2048            /* a power of two; the stream's two rings */
enum { PKT_DATA_WAIT, PKT_DATA_UP, PKT_DATA_ENDED };

struct pkt_snap {
    uint32_t seq;
    uint8_t auto_on;                    /* AUTO ON */
    uint8_t locked;                     /* the bench switch (gen_tx_locked) */
    uint8_t kind;                       /* PKT_NONE, PKT_AUTO, PKT_HAND */
    uint8_t state;                      /* sbx_ax25_state: 0 down, 1 connecting, 2 up, 3 closing */
    uint8_t on_air;                     /* a transmission asked or on */
    int16_t why;                        /* pkt_auto_may_answer's now (pkt_auto_text) */
    char call[10];                      /* the link's call now ("" before the first poll) */
    char peer[10];
    uint8_t conns;                      /* answered this hour */
    uint8_t conns_max;                  /* the limits in force (pkt_cfg.h) */
    uint16_t air_max_s;
    uint32_t air_ms;                    /* AUTO's keyed time this hour */
    uint32_t sent;                      /* transmissions made */
    int n_term;
    char term[PKT_TERM_LINES][PKT_TERM_W + 1];    /* oldest first */
};

/* -- the gui task (the BBS page) */
/* AUTO ON (a touch on the panel just now, Transmit ON, unlocked: TXG_OK,
 * else why not: TXG_TX_OFF, TXG_LOCKED, TXG_NO_OPERATOR) or OFF (TXG_OK) */
int pkt_link_auto(int on);
/* the operator's connection to @peer ("K1ABC-1"): TXG_OK asked, else why
 * not (also TXG_LOCKED: a bad call, no BBS call, the link in use) */
int pkt_link_connect(const char *peer);
int pkt_link_send(const char *line);    /* a line to the far end: 0, or -1 (none, one waiting) */
void pkt_link_bye(void);                /* the operator's connection ended */
/* the Winlink byte stream (wl_run.c), called by its remote task only:
 * attach the rings (from the heap), connect to @peer, read and write the
 * stream, then detach. attach: 0, or -1 (in use, or no heap). connect:
 * TXG_OK asked (then the aprs task calls the library), else why not
 * (TXG_TX_OFF, TXG_LOCKED: a bad call, no BBS call, the link in use, or
 * not attached). link: PKT_DATA_* and, through @idle, whether nothing of
 * ours is waiting or unacknowledged. */
int  pkt_link_data_attach(void);
void pkt_link_data_detach(void);
int  pkt_link_data_connect(const char *peer);
void pkt_link_data_bye(void);
int  pkt_link_data_read(uint8_t *out, int cap);
int  pkt_link_data_write(const uint8_t *d, int n);
int  pkt_link_data_link(int *idle);
void pkt_link_snap(struct pkt_snap *out);
/* AUTO's limits (pkt_cfg.h), any task but the aprs task's: item @i to @v,
 * 0, or -1 refused (out of its range, nothing changed); in force at the
 * next poll (frame and window when the link is next down), and kept on
 * the card at the card task's next turn */
int pkt_link_cfg_set(int i, long v);
void pkt_link_cfg_get(struct pkt_cfg *out);     /* in force or about to be */
/* the card task: the file read at start (pkt_cfg_decode's, the defaults
 * if bad), taken unless a change made since waits to be written; and a
 * change to write: 1 and @out (then it is not dirty), 0 none */
void pkt_link_cfg_loaded(const struct pkt_cfg *c);
int pkt_link_cfg_dirty(struct pkt_cfg *out);
/* the console's "bbs": AUTO's state and limits (each with its range);
 * "bbs set NAME VALUE" sets one (the USB console only, as "gen_tx
 * unlock"; out of range: refused, said) */
int pkt_link_cmd(int argc, char **argv);
uint32_t pkt_link_seq(void);

/* -- the aprs task */
void pkt_link_poll(void);
void pkt_link_fast(void);
void pkt_link_frame(const char *tnc2, int len);   /* no library call here */

#endif
