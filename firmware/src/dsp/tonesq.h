/* ShackBox's tone squelch on the SHARC (tonesq.c): CTCSS and DCS on FM's
   transmit and receive, and the 1750 Hz tone burst. The algorithms are
   ported from ShackBox's own library crate crates/tonesq (MIT, a cloud
   session's, PC-tested there on synthetic audio: docs/cloud/tone-sq.md);
   the C here follows it step by step, the same thresholds, at the
   SHARC's fixed 48 kHz.

   The ARM's word, 5C cc cc cc (ShackBox's number: stock's start-up words
   and upstream's program have no 5C; tools/test_dsp_words.py checks no
   other handler takes it). The ARM sends it when the tone settings
   change and again after a mode change (drivers/radio.c tone_send); it
   sets up the next transmission and the receive decoder, it keys
   nothing:

       bits 23..22  the transmitted signal: 0 none, 1 CTCSS, 2 DCS
       bit  21      receive: CTCSS decoder on
       bit  20      receive: DCS decoder on (for the code in bits 9..0)
       bit  19      the 1750 Hz tone burst, while set (and transmitting)
       bits 17..12  the sub-audible deviation in 25 Hz steps; 0 the
                    mode's default (TSQ_DEV_FM, TSQ_DEV_FMN)
       bits 11..0   CTCSS: the tone, tenths of a hertz (TSQ_DHZ_MIN ..
                    TSQ_DHZ_MAX, else no tone)
                    DCS: bit 9 inverted, bits 8..0 the code (023 octal
                    is DCS 023)

   Transmit: only in FM and FM-N, only on the microphone's sound (never
   the ARM's sound, the data modes: APRS, packet, the hotspot's FM; nor
   the digital voice modes, which have their own transmitter), only
   inside a transmission the ARM's tx_guard already let start: the tone
   adds to the FM's phase after the speech's 3 kHz low-pass (no
   pre-emphasis), phase continuous from the transmission's first sample.
   A setting changed during a transmission takes effect at the next one,
   except the burst, which follows bit 19 at once.

   Receive: from FM's discriminator (nfm.c, before its audio low-pass and
   de-emphasis, and so before nfm_voice's 300 Hz speech high-pass), only
   while the word asks for a decoder (no cycles spent otherwise). What
   was found goes to the ARM in its own status word (status.c, integ
   2026-12-23: the S-meter's word 1C keeps bit 14 and bits 7..0 for FM's
   noise squelch reading, #116):
       2C 00 rr rr   type 2 (it ends a frame, as VOX's 2A), tag C; sent
                     only while a decoder is on, in place of every
                     TSQ_POLL_EVERY-th S-meter answer (never the
                     version's, the debug's, BK-IN's or COMP's); stock's
                     program never sends type 2 with tag C (its type 2 is
                     the COMP meter, 20 mm 00 00), and the ARM reads it
                     only from our program. bits 14..0, 0 when nothing:
       bit 14 0, CTCSS: bits 5..0 the tone's index in tsq_ctcss_dhz + 1
                (0 none), bit 6 a reverse burst seen (the tone shut for
                300 ms)
       bit 14 1, DCS: bit 13 the code is there, bit 12 the turn-off
                code seen (shut for a word), bits 9..0 the code asked for
   The ARM times the squelch from these (drivers/tone_sql.c): this side
   only says what it hears now. */

#ifndef TONESQ_H
#define TONESQ_H

#define TSQ_WORD 0x5C           /* the word's number (top byte) */
#define TSQ_TX_NONE 0
#define TSQ_TX_CTCSS 1
#define TSQ_TX_DCS 2
#define TSQ_RX_CTCSS (1 << 21)
#define TSQ_RX_DCS (1 << 20)
#define TSQ_BURST (1 << 19)
#define TSQ_DHZ_MIN 600         /* 60.0 Hz */
#define TSQ_DHZ_MAX 3000        /* 300.0 Hz */
#define TSQ_DEV_FM 600.0f       /* the sub-audible deviation, Hz: FM */
#define TSQ_DEV_FMN 350.0f      /* FM-N */
#define TSQ_BURST_DEV_FM 3500.0f        /* the 1750 Hz burst: 70 % of FM's 5 kHz */
#define TSQ_BURST_DEV_FMN 1750.0f       /* and of FM-N's 2.5 kHz */
#define TSQ_CTCSS_N 50

extern const int tsq_ctcss_dhz[TSQ_CTCSS_N];    /* the 50 tones, tenths of a hertz */

void tsq_word(int w);
/* once, at the program's start (main.c, before the frames run): DCS's
   Golay table */
void tsq_start(void);

/* transmit: at a transmission's start, its modulator's mode (rx.h) and
   whether its sound is the ARM's (the data modes: no tone) */
void tsq_tx_start(int mode, int data);
/* every FM sample of it: the tone's (or code's, or burst's) phase step,
   turns, to add to the carrier's */
float tsq_tx_turns(void);

/* receive: FM's discriminator, 1 = 5 kHz, a sample a frame */
void tsq_rx_reset(void);
void tsq_rx(float v);
int tsq_reading(void);          /* bits 14..0 of the reading's word */
/* the reading's word for the ARM's poll: 1 and *@w with a decoder on,
   every TSQ_POLL_EVERY-th call; 0 otherwise (status.c) */
#define TSQ_READING_WORD 0x2C000000
#define TSQ_POLL_EVERY 4
int tsq_poll(int *w);

/* the DCS stream for @code (bits 8..0) and polarity, bit 0 sent first */
int tsq_dcs_word(int code, int inverted);

#endif
