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
 *                 FT8, FT4, JT65, JT9, WSPR, RTTY's FSK, FSK Hell, SSTV, Olivia; in FM the
 *                 deviation (APRS's AFSK).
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
 * claims the path in a critical section) and asks to stop; main.c's radio
 * loop (the dsp task, which has the VFP) polls every 10 ms (gen_tx_poll),
 * the one place a transmission moves on or ends; the voc task asks for the
 * FREQ mode (gen_tx_voc_mode); the console locks and unlocks. The gui task
 * never runs an AUDIO mode's callbacks: it has no VFP context, and the
 * library's code may use the VFP and NEON registers anywhere. */
#ifndef GEN_TX_H
#define GEN_TX_H

#include <stdint.h>
#include "tx_guard.h"

/* The modes on this path; each has its own lock and arming */
enum gen_tx_kind {
    GEN_TX_FT8,
    GEN_TX_WSPR,
    GEN_TX_PSK,
    GEN_TX_RTTY,
    GEN_TX_FSKHELL,
    GEN_TX_APRS,
    GEN_TX_SWEEP,                       /* the antenna sweep (sweep_tx.c): its lock and arming only */
    GEN_TX_BBS,                         /* the packet link and BBS (pkt_link.h) */
    GEN_TX_TBEACON,                     /* the timed APRS beacon (aprs_timer.h, aprs_tx.c) */
    GEN_TX_FT4,
    GEN_TX_SSTV,
    GEN_TX_JT65,
    GEN_TX_OLIVIA,
    GEN_TX_FELD,
    GEN_TX_DTMF,
    GEN_TX_VMEM,
    GEN_TX_ARDOP,
    GEN_TX_USBAUDIO,
    GEN_TX_XARA,                        /* XARA.BIN's frames (apps/xara/xara_tx.c) */
    GEN_TX_WEBPTT,                      /* the web page's PTT (app/web_ptt.c): its bench lock only; it
                                           keys by radio_tx_ask(.., TXG_SRC_WEB), not through gen_tx */
    GEN_TX_JS8,                         /* JS8 (app/js8_tx.c): a message's frames, one a slot */
    GEN_TX_FDV,                         /* FreeDV (modes/fdv.c, VA3BPF's #71): its bench lock only; the
                                           operator's PTT keys it in FreeDV, tx_guard refuses while locked
                                           (tx_guard_fdv_locked) */
    GEN_TX_DIGI,                        /* the APRS digipeater (app/aprs_digi.c): a repeated UI frame */
    GEN_TX_JT9,                         /* JT9 (JT9.BIN, apps/weak/jt9_tx.c): one message a press */
    GEN_TX_KINDS
};

/* -- The bench switches: ONE LINE PER MODE. ALL 1 but JT9's since the release
 * candidate (Bruce, 2026-12-25: "all turned on"; JT9's transmit came after
 * it and has had no bench check): a mode starts open, and
 * the console's "gen_tx lock NAME" shuts it until the next start. The
 * bench checks below still stand as what each mode has to pass; they do
 * not hold it any more. 0: the mode starts locked
 * (refused "TX locked (bench check first)") until the USB console's
 * "gen_tx unlock NAME" (not saved, for the bench) opens it; its bench
 * check is in docs/TX_STATUS.md: on
 * the radio (low power, dummy load, the SDR: spectrum and decode). The
 * Transmit switch and everything else still hold when it is 1. */
#ifndef GEN_TX_BENCH_FT8
#define GEN_TX_BENCH_FT8  1
#endif
#ifndef GEN_TX_BENCH_WSPR
#define GEN_TX_BENCH_WSPR 1
#endif
#ifndef GEN_TX_BENCH_PSK
#define GEN_TX_BENCH_PSK  1
#endif
#ifndef GEN_TX_BENCH_RTTY
#define GEN_TX_BENCH_RTTY 1
#endif
#ifndef GEN_TX_BENCH_FSKHELL
#define GEN_TX_BENCH_FSKHELL 1
#endif
#ifndef GEN_TX_BENCH_APRS
#define GEN_TX_BENCH_APRS 1
#endif
/* the antenna sweep (app/sweep_tx.c, docs/ANTENNA_SWEEP.md): a carrier
 * per step into an antenna at up to 5 %; 1 only after its bench check
 * (dummy load, wattmeter, SDR; a mismatch; then an antenna) */
