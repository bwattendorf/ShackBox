/* Audio EQ presets for ShackBox (shackbox-modes, crates/eq and
 * crates/shackbox-ffi/src/eq_if.rs): the microphone curve before the
 * modulator (and the same curves for receive audio). Presets: Flat,
 * K9EID (in memory of Bob Heil, K9EID: cut below ~300 Hz, lift 1.5-3 kHz),
 * Ragchew (fuller lows) and a user curve of five band gains. Fixed-point
 * biquads (Q2.28) at 8, 12, 24 or 48 kHz. No curve adds gain above 3 kHz,
 * so it cannot widen an SSB signal (checked when designed). Audio only:
 * nothing here keys the radio or changes power. PC-tested only; not yet
 * bench-checked with an SDR for splatter. Integers and pointers only. */
#ifndef SHACKBOX_EQ_H
#define SHACKBOX_EQ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_EQ_FLAT    0
#define SBX_EQ_K9EID   1
#define SBX_EQ_RAGCHEW 2
#define SBX_EQ_USER    3

#define SBX_EQ_MAX_SECTIONS 8
#define SBX_EQ_USER_BANDS   5      /* 150, 400, 800, 1400, 2200 Hz */
#define SBX_EQ_USER_MIN_DB10 (-120)
#define SBX_EQ_USER_MAX_DB10 120

/* returned negated */
#define SBX_EQ_E_ARG      1  /* NULL out or unknown preset */
#define SBX_EQ_E_RATE     2
#define SBX_EQ_E_GAIN     3  /* a user gain outside -12.0 .. +12.0 dB: refused, not clamped */
#define SBX_EQ_E_UNSTABLE 4
#define SBX_EQ_E_OVERFLOW 5
#define SBX_EQ_E_WIDENS   6  /* would add gain above 3 kHz */

struct sbx_eq {
    int32_t n;                               /* sections in use (0 = Flat) */
    int32_t rate;
    int32_t coef[SBX_EQ_MAX_SECTIONS][5];    /* b0 b1 b2 a1 a2, Q2.28 */
    int32_t z[SBX_EQ_MAX_SECTIONS][4];       /* filter state */
};

int     sbx_eq_design(int preset, int rate_hz, const int16_t *user_db10, struct sbx_eq *out); /* 0, or -SBX_EQ_E_* */
/* the microphone curve: the same shape, lowered so no frequency is above
 * 0 dB (the loudest point is at most the level that went in), so it never
 * overdrives the modulator or widens the signal. Use this one for the
 * transmit microphone; sbx_eq_design (gain above the lows allowed below
 * 3 kHz) for receive. 0, or -SBX_EQ_E_*. */
int     sbx_eq_design_mic(int preset, int rate_hz, const int16_t *user_db10, struct sbx_eq *out);
void    sbx_eq_reset(struct sbx_eq *e);
int     sbx_eq_run(struct sbx_eq *e, int16_t *buf, int n);       /* in place: 0, or -1 */
int32_t sbx_eq_response_mdb(const struct sbx_eq *e, int freq_hz); /* 0.001 dB; INT32_MIN if bad */

#ifdef __cplusplus
}
#endif

#endif
