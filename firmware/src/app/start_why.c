/* Why the program started, in plain words: see start_why.h */
#include "lib.h"
#include "start_why.h"

/* the bits of @v other than @known, as "bit 3, bit 7" into @out at @n */
static int bits(char *out, int size, int n, uint16_t v)
{
    int first = 1;

    for (int b = 0; b < 16 && n < size; b++)
        if (v & (1u << b)) {
            n += format(out + n, size - n, "%sbit %d", first ? "" : ", ", b);
            first = 0;
        }
    return n < size ? n : size - 1;
}

/* @v as the sources it names, POWER by name, the rest by bit */
static int sources(char *out, int size, int n, uint16_t v)
{
    uint16_t rest = (uint16_t)(v & ~START_DSFR_PWRK);

    if (!v)
        return n + format(out + n, size - n, "none");
    if (v & START_DSFR_PWRK)
        n += format(out + n, size - n, "POWER%s", rest ? ", " : "");
    if (n >= size)
        return size - 1;
    if (rest)
        n = bits(out, size, n, rest);
    return n;
}

int start_why_text(char *out, int size, uint16_t dsfr, uint16_t dsssr, uint8_t wrcsr)
{
    return start_why_text_at(out, size, dsfr, dsssr, wrcsr, 0);
}

int start_why_text_at(char *out, int size, uint16_t dsfr, uint16_t dsssr, uint8_t wrcsr, int restart)
{
    int n;

    if (!out || size <= 0)
        return 0;
    out[0] = 0;
    if (restart && dsfr)                /* DSFR is kept until the next switch-off */
        n = format(out, size, "start: rails already on (a restart, an app's return or BOOT.BIN's screen "
                   "first); this power-on's wake: ");
    else if (dsfr & START_DSFR_PWRK)
        n = format(out, size, "start: switched on with POWER (a wake from deep standby");
    else if (dsfr)
        n = format(out, size, "start: woken from deep standby, not by POWER (by ");
    else
        n = format(out, size, "start: no deep-standby wake recorded, so not a POWER switch-on through "
                   "the hook (a loader's or a test's start");
    if (n >= size)
        return size - 1;
    if (restart && dsfr) {
        n = sources(out, size, n, dsfr);
    } else if (dsfr && !(dsfr & START_DSFR_PWRK)) {
        n = bits(out, size, n, dsfr);
        n += format(out + n, size - n, ")");
    } else if (dsfr & (uint16_t)~START_DSFR_PWRK) {
        n += format(out + n, size - n, ", with ");
        if (n < size)
            n = bits(out, size, n, (uint16_t)(dsfr & ~START_DSFR_PWRK));
        if (n < size)
            n += format(out + n, size - n, " too)");
    } else {
        n += format(out + n, size - n, ")");
    }
    if (n < size)
        n += format(out + n, size - n, "; wake sources left set (DSSSR): ");
    if (n < size)
        n = sources(out, size, n, dsssr);
    if (n < size)
        n += format(out + n, size - n, "; %s; DSFR %04X DSSSR %04X WRCSR %02X",
                    wrcsr & START_WRCSR_WOVF ? "the chip's watchdog reset it before (WRCSR.WOVF)"
                                             : "no chip watchdog reset flagged",
                    dsfr, dsssr, wrcsr);
    return n < size ? n : size - 1;
}
