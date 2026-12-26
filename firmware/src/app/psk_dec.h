/* PSK31, PSK63 and PSK125 receive (psk_dec.c): audio in, text out. A C port of
 * ShackBox's library decoder (shackbox-modes crates/psk, src/rx.rs and
 * src/varicode.rs, MIT, branch psk31-rx), same method and constants, as the
 * firmware still links the library from before its rename (sbx_ names)
 * and the receiver is small; keep the two alike.
 *
 * The mode (G3PLX, "PSK31: A New Radio-Teletype Mode", Radio Communication
 * Dec 1998 / Jan 1999; ARRL "PSK31 Spec", N5SK): BPSK at 31.25 baud (PSK63
 * 62.5), a 0 a phase reversal and a 1 none, cosine-shaped reversals, G3PLX's
 * Varicode with "00" between characters, idle = continuous reversals.
 *
 * The receiver: mixed down and filtered to 16 samples a symbol; a matched
 * filter (the transmitter's cosine pulse, two symbols long); bit timing from
 * the reversals' level dips; each symbol against the one before; AFC (a
 * wide discriminator on the square of the signal to pull in, the doubled
 * phase change to follow once the phase is clean); squelch on the phase
 * quality; IMD read on idle. Float (the task saves the VFP). No RTOS, for
 * the host tests. Receive only. */
#ifndef PSK_DEC_H
#define PSK_DEC_H

#include <stdint.h>

#define PSK_DEC_31 0                    /* PSK31 */
#define PSK_DEC_63 1                    /* PSK63 */
#define PSK_DEC_125 2                   /* PSK125 (same Varicode, 125 baud) */
#define PSK_DEC_SPS 16                  /* samples a symbol after the filter */
#define PSK_DEC_MAX_DEC 32              /* PSK31 at 16 kHz */
#define PSK_DEC_MAX_TAPS (8 * PSK_DEC_MAX_DEC + 1)
#define PSK_DEC_SQUELCH 30              /* the default squelch, quality % */

/* an IMD reading: none, a reading, or one the noise could account for (the
 * IMD no worse than it) */
enum { PSK_IMD_NONE, PSK_IMD_READ, PSK_IMD_NOISE };

struct psk_dec {
    int mode, dec, ntaps;
    float rate, baud;
    float taps[PSK_DEC_MAX_TAPS];
    float bi[2 * PSK_DEC_MAX_TAPS], bq[2 * PSK_DEC_MAX_TAPS];
    int bpos, bcnt;
    float mf[2 * PSK_DEC_SPS];
    float mi[4 * PSK_DEC_SPS], mq[4 * PSK_DEC_SPS];
    int mpos;
    float tuned, freq, lo_i, lo_q, afc_range;   /* lo: the oscillator's phasor */
    int afc;
    float energy[PSK_DEC_SPS];
    int ph, next;
    float prev_i, prev_q, zp_i, zp_q, facc_i, facc_q, fmag, wacc_i, wacc_q, wmag;
    float quality, squelch;
    int open;
    uint32_t reg;                       /* Varicode bits since the last gap */
    uint32_t zeros;                     /* reversals in a row */
    int imd_n;
    float imd_i[5], imd_q[5];
    int imd_state;
    float imd_db;
};

/* the Varicode of ASCII @c (0..127): its bits, the first sent the highest
 * set one; 0 for anything else */
uint16_t psk_varicode(int c);
/* the character of a code (the bits between two gaps), -1 none */
int psk_varicode_char(uint32_t code);

/* start: @rate 8000, 12000 or 16000 Hz, @mode PSK_DEC_31/63, the carrier
 * at @freq_hz (100 .. rate/2 - 100). 0, or -1 refused (@d untouched). */
int psk_dec_init(struct psk_dec *d, int rate, int mode, int freq_hz);
/* retune (the AFC starts again there); out of range: kept */
void psk_dec_set_freq(struct psk_dec *d, int freq_hz);
void psk_dec_set_afc(struct psk_dec *d, int on);
/* the tuning moved to where the AFC has followed the signal (its range
 * then centred there), if over the squelch; 1 if moved. For a page to
 * call now and then, so a drifting signal is not lost at the range's end. */
int psk_dec_recentre(struct psk_dec *d);
void psk_dec_set_squelch(struct psk_dec *d, int percent);
/* audio in; each decoded character (0..127) to @out */
void psk_dec_push(struct psk_dec *d, const int16_t *x, int n, void (*out)(int c, void *ctx), void *ctx);
int psk_dec_freq_centihz(const struct psk_dec *d);   /* the carrier as followed */
int psk_dec_quality(const struct psk_dec *d);        /* phase quality, % */
/* PSK_IMD_*; the reading in tenths of a dB in *@db10 */
int psk_dec_imd(const struct psk_dec *d, int *db10);

#endif
