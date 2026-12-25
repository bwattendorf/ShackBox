/* FST4W-style beacon modem for ShackBox (shackbox-modes, crates/fst4w and
 * crates/shackbox-ffi/src/fst4w_if.rs).
 *
 * FST4W is the WSPR-like weak-signal beacon variant of the WSJT-X FST4
 * family (2200 m, 630 m and HF). This carries the same 50-bit payload WSPR
 * does, a 24-bit CRC, ShackBox's own (240,74) LDPC, and 160 channel symbols
 * of 4-GFSK (120 data, 40 sync). It is NOT bit-compatible with WSJT-X FST4W
 * (whose LDPC matrix and sync are fixed data in GPL source); the encoder and
 * decoder here agree with each other. See docs/cloud/fst4w.md.
 *
 * Transmit: sbx_fst4w_tones gives the 160 tone numbers (0..=3) a transmit
 * hook would key; nothing here keys a radio. Receive (120 s sub-mode only):
 * feed 12 kHz signed 16-bit mono audio from the start of the slot, then
 * finish and read the spots. The receiver is about 0.9 MB. Not tested on a
 * radio. Integers and pointers only. */
#ifndef SHACKBOX_FST4W_H
#define SHACKBOX_FST4W_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_FST4W_SYMBOLS  160
#define SBX_FST4W_MAX_SPOTS 8

/* The 160 tone numbers (0..=3) of a message. call and grid are
 * NUL-terminated; dbm is 0,3,7,10..60. out is 160 writable bytes.
 * 0, or -1 if a field is bad. */
int sbx_fst4w_tones(const char *call, const char *grid, int dbm, uint8_t *out);

struct sbx_fst4w_spot {
    char     call[7];       /* NUL-terminated */
    char     grid[5];       /* four characters, NUL-terminated */
    int8_t   dbm;
    uint8_t  pad;
    int32_t  freq_dhz;      /* audio Hz * 10 of the lowest tone; add the dial frequency */
    int16_t  dt_ds;         /* start vs the nominal 1 s into the slot, tenths of a second */
    int16_t  snr_db;        /* in 2500 Hz */
};

int      sbx_fst4w_start(void);                              /* 0 */
void     sbx_fst4w_push(const int16_t *samples, uint32_t n);
uint32_t sbx_fst4w_seconds(void);
int      sbx_fst4w_finish(void);                             /* number of spots */
int      sbx_fst4w_spot(int i, struct sbx_fst4w_spot *out);  /* 0, or -1 */

#ifdef __cplusplus
}
#endif
#endif
