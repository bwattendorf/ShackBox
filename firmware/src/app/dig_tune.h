/* Tuning the CW and RTTY decoders from the waterfall (dig_tune.c): the
 * spectrum's bins (audio_spec.h over 8 kHz audio: 15.625 Hz each), its
 * floor, a touch snapped to the signal near it, CW's pitch followed (AUTO),
 * RTTY's tones kept in the passband. No RTOS, for the host tests. */
#ifndef DIG_TUNE_H
#define DIG_TUNE_H

#include <stdint.h>

#define DIG_RATE      8000              /* the decoders' audio */
#define DIG_BIN_HZ(b) ((b) * 125 / 8)   /* 8000 / 512 */
#define DIG_HZ_BIN(hz) (((hz) * 8 + 62) / 125)

#define DIG_CW_MIN    200               /* the decoder's pitch range (sbx_cw_rx_start) */
#define DIG_CW_MAX    1400
#define DIG_RTTY_LO   300               /* RTTY's tones: sbx_rtty_rx_init's least, */
#define DIG_RTTY_HI   3000              /* and the SSB filter's top */

/* the mean of @db[lo..hi) (tenths of a dB): the noise, as tones are few bins */
int dig_floor10(const int16_t *db, int lo, int hi);
/* the strongest bin of @db[lo..hi) */
int dig_peak(const int16_t *db, int lo, int hi);
/* a touch at @bin: the strongest bin @reach either side of it if it stands
 * @min10 over @floor10, else @bin itself */
int dig_snap(const int16_t *db, int bins, int bin, int reach, int floor10, int min10);

/* The waterfall row by row: is there new sound to draw? None when nothing
 * came in since the row before (the feed stopped: @heard, the count of
 * samples so far, stands), and none when the newest samples are all one
 * value (digital silence: the squelch shut, the audio muted). A row of
 * either would be the last one again: the waterfall stood still with
 * nothing to say why (#254). */
#define DIG_QUIET_ROWS 5                /* such rows one after another (half a second), and the page says so */
struct dig_quiet {
    uint32_t heard;                     /* the count at the row before */
    int rows;                           /* rows without new sound so far, to DIG_QUIET_ROWS */
};
/* a row's turn with the @n newest samples @x: 1 new sound, 0 none */
int dig_quiet_row(struct dig_quiet *q, const int16_t *x, int n, uint32_t heard);
/* no new sound for DIG_QUIET_ROWS rows */
int dig_quiet_long(const struct dig_quiet *q);

/* CW's AUTO: the strongest tone in the pitch range, once it has stayed put */
#define DIG_AUTO_MIN10 100              /* 10 dB over the floor counts */
#define DIG_AUTO_ROWS  5                /* rows with it in the same place (+-1 bin) */
#define DIG_AUTO_MOVE  3                /* bins away from the pitch before it moves */
struct dig_auto {
    int cand, count;
};
/* one row of the waterfall (@db, @bins of them, @floor10); @pitch_bin the
 * decoder's. Returns the bin to move the pitch to, or -1. */
int dig_auto_row(struct dig_auto *a, const int16_t *db, int bins, int floor10, int pitch_bin);

/* CW: @hz in the decoder's range */
int dig_cw_pitch(int hz);

/* RTTY: the choices, and the tones */
#define DIG_SHIFTS 4
#define DIG_BAUDS  3
extern const int dig_shift_hz[DIG_SHIFTS];          /* 170, 200, 425, 850 */
extern const char *const dig_baud_name[DIG_BAUDS];  /* "45.45", "50", "75": sbx_rtty's codes 0..2 */
/* space: @shift above @mark, below it if @reverse */
int dig_space_hz(int mark, int shift, int reverse);
/* @mark moved so that both tones are in DIG_RTTY_LO..DIG_RTTY_HI */
int dig_rtty_mark(int mark, int shift, int reverse);

#endif
