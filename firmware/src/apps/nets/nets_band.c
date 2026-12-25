/* The amateur bands a frequency falls in: see nets_band.h. The ranges are
 * the common amateur allocations (IARU/FCC band edges); a net on a
 * frequency in none of them (an out-of-band listing, a typo) is
 * NETS_BAND_OTHER and shows only under the "All" filter. Pure. */
#include "nets_band.h"

struct band {
    const char *name;
    uint32_t lo, hi;                    /* [lo, hi), Hz */
};

/* low to high; the bands a net list is likely to use */
static const struct band bands[] = {
    { "160m", 1800000, 2000000 },
    { "80m", 3500000, 4000000 },
    { "60m", 5300000, 5450000 },
    { "40m", 7000000, 7300000 },
    { "30m", 10100000, 10150000 },
    { "20m", 14000000, 14350000 },
    { "17m", 18068000, 18168000 },
    { "15m", 21000000, 21450000 },
    { "12m", 24890000, 24990000 },
    { "10m", 28000000, 29700000 },
    { "6m", 50000000, 54000000 },
    { "4m", 70000000, 70500000 },
    { "2m", 144000000, 148000000 },
    { "1.25m", 222000000, 225000000 },
    { "70cm", 420000000, 450000000 },
    { "33cm", 902000000, 928000000 },
    { "23cm", 1240000000, 1300000000 },
};
#define BAND_N ((int)(sizeof bands / sizeof bands[0]))

int nets_band_count(void)
{
    return BAND_N;
}

int nets_band_of(uint32_t hz)
{
    for (int i = 0; i < BAND_N; i++)
        if (hz >= bands[i].lo && hz < bands[i].hi)
            return i;
    return NETS_BAND_OTHER;
}

const char *nets_band_name(int band)
{
    if (band < 0 || band >= BAND_N)
        return "";
    return bands[band].name;
}
