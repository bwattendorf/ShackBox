/* CW skimmer for ShackBox (shackbox-modes, crates/skimmer and
 * crates/shackbox-ffi/src/skim_if.rs).
 *
 * Push the radio's SSB/CW receive audio at 12000 Hz (signed 16-bit mono);
 * up to 16 CW signals between 300 and 2700 Hz are found and decoded at
 * once, and callsigns heard calling (after DE/CQ/TEST, before K, or sent
 * twice) come out as spots once seen twice on the same signal. A call is
 * not spotted again near the same offset for ten minutes.
 *
 * Offsets are audio offsets in the passband, tenths of Hz: the RF
 * frequency is the dial frequency plus or minus this, depending on the
 * sideband, as the caller knows. SNR is an estimate of the keyed signal
 * against the noise in 500 Hz, tenths of dB; WPM is the decoder's judged
 * speed, tenths.
 *
 * Receive only: nothing here transmits. Tested on synthetic audio only
 * (no real recordings, not on a radio). Integers and pointers only; one
 * task. About 65 kB of static RAM. */
#ifndef SHACKBOX_SKIM_H
#define SHACKBOX_SKIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_skim_spot {
    int32_t offset_dhz;     /* audio offset, tenths of Hz */
    int32_t snr_ddb;        /* SNR in 500 Hz, tenths of dB (estimate) */
    uint32_t t_ms;          /* ms of audio since sbx_skim_start */
    uint16_t wpm_x10;       /* speed, tenths of WPM */
    uint16_t reserved;
    char call[12];          /* callsign, NUL-terminated (base call: no /P) */
};

struct sbx_skim_channel {
    int32_t offset_dhz;
    int32_t snr_ddb;
    uint16_t wpm_x10;
    uint8_t keying;         /* 1: keying heard now */
    uint8_t reserved;
};

/* Start (or restart, dropping everything) on audio at sample_rate Hz.
 * Only 12000 is taken. 0, or -1 for another rate. */
int sbx_skim_start(int sample_rate);
/* Stop: samples are ignored until the next start. */
void sbx_skim_stop(void);
/* Feed n samples. */
void sbx_skim_samples(const int16_t *x, int n);
/* The next spot: 1 if one was written to *out, 0 if none waiting,
 * -1 for NULL or not started. */
int sbx_skim_spot(struct sbx_skim_spot *out);
/* Spots dropped because the queue (16) was full. */
uint32_t sbx_skim_spots_lost(void);
/* Number of channels (16). */
int sbx_skim_max_channels(void);
/* Channel i: 1 if following a signal (*out filled), 0 if idle (*out
 * zeroed), -1 for NULL, a bad index or not started. */
int sbx_skim_channel(int i, struct sbx_skim_channel *out);
/* Channel i's recent text (up to 48 characters, oldest first) into buf
 * (len bytes, NUL-terminated). The characters written, 0 for an idle
 * channel, -1 for NULL, len < 1, a bad index or not started. */
int sbx_skim_channel_text(int i, char *buf, int len);

#ifdef __cplusplus
}
#endif

#endif
