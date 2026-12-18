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
 * The PC's own PTT is not a keying path here: CI-V's TX is answered NG
 * (docs/CIV.md), DTR and RTS key nothing, VOX is refused (tx_guard).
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

enum { USB_TX_END_NONE, USB_TX_END_QUIET, USB_TX_END_LOUD, USB_TX_END_NO_PROBE };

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

#endif
