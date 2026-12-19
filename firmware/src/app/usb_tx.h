/* The PC's sound on the air (usb_tx.c, docs/USB_AUDIO.md): what a program
 * on the PC (VARA, WSJT-X and the like) plays into the radio's own USB
 * sound card (the PCM2901, the SHARC's transmit source 3) sent as the
 * transmit audio, on the shared path (gen_tx.h, carrier GEN_TX_PC: the
 * SHARC takes the sound from the codec, nothing is fed by the ARM).
 *
 * NOT BENCH-TESTED, AND LOCKED. It cannot transmit in this build: the
 * transmit source is chosen through radio_tx_audio_source, which is
 * compiled off with the ARM's sound (radio.h TX_AUDIO_ARM_ENABLED 0)
 * until src/dsp/TX_AUDIO.md's bench checks pass; gen_tx refuses every PC
 * start until then. After that it is still locked by
 * GEN_TX_BENCH_USBAUDIO (gen_tx.h) until its own bench check
 * (docs/TX_STATUS.md).
 *
 * Keyed only by the operator: one touch of TRANSMIT on its page (MENU >
 * DIGITAL > PC TX), with Transmit ON, is one transmission, USB or LSB
 * (the SHARC's SSB limiter and the transmitter's ALC hold the level),
 * TXG_SRC_USBAUDIO's limits (31 s a key-up, 60 an hour, the watchdog).
 *
 * CAT PTT (Bruce, 2026-12-18: the PC may key through CAT PTT for PC TX
 * only; VARA keys a frame at a time): CAT on the page (an operator's
 * touch, as TX's: Transmit ON, the bench lock, a hand on the panel) arms
 * PC TX and lets the PC's PTT (CI-V 1C 00 01 / 00 on the USB CI-V port,
 * civ.c) start and end transmissions exactly as TX would start one:
 * gen_tx_start, so Transmit ON, the power cap, the band plan, the SWR
 * trip, the watchdog and TXG_SRC_USBAUDIO's limits all hold. Refused
 * whenever CAT is not on (the page not open, CAT OFF, STOP, another mode
 * armed since, something else on the air) and while the bench lock or the
 * transmit source is compiled off (both today). CAT ON also starts
 * tx_guard's PC TX session (tx_guard_pctx_session: Bruce's exception, up
 * to 240 key-ups an hour with no touch a frame); CAT OFF, STOP, the page
 * closing, Transmit OFF and the USB link going end it, and outside it
 * TXG_SRC_USBAUDIO's own 5 tries and 60 an hour hold. PTT off ends it at once
 * (gen_tx_stop); so does the USB link going (the CI-V port no longer set
 * up: USB_TX_END_LINK), and the PC going quiet, as for TX. DTR and RTS
 * still key nothing, VOX is still refused (tx_guard). Every other CI-V
 * transmit command stays NG (docs/CIV.md).
 *
 * The level is watched while it is on (the DSP's probe of the transmit
 * source, radio_src_stream; scope_rx.h scope_probe_sample): it ends when
 * the PC goes quiet (USB_TX_QUIET_MS under USB_TX_QUIET after
 * USB_TX_START_MS), when the PC's sound is at full scale for USB_TX_LOUD_MS
 * (turn the PC's level down), and when no probe samples come (the level
 * cannot be watched: USB_TX_NO_PROBE_MS). */
#ifndef USB_TX_H
#define USB_TX_H

#include <stdint.h>

#define USB_TX_ASK_S       30           /* the longest transmission */
#define USB_TX_START_MS    1500         /* quiet allowed this long at the start */
#define USB_TX_QUIET       300          /* a 10 ms block's peak under this: quiet */
#define USB_TX_QUIET_MS    600          /* quiet this long: the PC stopped, over */
#define USB_TX_LOUD        32000        /* a block's peak at or over this: at full scale */
#define USB_TX_LOUD_MS     300          /* at full scale this long: ended, too loud */
#define USB_TX_NO_PROBE_MS 300          /* no probe sample this long: ended */
#define USB_TX_BLOCK       480          /* 10 ms of the probe's 48 kHz */

enum { USB_TX_END_NONE, USB_TX_END_QUIET, USB_TX_END_LOUD, USB_TX_END_NO_PROBE, USB_TX_END_LINK };

/* the gui task, TRANSMIT: the PC's sound on the air now. TXG_OK asked;
 * else why not, nothing asked: TXG_TX_OFF (first), TXG_LOCKED (the bench
 * lock; the transmit source compiled off; something else on the air),
 * TXG_NO_OPERATOR, TXG_NO_MODE (USB or LSB only), TXG_OUT_OF_BAND */
int usb_tx_key(void);
/* the gui task, often while its page is open: the arming let go once a
 * transmission is over. USB_TX_END_* of the last one that ended, once */
int usb_tx_poll(void);
void usb_tx_stop(void);                 /* STOP, or the page closed */
int usb_tx_busy(void);                  /* asked or on the air */
int usb_tx_locked(void);                /* its bench switch (or the console) still locks it */
int usb_tx_peak(void);                  /* the last 10 ms block's peak, 0 when not watched */

/* the radio task: a 48 kHz sample of the DSP's probe */
void usb_tx_probe_sample(int16_t s);

/* CAT PTT (above). The gui task, the page's CAT key: @on 1: TXG_OK and
 * the PC's PTT may key PC TX until CAT OFF, STOP or the page closing; else
 * why not (as usb_tx_key: Transmit OFF first, the lock, no touch, busy),
 * nothing changed. @on 0: CAT off, PC TX disarmed (a transmission ends at
 * gen_tx's next poll); TXG_OK. */
int usb_tx_cat_allow(int on);
int usb_tx_cat_allowed(void);           /* CAT on, and PC TX still armed */
/* The remote task (civ.c, CI-V 1C 00 01 / 00): @ptt 1: 0 asked (radio.c
 * may still refuse it: tx_guard's note), -1 refused, nothing asked; @ptt
 * 0: a CAT transmission ended at once; 0 if CAT is on or one was on, else
 * -1 (nothing to do). */
int usb_tx_cat_ptt(int ptt);

#endif
