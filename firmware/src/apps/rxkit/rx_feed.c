/* The receive-only apps' audio: see rx_feed.h */
#include "rx_feed.h"
#include "shackbox_audio.h"

static int16_t ring[RX_FEED_RING];
static volatile uint32_t written;       /* samples written (the radio task's) */
static uint32_t read_at, lost;          /* the app's task's */

void rx_feed_sample(int16_t s)
{
    ring[written % RX_FEED_RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    written++;
}

uint32_t rx_feed_written(void)
{
    return written;
}

int rx_feed_start(void (*out)(const int16_t *x, int n))
{
    sbx_audio_set_rate(RX_FEED_RATE);
    read_at = written;
    return sbx_audio_add(RX_FEED_OUT, out) < 0 ? -1 : 0;
}

int rx_feed_seek(uint32_t at)
{
    uint32_t w = written;

    if (w - at > RX_FEED_RING - RX_FEED_RATE)   /* gone, or about to be */
        return -1;
    read_at = at;
    return 0;
}

uint32_t rx_feed_pump(uint32_t until)
{
    uint32_t w = written, n = 0;

    if (w - read_at > RX_FEED_RING - RX_FEED_RATE) {  /* a ring behind: the newest from here */
        lost += w - read_at;
        read_at = w;
    }
    if ((int32_t)(until - read_at) < 0)
        return 0;
    if ((int32_t)(until - w) > 0)
        until = w;
    while (read_at != until) {
        sbx_audio_feed(ring[read_at++ % RX_FEED_RING]);
        n++;
    }
    return n;
}

uint32_t rx_feed_read_at(void)
{
    return read_at;
}

uint32_t rx_feed_lost(void)
{
    return lost;
}
