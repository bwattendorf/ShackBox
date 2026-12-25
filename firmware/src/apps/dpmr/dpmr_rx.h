/* dPMR receive (SET > DV MODES > dPMR, dpmr_ui.c). RECEIVE ONLY.
 *
 * A listener on the discriminator (voc_link_listen, voc_cmd.h: while it is
 * set every keying is refused) runs shackbox-modes' dPMR decoder
 * (shackbox_dpmr.h) in the vocoders' task, as the digital voice modes'
 * receivers do: its events become calls (called and calling IDs, channel
 * code, voice or data, emergency, how it ended), and a voice call's TCH
 * blocks (72-bit AMBE+2 frames, four a payload frame) go to the vocoder
 * as DMR's and NXDN's do (dv_voice, codec 1). That voice path has not
 * heard a real dPMR radio: whether dPMR's frames are exactly DMR's is
 * untested (docs/DPMR.md).
 *
 * No heap: a few hundred bytes of calls, kept while the radio is on. */
#ifndef DPMR_RX_H
#define DPMR_RX_H

#include <stdint.h>
#include "shackbox_dpmr.h"

#define DPMR_CALLS    8                 /* calls kept, the newest first */
#define DPMR_IDLE_MS  3000              /* no frame this long: the call is over (no END heard) */
#define DPMR_SAME_MS  2000              /* a header this soon with the same IDs: the same call */
#define DPMR446_HZ    446103125u        /* dPMR446 channel 1; 16 channels 6.25 kHz apart */
#define DPMR446_STEP  6250u
#define DPMR446_CHANS 16

enum { DPMR_OPEN, DPMR_ENDED, DPMR_LOST, DPMR_QUIET };     /* how a call ended */

struct dpmr_call {
    uint32_t called, calling;           /* 24-bit IDs, 0 not heard yet */
    uint32_t first_ms, last_ms;         /* the vocoders' task's clock */
    uint16_t frames, bad;               /* payload frames, of them with the CCH failed */
    uint16_t date;                      /* FAT date of its start, 0 no GPS time */
    uint8_t hh, mm, ss;
    int8_t cc;                          /* channel code 0..63, -1 not heard */
    uint8_t mode;                       /* communications mode M */
    uint8_t voice;                      /* a voice call (M 0 or 1) */
    uint8_t packet;                     /* began with a packet header (FS4) */
    uint8_t emergency;
    uint8_t how;                        /* DPMR_OPEN .. DPMR_QUIET */
};

struct dpmr_rx_status {
    int on;                             /* the listener is set */
    int voice_on;                       /* voice to the vocoder */
    int invert;                         /* the discriminator's polarity turned over */
    int n;                              /* calls kept */
    int cc_heard;                       /* the last channel code heard, -1 none */
    struct sbx_dpmr_counts counts;
    uint32_t samples;                   /* discriminator samples taken */
    uint32_t voice_frames;              /* AMBE+2 frames to the vocoder */
    uint32_t seq;                       /* changes with any of the above */
};

int dpmr_rx_want(int on);               /* the listener set (keying refused) or let go; 0 */
void dpmr_rx_status(struct dpmr_rx_status *s);
int dpmr_rx_get(int i, struct dpmr_call *c);     /* the @i-th call, newest first: 0, or -1 */
void dpmr_rx_voice(int on);
void dpmr_rx_invert(int on);
void dpmr_rx_clear(void);

/* the listener's (the vocoders' task): samples to the decoder */
void dpmr_rx_samples(const int16_t *x, int n);

/* 1 if communications mode @m carries voice (0 voice, 1 voice and slow data) */
int dpmr_voice_mode(int m);
/* a call as the list's row: "HH:MM:SS 1234567 > 7654321 CC 12 VOICE 42 ENDED" */
void dpmr_row(char *out, int cap, const struct dpmr_call *c);
/* dPMR446 channel @ch (1..16), 0 for any other */
uint32_t dpmr446_hz(int ch);

#endif
