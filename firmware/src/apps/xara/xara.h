/* XARA in its own app (XARA.BIN, docs/XARA_APP.md): one VARA-compatible ARQ
 * session of shackbox-modes' XARA port (shackbox_xara.h sbx_xara_*, x0rro's
 * XARA, MIT) in a task of its own, "xara", with the VFP (the library is
 * hard-float). HF only for now (500, 2300 or 2750 Hz wide, USB); FM is
 * not wired.
 *
 * The task is the library's only caller. It lends the library the app's
 * RAM (app_kit_spans: about 7 MB in three spans, the heap a station needs,
 * sbx_xara_heap_need), takes the receive audio (the DSP's 16 kHz feed,
 * the radio kit's kit_rx_audio) to 12 kHz (the
 * resampler sstv_pic.c has) in blocks of XARA_BLK, and runs the modem on
 * them: the samples are its clock (while a frame of ours is on the air,
 * the task's own 10 ms: the modem hears silence).
 *
 * Only the operator's own sessions: CONNECT (a touch) calls another
 * station; the library's "listen" is off, so this build never answers a
 * call by itself (no automatically controlled operation, 47 CFR 97.221).
 *
 * Transmit: xara_tx.c, on gen_tx, locked (GEN_TX_BENCH_XARA 0 and
 * TX_AUDIO_ARM_ENABLED 0): until both are 1, CONNECT is refused and the
 * app receives only. Receiving needs neither.
 *
 * The data: a file queue on the card (xara_q.h) and the console. */
#ifndef XARA_H
#define XARA_H

#include <stdint.h>

#define XARA_RATE     12000             /* the modem's audio, Hz */
#define XARA_BLK      120               /* 10 ms of it a call */
#define XARA_CALL_MAX 10                /* "CALL" or "CALL-SSID" */
#define XARA_MODE_DEFAULT 2300

/* where the session is, as the screen shows it */
enum { XARA_OFF, XARA_NO_HEAP, XARA_IDLE, XARA_CALLING, XARA_CONNECTED, XARA_ENDING, XARA_BENCH };

/* calling, but held: somebody may be on the frequency (xara_tx.h) */
enum { XARA_WAIT_NO, XARA_WAIT_LISTEN, XARA_WAIT_BUSY };

struct xara_status {
    int task;                           /* the task runs */
    int state;                          /* XARA_* */
    int lib_state;                      /* SBX_XARA_ST_*, -1 none */
    int mode;                           /* 500, 2300, 2750 */
    int no_call;                        /* no usable call of our own (console: ft8 call) */
    char call[XARA_CALL_MAX + 1];       /* ours */
    char target[XARA_CALL_MAX + 1];     /* who we called */
    char remote[XARA_CALL_MAX + 1];     /* who answered */
    int level;                          /* speed level */
    int snr_db10;                       /* the last S/N report, 0.1 dB */
    uint32_t rx_frames;                 /* data frames decoded */
    uint32_t rx_bytes, tx_bytes;        /* in this session: received, acknowledged */
    int tx_pending;                     /* bytes sent, not yet acknowledged */
    int ptt;                            /* the modem wants to transmit */
    int on_air;                         /* xara_tx: keyed or asked */
    int why;                            /* the last transmit refusal (TXG_*), TXG_OK none */
    int wait;                           /* XARA_WAIT_* */
    int may_anyway;                     /* xara_call_anyway() may be offered */
    int no_channel;                     /* the last session: not called, the frequency never clear */
    int locked;                         /* the bench lock (GEN_TX_BENCH_XARA) still on */
    int last_event;                     /* SBX_XARA_EV_* */
    uint32_t lost;                      /* receive samples dropped (the task behind) */
    uint32_t heap_size, heap_used, heap_peak;   /* the library's lent heap */
    uint32_t stack_free;                /* bytes of the task's stack never used */
    uint32_t ms_per_s;                  /* the receiver's time per second of audio, the last second */
};

/* before the scheduler: the task (and the heap lent from it) */
void xara_start(void);
/* the radio task: a 16 kHz sample of the receive audio */
void xara_rx_sample(int16_t s);
/* the gui task, the operator's CONNECT (a touch): call @target at @mode
 * Hz. TXG_OK asked; else why not (tx_guard.h TXG_*), nothing asked:
 *   TXG_TX_OFF       Transmit OFF
 *   TXG_LOCKED       the bench lock, no heap, no call of our own, a
 *                    session already, a bad @target or @mode
 *   TXG_NO_OPERATOR  no touch on the panel just now */
int xara_connect(const char *target, int mode);
/* the gui task, the operator's CALL ANYWAY (a touch) while the call is held
 * (xara_status.may_anyway): this CONNECT's calls go out, the frequency
 * clear or not. TXG_OK, or a refusal as xara_connect's */
int xara_call_anyway(void);
/* any task: DISCONNECT, in order */
void xara_disconnect(void);
/* any task: STOP, at once (the library aborted, nothing more keyed) */
void xara_stop(void);
/* the mode the next CONNECT uses (500, 2300, 2750): 0, or -1 bad */
int xara_set_mode(int mode);
/* any task: a copy of the status */
void xara_get(struct xara_status *s);
/* the remote task, going back to ShackBox: the session ended at once */
void xara_leaving(void);

/* data: the session's bytes, any task (the queue and the console) */
int xara_send(const uint8_t *p, int n);    /* bytes taken */
int xara_read(uint8_t *p, int max);        /* bytes received, not yet read */

/* the receive-only timing (docs/XARA_APP.md, console "xara bench"): @seconds
 * of noise (xara_bench_noise from XARA_BENCH_SEED) through a receiving
 * station at @mode Hz, as fast as it goes, in the xara task; the time a
 * second of audio took. Not during a session. 0 asked, -1 refused. */
#define XARA_BENCH_SEED  2463534242u
#define XARA_BENCH_MAX_S 600
struct xara_bench_result {
    int asked, done, ok;
    int mode, seconds;
    uint32_t audio_ms, cpu_ms, ms_per_s;
    uint32_t heap_peak;
};
int xara_bench(int mode, int seconds);
void xara_bench_get(struct xara_bench_result *b);
/* the noise: xorshift32 in *@x, 12 bits about 0 */
void xara_bench_noise(uint32_t *x, int16_t *out, int n);

/* checks, for the screen and the console: "CALL" or "CALL-SSID" made
 * upper case into @out (0, else -1); 500, 2300 or 2750 (1, else 0) */
int xara_call_ok(const char *s, char *out);
int xara_mode_ok(int mode);

#endif
