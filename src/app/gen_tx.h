/* The shared path for program-made transmissions (gen_tx.c): a mode
 * supplies the signal, gen_tx keys the transmitter for it, feeds it, and
 * lets go. docs/TX_STATUS.md has the design and the bench checks.
 *
 * NOT BENCH-TESTED. Nothing that uses it has been on the air.
 *
 * Two carriers:
 *   GEN_TX_FREQ   the digital modes' modulator (radio.c radio_tx_digital,
 *                 the SHARC's 74 word): the mode gives the transmitter's
 *                 frequency, LINK_TX_PER samples at 24 kHz per call (Q15
 *                 of 4000 Hz), as a struct dv_mode's tx_sample; the voc
 *                 task runs it (gen_tx_voc_mode). One tone at a time:
 *                 FT8, WSPR, RTTY's FSK.
 *   GEN_TX_AUDIO  the ARM's sound (the SHARC's transmit source 4,
 *                 radio_tx_audio_source/feed) in place of the microphone:
 *                 the mode gives 12 kHz audio; gen_tx interpolates it to
 *                 48 kHz and feeds it about GEN_TX_AHEAD_MS ahead, with
 *                 lead_ms of silence first and tail_ms after. Off at
 *                 compile time (radio.h TX_AUDIO_ARM_ENABLED 0) until
 *                 checks pass: until then
 *                 every AUDIO start is refused, nothing asked.
 *   GEN_TX_PC     the PC's sound through the radio's USB sound card (the
 *                 SHARC's transmit source 3, radio_tx_audio_source): the
 *                 ARM feeds nothing; the mode's live() says, every poll
 *                 while keyed, whether it goes on (app/usb_tx.c watches the
 *                 level). Chosen through the same switch, so off at
 *                 compile time with AUDIO.
 *
 * Nothing transmits by itself. A mode must be armed by the operator's
 * touch (gen_tx_arm, from a key on its page) before it may start, and
 * every start asks radio.c by radio_tx_ask(ask_s, src) only, so the
 * Transmit switch, Max TX Power, the band plan, the region hold, the SWR
 * trip, the time-out timer, the source's own limits (tx_guard_rules) and
 * the automatic-transmit watchdog all hold, as for every other path.
 *
 * Who calls what: the gui task arms; the gui task or a mode's own task
 * starts (a page's key, a mode's slot timer, ARDOP's task: gen_tx_start
 * claims the path in a critical section) and asks to stop; main.c's radio loop polls every 10 ms
 * (gen_tx_poll), the one place a transmission moves on or ends; the voc
 * task asks for the FREQ mode (gen_tx_voc_mode); the console locks and
 * unlocks. */
#ifndef GEN_TX_H
#define GEN_TX_H

#include <stdint.h>

/* The modes on this path; each has its own lock and arming */
enum gen_tx_kind {
    GEN_TX_FT8,
    GEN_TX_WSPR,
    GEN_TX_PSK,
    GEN_TX_RTTY,
    GEN_TX_FELD,
    GEN_TX_DTMF,
    GEN_TX_VMEM,
    GEN_TX_ARDOP,
    GEN_TX_USBAUDIO,
    GEN_TX_XARA,                        /* XARA.BIN's frames (apps/xara/xara_tx.c) */
    GEN_TX_KINDS
};

/* -- The bench switches: ONE LINE PER MODE. 0: the mode is locked
 * (refused "TX locked (bench check first)") unless the USB console's
 * "gen_tx unlock NAME" (not saved, for the bench) unlocked it. Set 1
 * only after that mode's bench check in docs/TX_STATUS.md has passed on
 * the radio (low power, dummy load, the SDR: spectrum and decode). The
 * Transmit switch and everything else still hold when it is 1. */
#ifndef GEN_TX_BENCH_FT8
#define GEN_TX_BENCH_FT8  0
#endif
#ifndef GEN_TX_BENCH_WSPR
#define GEN_TX_BENCH_WSPR 0
#endif
#ifndef GEN_TX_BENCH_PSK
#define GEN_TX_BENCH_PSK  0
#endif
#ifndef GEN_TX_BENCH_RTTY
#define GEN_TX_BENCH_RTTY 0
#endif
#ifndef GEN_TX_BENCH_FELD
#define GEN_TX_BENCH_FELD 0
#endif
#ifndef GEN_TX_BENCH_DTMF
#define GEN_TX_BENCH_DTMF 0
#endif
#ifndef GEN_TX_BENCH_VMEM
#define GEN_TX_BENCH_VMEM 0
#endif
#ifndef GEN_TX_BENCH_ARDOP
#define GEN_TX_BENCH_ARDOP 0
#endif
#ifndef GEN_TX_BENCH_USBAUDIO
#define GEN_TX_BENCH_USBAUDIO 0
#endif
#ifndef GEN_TX_BENCH_XARA
#define GEN_TX_BENCH_XARA 0
#endif

enum gen_tx_carrier { GEN_TX_FREQ, GEN_TX_AUDIO, GEN_TX_PC };

#define GEN_TX_PRESS_MS   3000          /* arming: the panel touched this recently */
#define GEN_TX_REFUSED_MS 500           /* asked, not on by then: refused */
#define GEN_TX_AHEAD_MS   40            /* AUDIO: fed this far ahead of the SHARC */
#define GEN_TX_RATE       12000         /* AUDIO: the modes' rate */
#define GEN_TX_UP         4             /* .. to 48 kHz */

