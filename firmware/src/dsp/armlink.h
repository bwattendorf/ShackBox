/* The digital voice modes (armlink.c): their protocols and vocoders run
   on the ARM (src/modes); the SHARC is only their modem's front end, and
   changes the rates.

   Receiving: the channel's FM discriminator (as dvfront.c's: 5 units a
   Hz), low-passed and decimated to the receive rate, a sample a word to
   the ARM. Transmitting: the transmit audio decimated to the audio rate
   the same way, to the ARM; the ARM's frequency, at the transmit rate,
   interpolated to 48 kHz for tx.c's FM.

   The rates, 48000 / k for k = 1..6 (48, 24, 16, 12, 9.6, 8 kHz), are
   the ARM's choice for its mode: the word 73 rr mm tt (ours), rr the
   receive k, mm the transmit audio's, tt the transmitter's; 0 none.

   The words, in SSIF3's slot 0 to the ARM (main.c), bits 23..8 the
   sample (16 bits):
       1D......  the discriminator
       1E......  the transmit audio, Q15
   and from the ARM on DCR_PLAY (main.c play_take()), bits 31..16 the
   sample, bits 15..8 2: the transmitter's frequency, full scale
   LINK_DEV_FULL Hz; the ARM puts one every k words (drivers/play_tx.c),
   0 between.

   One receive machine for all of them (rx_link): the channel 12.5 kHz
   wide, NXDN48's 6.25; 20 kHz after the word 5A 00 00 01 (ours, #256: AIS,
   9600 bit/s GMSK in a 25 kHz channel), until 5A 00 00 00. One transmitter: link_tx_start(), link_tx().

   Remote audio (ours, for the web page): the word 7F 00 00 kk has the
   receive audio as the speaker gets it before its gain (squelched; a
   digital mode's the ARM's own) decimated by k and sent as
       1A......  the receive audio, Q15 (in stereo its left channel)
       17......  in stereo only, after each 1A: its right channel
   in slot 0's frames the others leave free; kk 0 stops it. The words
   wait in a short queue (link_audio_take) so that a pair stays a pair
   when RDS's words take frames.

   FM's noise squelch reading (ours, #116), in the S-meter's status word
   (status.c), the answer to the ARM's poll:
       1C ss ss rr   bits 25..16 the S-meter, bit 15 WFM stereo,
                     bit 14 set: bits 7..0 the reading (nfm.c
                     nfm_quiet()): how far the discriminator's power
                     above 6 kHz is under an empty channel's, in 0.5 dB
                     (0 an empty channel, about 15 at 7 dB SINAD, 20 at
                     20 dB, up to 90 a strong carrier); bit 14 clear:
                     none (not FM, or transmitting)
   The ARM's squelch (drivers/fm_sql.c) opens on it.

   AM's carrier reading (ours, #288), in the same word with bit 14 clear:
       1C ss ss rr   bit 13 set: bits 7..0 the reading (am.c
                     am_carrier()): how evenly the signal's phase goes
                     on, 255 a clean carrier, about 15 an empty channel;
                     bits 14 and 13 clear: none (not AM, or transmitting,
                     or a program from before it, and stock's)
   An ARM program from before it sees a word without FM's reading.

   FM's tone squelch reading (ours, tonesq.h; integ 2026-12-23), its own
   word so that the S-meter's keeps #116's bits:
       2C 00 rr rr   type 2 (it ends a frame, drivers/dsp.c
                     dsp_frame_ends), tag C; bits 14..0 what the CTCSS /
                     DCS decoders hear (tonesq.h tsq_reading: bit 14 0,
                     CTCSS, bits 5..0 the tone's index + 1, bit 6 a
                     reverse burst; bit 14 1, DCS, bit 13 the code there,
                     bit 12 the turn-off code, bits 9..0 the code asked
                     for). Sent only while the 5C word has a decoder on,
                     in place of every TSQ_POLL_EVERY-th S-meter answer;
                     never with no decoder (so the answers are as before).
                     Stock's program sends type 2 only as its COMP meter
                     (20 mm 00 00, tag 0), and the ARM takes 2C only from
                     our program (dsp_from_sd); with stock's, no reading
                     ever comes, and TSQL / DTCS stay shut.

   VOX's levels (ours, #118, voxlvl.h), asked for by the ARM's word
   5B 00 00 0e (e 1 on, 0 off; off at every start), answered on every
   4th status poll while on, receiving or transmitting, in place of the
   S-meter's word (or COMP's, BK-IN's):
       2A 00 mm ss   type 2 (a type that ends a frame, drivers/dsp.c
                     dsp_frame_ends; nothing else of ours sends tag A:
                     the tone reading above is tag C), tag A;
                     mm the microphone's peak since the last (its slot as
                     it comes, before MIC GAIN), ss the speaker's (what it
                     plays, a follower falling to 1/e in 0.3 s), each in
                     0.5 dB, 255 = 0 dBFS, 0 at -127.5 dBFS and under
   The ARM's VOX (drivers/vox.c) decides on them; with no such word for
   250 ms it never keys. */
#ifndef ARMLINK_H
#define ARMLINK_H

#include "rx.h"

#define LINK_TAG_RX  0x1D
#define LINK_WIDE_WORD 0x5A
void link_wide_word(int w);
#define LINK_TAG_MIC 0x1E
#define LINK_TAG_AUDIO 0x1A
#define LINK_TAG_AUDIO_R 0x17
#define LINK_PLAY_TX 2          /* the DCR_PLAY word's bits 15..8 */
#define LINK_PLAY_ON 1          /* its bits 7..0: the carrier on (tx.h: only with 74 00 02 00) */
#define LINK_DEV_FULL 4000.0f   /* Hz at full scale (src/modes/m17.h M17_DEV_FULL) */

extern int link_rate_word;              /* the 73 word (main.c) */
extern int link_play_word;              /* this frame's word from the ARM */
extern int link_out;                    /* the word for the ARM, 0 none: main.c sends it next frame */

extern const struct rx_machine rx_link; /* RX_DSTAR .. RX_NXDN96 */
/* FreeDV (RX_FDV): the SSB receiver's audio (upper sideband, the
   set-up's passband and AGC), decimated to the receive rate, in the
   discriminator's words (1D, Q15); the sound the ARM's. Transmitting,
   tx.c's USB modulates the ARM's samples in the frequency's words, as
   audio: full scale 32768 (link_tx_audio()). */
extern const struct rx_machine rx_fdv;

void link_audio_word(int w);            /* the 7F word */
/* every frame: the receive audio, -1..1, left and right (the same in
   mono); stereo: whether the right goes too */
void link_audio(float l, float r, int stereo);
int link_audio_take(void);              /* the next word for a free frame, 0 none */

void link_tx_start(void);
/* every frame while transmitting: a 48 kHz sample of the transmit audio
   (about -1..1) in, link_play_word taken; the frequency, Hz, out */
float link_tx(float mic);
extern int link_tx_on;                  /* the newest word had LINK_PLAY_ON; a word missing: 0 */
/* as link_tx(), the ARM's sample as audio, about -1..1 (FreeDV) */
float link_tx_audio(float mic);

#endif
