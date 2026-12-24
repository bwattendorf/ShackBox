/* band_cmd.c, the console's "band NAME|FREQ" (the dashboard's band
 * buttons): a band's name in any case to its key; Hz, MHz with a dot and
 * the radio's own "14.074.000" to a frequency; refused while transmitting
 * whatever was asked, and for a frequency the receiver does not cover;
 * nonsense refused. Nothing here transmits. */
#include "host.h"
#include "lib.h"
#include "band_cmd.h"

static const char *const names[] = { "160M", "40M", "20M", "2M", "GENE" };

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int key_named(const char *n)
{
    for (int i = 0; i < 5; i++) {
        const char *a = names[i], *b = n;

        while (*a && up(*b) == *a)
            a++, b++;
        if (!*a && !*b)
            return i;
    }
    return -1;
}

static int can_tune(uint32_t hz)
{
    return hz >= 30000 && hz <= 470000000;
}

static struct band_cmd_radio r = { key_named, can_tune, 0 };

static void keys(void)
{
    uint32_t out = 99;

    CHECK_EQ(band_cmd("20M", &r, &out), BANDC_KEY);
    CHECK_EQ(out, 2);
    CHECK_EQ(band_cmd("160m", &r, &out), BANDC_KEY);
    CHECK_EQ(out, 0);
    CHECK_EQ(band_cmd("gene", &r, &out), BANDC_KEY);
    CHECK_EQ(out, 4);
    CHECK_EQ(band_cmd("20", &r, &out), BANDC_RANGE);   /* 20 Hz: not a band's name */
}

static void freqs(void)
{
    uint32_t out = 0;

    CHECK_EQ(band_cmd("14074000", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 14074000);
    CHECK_EQ(band_cmd("14.074", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 14074000);
    CHECK_EQ(band_cmd("145.5", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 145500000);
    CHECK_EQ(band_cmd("7.0745", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 7074500);
    CHECK_EQ(band_cmd("14.074.000", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 14074000);
    CHECK_EQ(band_cmd("433.000.000", &r, &out), BANDC_HZ);
    CHECK_EQ(out, 433000000);
    CHECK_EQ(band_cmd("1300.0", &r, &out), BANDC_RANGE);
    CHECK_EQ(band_cmd("99999999999", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("14.0741234", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("14.07.4", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("14..074", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd(".5", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("14.", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("14MHz", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd("", &r, &out), BANDC_BAD);
    CHECK_EQ(band_cmd(0, &r, &out), BANDC_BAD);
}

static void transmitting(void)
{
    struct band_cmd_radio tx = r;
    uint32_t out = 12345;

    tx.transmitting = 1;
    CHECK_EQ(band_cmd("20M", &tx, &out), BANDC_TX);
    CHECK_EQ(band_cmd("14074000", &tx, &out), BANDC_TX);
    CHECK_EQ(out, 12345);               /* nothing to tune given */
    CHECK_STR(band_cmd_text(BANDC_TX), "refused: transmitting (nothing retuned)");
    CHECK_STR(band_cmd_text(BANDC_KEY), "ok");
}

int main(void)
{
    keys();
    freqs();
    transmitting();
    return check_done("test_band_cmd");
}
