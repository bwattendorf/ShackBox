/* 1200 bit/s BPSK satellite telemetry receive for ShackBox
 * (shackbox-modes, crates/bpsk1200 and
 * crates/shackbox-ffi/src/bpsk1200_if.rs).
 *
 * The usual amateur cubesat downlink: BPSK at 1200 bit/s on a carrier in
 * the SSB receiver's audio, NRZI, usually G3RUH-scrambled
 * (1 + x^12 + x^17), AX.25 frames in HDLC. Push USB audio (8000, 12000,
 * 16000, 24000 or 48000 Hz, signed 16-bit mono) with the carrier near
 * centre_hz; the carrier is searched for up to 600 Hz away and then
 * followed by a Costas loop through Doppler changes of a few hundred Hz a
 * second (the satellite page still corrects the dial for the pass).
 * Keep the carrier at 1500 Hz or above: below that the signal's lower
 * sidebands fold over 0 Hz. RECEIVE ONLY: nothing here keys the radio.
 * Tested on synthetic audio only; never on a radio or a real satellite.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_BPSK1200_H
#define SHACKBOX_BPSK1200_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_bpsk1200_counts {
    uint32_t symbols;   /* symbols decided */
    uint32_t frames;    /* frames with a good FCS */
    uint32_t dropped;   /* good frames lost to a full queue (4 frames) */
    uint32_t locks;     /* times the carrier loop gained lock */
};

/* 0, or -1 if refused. scrambled: 1 G3RUH, 0 plain NRZI. */
int  sbx_bpsk1200_init(int rate_hz, int centre_hz, int scrambled);
/* Carrier loop bandwidth, 10..200 Hz (default 40). */
void sbx_bpsk1200_set_loop_bw(int hz);
void sbx_bpsk1200_reset(void);
void sbx_bpsk1200_push(const int16_t *x, int n);
int  sbx_bpsk1200_waiting(void);
/* Raw frame (no FCS) into out; its length, or 0 if none waits. */
int  sbx_bpsk1200_read_frame(uint8_t *out, int cap);
/* Next frame as NUL-terminated TNC2 text; length, 0 none, -1 not AX.25
 * or too long for cap (the frame is used up either way). */
int  sbx_bpsk1200_read_tnc2(char *out, int cap);
int  sbx_bpsk1200_locked(void);
/* Carrier offset from centre_hz in tenths of a Hz. */
int  sbx_bpsk1200_offset_dhz(void);
void sbx_bpsk1200_counts(struct sbx_bpsk1200_counts *out);

#ifdef __cplusplus
}
#endif

#endif
