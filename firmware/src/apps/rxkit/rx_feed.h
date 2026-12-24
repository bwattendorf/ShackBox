/* The receive-only card apps' audio (CWSKIM.BIN, WEFAX.BIN, MSK144.BIN;
 * docs/APPS.md): the kit's receive audio, 16 kHz from the DSP's feed
 * (app_kit.h audio_sample, the radio task; the feed asked for with
 * radio_audio_use(RADIO_AUDIO_RXAPP, 1)), into a ring; the app's own task
 * reads it from there at 12 kHz, the rate shackbox-modes' decoders take,
 * through the library's converter (shackbox_audio.h).
 *
 * A count of the samples written (rx_feed_written) tells where in the
 * ring a slot started, as the FT8 page's receiver does (app/ft8_rx.c), so
 * a decode that takes a while loses nothing as long as it is done within
 * the ring's length. Nothing here transmits.
 *
 * One writer (the radio task), one reader (the app's task). Pure but for
 * the ring's volatile count: the host tests write it directly. */
#ifndef RX_FEED_H
#define RX_FEED_H

#include <stdint.h>

#define RX_FEED_RATE 16000              /* the feed, Hz (48 kHz / 3) */
#define RX_FEED_OUT  12000              /* the decoders', Hz */
#ifndef RX_FEED_RING
#define RX_FEED_RING (RX_FEED_RATE * 20)        /* 20 s of it */
#endif

/* the radio task: one sample of the receive audio */
void rx_feed_sample(int16_t s);
/* the samples written so far (wrapping) */
uint32_t rx_feed_written(void);

/* the app's task: from now on rx_feed_pump hands @out its audio at 12 kHz
 * (64 samples a call, shackbox_audio.h), from the sample written next.
 * 0, or -1 if the library has no 16 to 12 kHz conversion. */
int rx_feed_start(void (*out)(const int16_t *x, int n));
/* the app's task: the next sample read is the @at'th written (an earlier
 * one still in the ring: a slot's first); 0, or -1 if it is gone */
int rx_feed_seek(uint32_t at);
/* the app's task: the samples written since the last read, at most up to
 * the @until'th written (or all: rx_feed_written()), through the
 * converter to @out; the 16 kHz samples read. A ring overrun (the reader
 * a whole ring behind) skips to the newest and counts the lost samples. */
uint32_t rx_feed_pump(uint32_t until);
/* the index of the next sample to be read */
uint32_t rx_feed_read_at(void);
/* the samples lost to overruns so far */
uint32_t rx_feed_lost(void);

#endif
