/* Voice frames for a DV transmitter in place of its encoder's: dv_feed.h */
#include "dv_feed.h"

const struct dv_feed *volatile dv_feed;
const struct dv_feed *volatile dv_feed_hotspot;

int dv_feed_step(int *nin, int codec, uint8_t f[9])
{
    const struct dv_feed *d = dv_feed;

    if (++*nin < DV_FEED_N)
        return 0;
    *nin = 0;
    return d && d->take ? d->take(codec, f) == 1 : 0;
}