#ifndef GEN_TX_BENCH_SWEEP
#define GEN_TX_BENCH_SWEEP 1
#endif
/* the packet link and BBS (pkt_link.h): its AUTO and the operator's own
 * connections; bench check: docs/TX_STATUS.md, a second TNC */
#ifndef GEN_TX_BENCH_BBS
#define GEN_TX_BENCH_BBS 1
#endif
/* the timed APRS beacon (aprs_timer.h): bench check docs/TX_STATUS.md */
#ifndef GEN_TX_BENCH_TBEACON
#define GEN_TX_BENCH_TBEACON 1
#endif
#ifndef GEN_TX_BENCH_FT4
#define GEN_TX_BENCH_FT4  1
#endif
#ifndef GEN_TX_BENCH_SSTV
#define GEN_TX_BENCH_SSTV 1
#endif
#ifndef GEN_TX_BENCH_JT65
#define GEN_TX_BENCH_JT65 1
#endif
#ifndef GEN_TX_BENCH_OLIVIA
#define GEN_TX_BENCH_OLIVIA 1
#endif
#ifndef GEN_TX_BENCH_JS8
#define GEN_TX_BENCH_JS8 1
#endif
#ifndef GEN_TX_BENCH_FELD
#define GEN_TX_BENCH_FELD 1
#endif
#ifndef GEN_TX_BENCH_DTMF
#define GEN_TX_BENCH_DTMF 1
#endif
#ifndef GEN_TX_BENCH_VMEM
#define GEN_TX_BENCH_VMEM 1
#endif
#ifndef GEN_TX_BENCH_ARDOP
#define GEN_TX_BENCH_ARDOP 1
#endif
#ifndef GEN_TX_BENCH_USBAUDIO
#define GEN_TX_BENCH_USBAUDIO 1
#endif
#ifndef GEN_TX_BENCH_XARA
#define GEN_TX_BENCH_XARA 1
#endif
/* the web page's PTT (app/web_ptt.h, docs/WEB_PTT.md): locked, the page's
 * login is refused ({"on":0,"lk":1}) and nothing is asked; the console's
 * "gen_tx unlock webptt" (USB only) for the bench check in docs/WEB_PTT.md
 * (dummy load, 1 %, deviation and spectrum) */
#ifndef GEN_TX_BENCH_WEBPTT
#define GEN_TX_BENCH_WEBPTT 1
#endif
/* FreeDV transmit (RADIO_FDV, modes/fdv.c; codec2's modem audio through
 * the SHARC's USB modulator): locked, tx_guard_may_key refuses every
 * keying in FreeDV (TXG_LOCKED), the PTTs and the console's "tx on"
 * alike, after Transmit OFF; the console's "gen_tx unlock freedv" (USB
 * only, not saved) for Bruce's bench check (dummy load, 1 %, the SDR: a
 * second FreeDV decoder, spectrum). Transmit OFF and Max TX Power still
 * hold when it is 1 */
#ifndef GEN_TX_BENCH_FDV
#define GEN_TX_BENCH_FDV 1
#endif
/* the APRS digipeater (app/aprs_digi.c, #13): an unattended repeat of a
 * heard UI frame, only in band (6 m and up by default) and FM; locked
 * until its bench check (docs/TX_STATUS.md: a second radio decoding the
 * repeat, deviation and spectrum) */
#ifndef GEN_TX_BENCH_DIGI
#define GEN_TX_BENCH_DIGI 1
#endif
/* JT9 (JT9.BIN, apps/weak/jt9_tx.h): LOCKED, never keyed. 1 only after its
 * bench check (docs/TX_STATUS.md, JT9: dummy load, 1 %, a second receiver
 * decoding it, 49 s of duty) and the owner's word */
#ifndef GEN_TX_BENCH_JT9
#define GEN_TX_BENCH_JT9 0
#endif

