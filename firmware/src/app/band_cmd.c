/* The console's "band": see band_cmd.h */
#include "lib.h"
#include "band_cmd.h"

/* @s as Hz: digits; one dot: MHz and up to 6 decimals; two dots: MHz.kHz.Hz
 * as the radio shows it. 0 and *@hz, else -1 */
static int hz_of(const char *s, uint32_t *hz)
{
    uint64_t v = 0;
    int dots = 0, frac = 0, group = 0;

    if (!*s)
        return -1;
    for (const char *p = s; *p; p++) {
        if (*p == '.') {
            if (++dots > 2 || p == s || !p[1])
                return -1;
            group = 0;
            continue;
        }
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10 + (uint64_t)(*p - '0');
        if (dots)
            frac++, group++;
        if (v > 0xFFFFFFFFull * 1000000ull || frac > 6 || (dots == 2 && group > 3))
            return -1;
    }
    if (dots == 2 && (group != 3 || frac != 6))
        return -1;                      /* "14.074.000": three digits a group */
    if (dots)
        for (; frac < 6; frac++)
            v *= 10;
    if (v > 0xFFFFFFFFu)
        return -1;
    *hz = (uint32_t)v;
    return 0;
}

int band_cmd(const char *arg, const struct band_cmd_radio *r, uint32_t *out)
{
    int k;

    if (!arg || !*arg)
        return BANDC_BAD;
    if (r->transmitting)
        return BANDC_TX;                /* nothing retuned under a transmission */
    if ((k = r->key_named(arg)) >= 0) {
        *out = (uint32_t)k;
        return BANDC_KEY;
    }
    if (hz_of(arg, out))
        return BANDC_BAD;
    return r->can_tune(*out) ? BANDC_HZ : BANDC_RANGE;
}

const char *band_cmd_text(int result)
{
    switch (result) {
    case BANDC_KEY:
    case BANDC_HZ:   return "ok";
    case BANDC_TX:   return "refused: transmitting (nothing retuned)";
    case BANDC_RANGE: return "refused: not a frequency the receiver covers";
    default:         return "not a band (160M 80M 40M 30M 20M 17M 15M 12M 10M 6M 2M 70CM BC AIR GENE) nor a frequency";
    }
}
