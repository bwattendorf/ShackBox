/* Receive machines: one per kind of reception. main.c owns the hardware
   and the 48 kHz loop, takes the ARM's words and picks the machine; a
   machine turns each input frame into one audio sample.

       wfm.c   WFM: the FPGA's own wide-FM demodulator (SPORT4B)
       ssb.c   USB, LSB, CW, RTTY: from the IQ (SPORT4A)
       am.c    AM: from the IQ
       nfm.c   FM: from the IQ
       dsb.c   DSB: from the IQ, both sidebands coherently (its transmitter
               is tx.c's)
       isb.c   ISB: from the IQ, the two sidebands apart (receive only)
       armlink.c  the digital voice modes (DMR, ...): the FM discriminator
               to the ARM, which runs their protocols

   The IQ (SPORT4A) [HW, 2026-12-10]: 48 000 complex samples a second,
   centred on the tuned frequency, slot 0 I and slot 1 Q, with the
   spectrum mirrored: a station above the tuned frequency comes at a
   negative frequency (WWV's carrier, 2 kHz below the tuned 10.002 MHz,
   came at +2 kHz). rx_iq() turns a frame into the true baseband sample,
   I - jQ. */

#ifndef RX_H
#define RX_H

/* One 48 kHz frame from the FPGA, as 32-bit words (24 bits, left-
   justified): SPORT4A, the main receiver's IQ, and SPORT4B, the FPGA's
   wide-FM demodulator (slot 0 the audio; slot 1 bursts like the scope's,
   not used: docs/ic705/DSP.md). */
extern int rx_ours;             /* our FPGA's formats (main.c, the 1A word) */

struct rx_frame {
  int i, q;                     /* SPORT4A slots 0, 1 */
  int fm, fm1;                  /* SPORT4B slots 0, 1 */
};

/* What the ARM's words have set (main.c). The passband is in audio
   frequencies: what the listener hears, lo < hi. AM's is about 0 Hz
   (lo = -hi), FM's from its 21 word. */
struct rx_setup {
  int mode;                     /* the 22 word's mode code: RX_USB ... */
  float lo, hi;                 /* the passband, Hz */
  float bfo;                    /* the 11 word: CW pitch, RTTY mark, Hz */
  float agc_s;                  /* the AGC's time constant, s; 0: none */
  int shape;                    /* the low-pass's shape, filt.h LP_SHARP / LP_SOFT
                                   (ours, the 70 word; SSB and AM) */
};

/* the 22 word's mode codes (docs/ic705/DSP.md, "Mode") */
#define RX_USB  0x00
#define RX_LSB  0x01
#define RX_CW   0x02
#define RX_CWR  0x03
#define RX_RTTY 0x04
#define RX_RTTYR 0x05
#define RX_AM   0x0A
#define RX_FMN  0x0B
#define RX_FM   0x0C
#define RX_WFM  0x0F
/* Our own codes for the digital voice modes (our ARM program sends them;
   stock's, all below 0x10, do not have these) */
#define RX_DSTAR  0x20
#define RX_DMR    0x21
#define RX_YSF    0x22
#define RX_P25    0x23
#define RX_M17    0x24
#define RX_NXDN48 0x25
#define RX_NXDN96 0x26
/* FreeDV (700D, 700E, 1600): an audio modem on the upper sideband. The
   SSB receiver's audio goes to the ARM (rx_fdv, armlink.h), which runs
   codec2's modem and vocoder; it sends back the speech, and while
   transmitting the modem's audio for tx.c's USB */
#define RX_FDV    0x27
/* A digital voice mode or FreeDV: its receiver is armlink.c's, its sound
   the ARM's (upstream tests mode >= RX_DSTAR; ShackBox's DSB/ISB codes
   0x30.. are past it, so the list is spelled out) */
#define RX_LINK(mode) (((mode) >= RX_DSTAR && (mode) <= RX_NXDN96) || (mode) == RX_FDV)
/* Our own codes for the receive-only modes inside SSB (radio.c sends them
   in LSB and USB with DSB or ISB chosen, drivers/ssb_rx.h,
   docs/DSB_ISB.md; stock's program does not have them). The transmitter
   makes DSB in RX_DSB (tx.c, USB's real part) and nothing in the ISB
   codes (tx.c's default case). */
#define RX_DSB    0x30          /* double sideband, suppressed carrier */
#define RX_ISB    0x31          /* independent sidebands, both heard */
#define RX_ISB_U  0x32          /* ... the upper alone */
#define RX_ISB_L  0x33          /* ... the lower alone */

struct rx_machine {
  const char *name;
  /* filters' states to zero, and the set-up taken in: at the start and
     whenever the ARM changes the mode, the filter, the BFO or the AGC */
  void (*reset)(const struct rx_setup *s);
  float (*frame)(const struct rx_frame *f);     /* audio, about -1..1 */
  /* the signal's power in the passband, for the S-meter, as a fraction
     of full scale squared */
  float (*power)(void);
};

extern const struct rx_machine rx_wfm;          /* wfm.c */
/* WFM stereo (wfm.c): D, as the sum's level (L = S + D, R = S - D), 0
   with no stereo; whether it is stereo; the ARM's mono request */
float wfm_side(void);
int wfm_stereo(void);
extern int wfm_mono;
/* WFM's de-emphasis: 50 us if us50, else 75 us, the default (wfm.c) */
void wfm_deemph(int us50);
extern const struct rx_machine rx_ssb;          /* ssb.c */
extern const struct rx_machine rx_am;           /* am.c */
extern const struct rx_machine rx_nfm;          /* nfm.c */
/* FM's speech high-pass (ShackBox, nfm.c): one audio sample of rx_nfm's
   through it, for the speaker, headphones and headset only (main.c);
   reset with rx_nfm */
float nfm_voice(float a);
/* FM's noise squelch reading (ShackBox, #116, nfm.c): how far the
   discriminator's power above 6 kHz is under an empty channel's, in
   0.5 dB, 0..255 (0 the empty channel's or louder); every 1 ms, over
   10 ms. status.c sends it in the S-meter's word (armlink.h) */
int nfm_quiet(void);
/* AM's squelch reading (#288, am.c): how evenly the phase goes on, 0..255:
   255 a clean carrier, about 15 an empty channel; every 1 ms, over 13 ms
   (an empty channel's over 30).
   status.c sends it in the S-meter's word (armlink.h) */
int am_carrier(void);
extern const struct rx_machine rx_dsb;          /* dsb.c */
extern const struct rx_machine rx_isb;          /* isb.c: RX_ISB, RX_ISB_U, RX_ISB_L */
/* ISB's two sides' last samples, before the AGC (isb.c) */
void isb_side(float *upper, float *lower);
/* the digital voice modes' (RX_DSTAR .. RX_NXDN96): rx_link, armlink.h;
   FreeDV's (RX_FDV): rx_fdv, there too */

/* A frame's IQ as the baseband sample *x + j *y, full scale 1 */
void rx_iq(const struct rx_frame *f, float *x, float *y);

/* The AGC shared by the machines (agc.c): the gain for level v (an
   amplitude, full scale 1), with a fast attack and a decay of the set-up's
   time constant. agc_reset() before a machine starts. */
void agc_reset(float seconds);
float agc_gain(float v);
/* Each frame, before the machine: is the radio transmitting? The machine
   runs on and hears our own transmitter: the AGC keeps its level from
   before, and the sound is 0, until the switches back have settled. */
void agc_tx(int transmitting);

#endif