enum gen_tx_carrier { GEN_TX_FREQ, GEN_TX_AUDIO, GEN_TX_PC };

#define GEN_TX_PRESS_MS   3000          /* arming: the panel touched this recently */
#define GEN_TX_REFUSED_MS 700           /* asked, not on by then: refused. The longest key-up, retuned for
                                           SPLIT or dTX: about 580 ms */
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
    /* both carriers: the signal from its start (AUDIO: main.c's radio
       loop, at the first gen_tx_poll after gen_tx_start; FREQ: the voc
       task, once keyed), and dropped (the radio loop or the voc task,
       after it is off). Only these callbacks may call the library
       (shackbox-modes is built hard-float): those tasks have the VFP, the
       gui task has not (tools/test_tx_fp.py) */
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

/* gen_tx's own refusals, numbered on from tx_guard's (TXG_WHY_N) */
enum gen_tx_why {
    GEN_TX_NOT_ARMED = TXG_WHY_N,       /* no press on the mode's key for this */
    GEN_TX_NOT_READY,                   /* the radio starting, the DSP loading or held, stock's DSP program */
    GEN_TX_BUSY,                        /* another transmission on or asked for */
    GEN_TX_NO_SOUND,                    /* AUDIO or PC: the transmit sound compiled off */
    GEN_TX_WHY_END
};
/* @why in English (the log, the console, English-only notes): tx_guard's
 * (tx_guard_why_text), or gen_tx's own; "?" for anything else. The pages
 * show the screen's words: app/gen_tx_text.h gen_tx_why_tr */
const char *gen_tx_why_text(int why);

/* -- one transmission: the gui task, or a mode's own task (the claim is
 * taken in a critical section). TXG_OK: asked for (radio.c may
 * still refuse; gen_tx_result then says GEN_TX_REFUSED); else why not,
 * nothing asked and nothing changed, in this order (@hz the dial, @mode the
 * radio's; the band plan, the class and the segments are asked about the
 * frequency it would transmit on: SPLIT, dTX and DUP counted in):
 *   TXG_TX_OFF       Transmit OFF
 *   TXG_LOCKED       the mode locked (its bench switch)
 *   GEN_TX_NOT_ARMED not armed (no press on its key)
 *   GEN_TX_NOT_READY the radio not ready (starting, the DSP loading or
 *                    held, stock's DSP program)
 *   GEN_TX_BUSY      another transmission on or asked for
 *   TXG_NO_MODE      @mode is not one of m->modes
 *   TXG_TX_FREQ      SPLIT or dTX on, and no transmit frequency from @hz
 *   TXG_OUT_OF_BAND  tx_guard_freq_src refuses it in @mode for m->src
 *   TXG_SEG_DATA     the US plan: what m->src sends has no place there
 *                    (tx_guard_seg_why; TXG_SEG_IMAGE, _VOICE, _CW too)
 *   TXG_LOCKED       the mode has no signal for its carrier
 *   GEN_TX_NO_SOUND  AUDIO with the ARM's sound compiled off */
int gen_tx_start(const struct gen_tx_mode *m, uint32_t hz, int mode);
/* -- before arming (#109 A4): what gen_tx_arm and then gen_tx_start would
 * refuse @m at @hz in @mode, without arming anything (gen_tx_arm disarms
 * every other mode: the BBS's AUTO, the APRS timer), so a press that
 * cannot send leaves them as they were. TXG_OK, or the first of
 * gen_tx_arm's answers (TXG_TX_OFF, TXG_LOCKED, TXG_NO_OPERATOR), then
 * gen_tx_start's (GEN_TX_NOT_READY, GEN_TX_BUSY, TXG_NO_MODE, TXG_TX_FREQ,
 * TXG_OUT_OF_BAND and tx_guard_freq_src's other answers, tx_guard_seg_why's,
 * TXG_LOCKED, GEN_TX_NO_SOUND), in their order. Busy counts @m's own kind's
 * transmission as none (a press during its own contact). Only reads:
 * the arming and the start check again. Any task. */
int gen_tx_check(const struct gen_tx_mode *m, uint32_t hz, int mode);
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
