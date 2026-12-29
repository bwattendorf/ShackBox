/* SET > System Check's lines (app/sys_check.c): a healthy radio has none
 * bad, each fault is said on its own line, nothing is called bad before the
 * parts had time to answer, and what is normal is never called bad. */
#include <stdlib.h>
#include "host.h"
#include "../app/sys_check.c"

static struct sys_check_row r[SC_N];
static int first;

static struct sys_check_in good(void)
{
    struct sys_check_in in;

    memset(&in, 0, sizeof in);
    in.up_ms = 60000;
    in.card_present = in.card_open = 1;
    in.card_info = "SDHC, FAT32";
    for (int i = 0; i < 3; i++)
        in.dsp_state[i] = DSP_GOOD;
    in.dsp_line[0] = "Flash  ID 9d 60 15  IS25LP016D, 0 ms";
    in.dsp_line[1] = "FPGA   ok, SD, 464196 bytes, 99 ms";
    in.dsp_line[2] = "SHARC  running, SD, 100000 bytes, 80 ms";
    in.dsp_ours = 1;
    in.codec = 1;
    in.codec_word = CS_PROBED;
    in.rx_words = 1000;
    in.charger_ok = 1;
    in.percent = 82;
    in.vbat_mv = 7914;
    in.r_mohm = -1;
    in.gps_on = in.gps_answering = 1;
    return in;
}

static int bad(const struct sys_check_in *in)
{
    sys_check_rows(in, r);
    return sys_check_bad(r, &first);
}

/* one thing wrong: that line alone bad */
static void only(const struct sys_check_in *in, int which)
{
    CHECK_EQ(bad(in), 1);
    CHECK_EQ(first, which);
}

int main(void)
{
    struct sys_check_in in = good(), x;

    CHECK_EQ(bad(&in), 0);
    CHECK_EQ(first, -1);
    for (int i = 0; i < SC_N; i++)
        CHECK_EQ(r[i].state, SC_GOOD);
    CHECK_STR(r[SC_CARD].text, "SDHC, FAT32");
    CHECK_STR(r[SC_FPGA].text, "ok, SD, 464196 bytes, 99 ms");
    CHECK_STR(r[SC_BATT].text, "82%, 7.91 V");
    in.r_mohm = 180;
    bad(&in);
    CHECK_STR(r[SC_BATT].text, "82%, 7.91 V, inside about 180 mOhm");

    in = good(); in.card_bad = 1; only(&in, SC_CARD);
    in = good(); in.card_open = 0; in.card_info = "not FAT"; only(&in, SC_CARD);
    CHECK_STR(r[SC_CARD].text, "not FAT");
    in = good(); in.dsp_state[0] = DSP_BAD; only(&in, SC_FLASH);
    in = good(); in.dsp_state[1] = DSP_BAD; only(&in, SC_FPGA);
    in = good(); in.dsp_state[2] = DSP_BAD; only(&in, SC_DSP);
    in = good(); in.codec = 0; only(&in, SC_CODEC);
    in = good(); in.codec_word |= CP_NONE << CS_SHIFT(1); only(&in, SC_CODEC);
    CHECK_STR(r[SC_CODEC].text, "the speaker chip does not answer");
    in = good(); in.codec_word |= CP_NONE << CS_SHIFT(0); only(&in, SC_CODEC);
    CHECK_STR(r[SC_CODEC].text, "the USB chip does not answer");
    in = good(); in.rx_words = 0; only(&in, SC_RX);
    in = good(); in.charger_ok = 0; only(&in, SC_BATT);

    /* normal, or not known: never bad */
    in = good(); in.card_open = in.card_present = 0; CHECK_EQ(bad(&in), 0); CHECK_EQ(r[SC_CARD].state, SC_NOTE);
    in = good(); in.dsp_ours = 0; in.codec = -1; CHECK_EQ(bad(&in), 0); CHECK_EQ(r[SC_DSP].state, SC_NOTE);
    in = good(); in.codec_word |= CP_DISAGREE << CS_SHIFT(1); CHECK_EQ(bad(&in), 0); CHECK_EQ(r[SC_CODEC].state, SC_NOTE);
    in = good(); in.codec_word = 0; CHECK_EQ(bad(&in), 0);
    in = good(); in.rx_quiet_ms = 60000; CHECK_EQ(bad(&in), 0); CHECK_EQ(r[SC_RX].state, SC_NOTE);
    in = good(); in.tx = 1; in.rx_quiet_ms = 60000; CHECK_EQ(bad(&in), 0); CHECK_EQ(r[SC_RX].state, SC_WAIT);
    in = good(); in.no_battery = 1; in.percent = -1; CHECK_EQ(bad(&in), 0);
    in = good(); in.gps_answering = 0; CHECK_EQ(bad(&in), 0);
    in = good(); in.gps_on = 0; CHECK_EQ(bad(&in), 0);

    /* just started, nothing answered yet: all waiting, none bad */
    memset(&x, 0, sizeof x);
    x.card_present = 1;
    x.codec = -1;
    x.percent = x.r_mohm = -1;
    CHECK_EQ(bad(&x), 0);
    x.up_ms = SC_START_MS;
    CHECK(bad(&x) > 0);

    srand(1);
    for (int n = 0; n < 100000; n++) {          /* any numbers: a state and a text for each */
        for (unsigned k = 0; k < sizeof x; k++)
            ((uint8_t *)&x)[k] = (uint8_t)rand();
        x.card_info = n & 1 ? 0 : "a card with a very long description of itself, longer than the line has room for it";
        for (int k = 0; k < 3; k++)
            x.dsp_line[k] = n & 2 ? 0 : n & 4 ? "" : "SHARC";
        bad(&x);
        for (int k = 0; k < SC_N; k++)
            CHECK(r[k].state >= SC_WAIT && r[k].state <= SC_BAD && strlen(r[k].text) < SC_TEXT);
    }
    return check_done("test_sys_check");
}