struct gen_tx_mode {
    const char *name;                   /* "WSPR": the log and the notes */
    uint8_t kind;                       /* enum gen_tx_kind */
    uint8_t src;                        /* tx_guard.h TXG_SRC_*: whose limits */
    uint8_t carrier;                    /* enum gen_tx_carrier */
    uint16_t modes;                     /* the radio modes it may use: bit (1 << RADIO_x) */
    uint16_t ask_s;                     /* radio_tx_ask()'s seconds: the most one may last */
    uint16_t lead_ms, tail_ms;          /* AUDIO: silence before and after the signal */
    /* both carriers: the signal from its start (gui task for AUDIO, the
       voc task for FREQ), and dropped (any task, after it is off) */
    void (*start)(void);
    void (*stop)(void);
    /* FREQ: as struct dv_mode's tx_sample (LINK_TX_PER out); 0 once all
       is out */
    int (*freq)(int16_t mic, int16_t *out);
    /* AUDIO: up to @n samples at GEN_TX_RATE into @out, signed 16-bit;
       fewer than @n only at its end */
    int (*audio)(int16_t *out, int n);
    /* PC: the radio task, every poll while keyed: 1 goes on, 0 ends it */
    int (*live)(void);
};

/* -- the locks (any task reads; the console sets) */
/* 1: @kind is locked (its bench switch 0 and not unlocked); unknown: 1 */
int gen_tx_locked(int kind);
/* "gen_tx unlock|lock NAME": @on 1 unlocks (the USB console only, @local
 * 1, tx_guard_console_ok), 0 locks (from anywhere; disarms it, and stops
 * it if it is transmitting). 0 done, -1 refused. Not saved. */
int gen_tx_unlock(int kind, int on, int local);
const char *gen_tx_kind_name(int kind);
int gen_tx_kind_of(const char *name);   /* -1 none */

/* -- arming: the gui task, from the operator's key on the mode's page.
 * TXG_OK, or why not (nothing armed):
 *   TXG_TX_OFF       SET > Function > Transmit is OFF (checked first)
 *   TXG_LOCKED       the mode is locked (bench switch)
 *   TXG_NO_OPERATOR  the panel was not touched in the last GEN_TX_PRESS_MS
 * Arming one mode disarms the others. Disarming (any task) ends a
 * transmission of that mode at the next poll. */
int gen_tx_arm(int kind);
void gen_tx_disarm(int kind);
int gen_tx_armed(int kind);

/* -- one transmission: the gui task, or a mode's own task (the claim is
 * taken in a critical section). TXG_OK: asked for (radio.c may
 * still refuse; gen_tx_result then says GEN_TX_REFUSED); else why not,
 * nothing asked and nothing changed:
 *   TXG_TX_OFF       Transmit OFF (first)
 *   TXG_LOCKED       the mode locked, or not armed, or the radio not
 *                    ready (starting, the DSP loading or held, stock's
 *                    DSP program), or another transmission on or asked
 *                    for, or AUDIO with the ARM's sound compiled off
 *   TXG_NO_MODE      @mode is not one of m->modes
 *   TXG_OUT_OF_BAND  tx_guard_freq refuses @hz in @mode */
int gen_tx_start(const struct gen_tx_mode *m, uint32_t hz, int mode);
/* main.c's radio loop, every 10 ms (AUDIO needs one at least every 20 ms) */
void gen_tx_poll(void);
/* any task: end it at the next poll (the operator's stop, the page closing) */
void gen_tx_stop(void);

enum gen_tx_state { GEN_TX_IDLE, GEN_TX_ASKED, GEN_TX_ON, GEN_TX_ENDING };
enum gen_tx_result {
    GEN_TX_NONE,                        /* none yet */
    GEN_TX_DONE,                        /* the signal sent, the transmitter let go */
    GEN_TX_REFUSED,                     /* radio.c refused (tx_guard's note says why) */
    GEN_TX_CUT,                         /* radio.c cut it (SWR, TOT, the key-down limit) */
    GEN_TX_STOPPED                      /* stopped: the operator, Transmit OFF, too long, the lock */
};
int gen_tx_state(void);
int gen_tx_result(void);                /* the last transmission's */
const struct gen_tx_mode *gen_tx_now(void);     /* the mode transmitting or asked; 0 none */

/* -- the voc task: the mode to run while keyed for a FREQ mode, 0 none.
 * Its tx_start and tx_stop are the mode's start and stop, its tx_sample
 * the mode's freq. */
struct dv_mode;
const struct dv_mode *gen_tx_voc_mode(void);

/* -- AUDIO's interpolator, 12 to 48 kHz (also for the tests) */
#define GEN_TX_FIR_N 48
struct gen_tx_up {
    int16_t hist[GEN_TX_FIR_N / GEN_TX_UP];
};
void gen_tx_up_init(struct gen_tx_up *u);
/* @n samples at 12 kHz in, 4 @n at 48 kHz out */
void gen_tx_up4(struct gen_tx_up *u, const int16_t *in, int n, int16_t *out);

/* the console: "gen_tx [unlock|lock NAME]" */
int gen_tx_cmd(int argc, char **argv);

#endif
