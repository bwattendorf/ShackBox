/* The audio codecs' detection: the SHARC's decision from the FLAG pin and
 * the I2C probe (src/dsp/codec_pick.c), its DB000025 word, and the ARM's
 * log text for that word (drivers/codec_info.c). */
#include "host.h"
#include "../dsp/codec_pick.c"
#include "../drivers/codec_info.c"

static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        const char *a = s, *b = part;

        while (*b && *a == *b)
            a++, b++;
        if (!*b)
            return 1;
    }
    return 0;
}

/* Every pin and probe result: the choice and the flags, from the rules
 * (codec_pick.h) and not from a table of the answers. */
static void decisions(void)
{
    for (int pin = 0; pin < 2; pin++)
        for (int a12 = 0; a12 < 2; a12++)
            for (int a18 = 0; a18 < 2; a18++) {
                int r = codec_pick(pin, a12, a18);
                int one = a12 != a18;           /* exactly one answered */
                int ak = (r & CP_AK) != 0;
                int flags = r & (CP_DISAGREE | CP_NONE | CP_BOTH);

                /* the raw inputs are kept */
                CHECK_EQ((r & CP_PIN) != 0, pin);
                CHECK_EQ((r & CP_ACK12) != 0, a12);
                CHECK_EQ((r & CP_ACK18) != 0, a18);
                /* the pin's kind, whatever the probe found (upstream's
                   rule, va3bpf/Open705 92e8208: the pin decides) */
                CHECK_EQ(ak, pin);
                /* at most one flag; none exactly when the probe agrees */
                CHECK(flags == 0 || flags == CP_DISAGREE || flags == CP_NONE || flags == CP_BOTH);
                CHECK_EQ(flags == 0, one && a12 == pin);
                CHECK_EQ((flags & CP_DISAGREE) != 0, one && a12 != pin);
                CHECK_EQ((flags & CP_NONE) != 0, !a12 && !a18);
                CHECK_EQ((flags & CP_BOTH) != 0, a12 && a18);
                /* any true value counts as true */
                CHECK_EQ(codec_pick(pin * 5, a12 * 7, a18 * 9), r);
                /* nothing outside the defined bits */
                CHECK_EQ(r & ~(CP_DETAIL | CP_AK), 0);
            }
}

/* The DB000025 word: each codec's bits in its own place, the other's kept */
static void status_word(void)
{
    int usb = codec_pick(1, 1, 0), spk = codec_pick(0, 0, 1);
    int w = codec_status(0, CS_USB, usb);

    CHECK_EQ(w & 1, 1);
    CHECK_EQ(w & 2, 0);
    CHECK(w & CS_PROBED);
    CHECK_EQ(w >> CS_SHIFT(CS_USB) & CP_DETAIL, usb & CP_DETAIL);
    w = codec_status(w, CS_SPK, spk);
    CHECK_EQ(w & 3, 1);                         /* USB AK4951, speaker 0x18 */
    CHECK_EQ(w >> CS_SHIFT(CS_USB) & CP_DETAIL, usb & CP_DETAIL);
    CHECK_EQ(w >> CS_SHIFT(CS_SPK) & CP_DETAIL, spk & CP_DETAIL);
    CHECK_EQ(w & ~0xFFFF, 0);                   /* below the 0x10000 marker */
    /* a second probe of the same codec replaces its bits */
    w = codec_status(w, CS_USB, codec_pick(0, 0, 0));
    CHECK_EQ(w & 1, 0);
    CHECK_EQ(w >> CS_SHIFT(CS_USB) & CP_DETAIL, CP_NONE);
    CHECK_EQ(w >> CS_SHIFT(CS_SPK) & CP_DETAIL, spk & CP_DETAIL);
    /* the two fields and the low bits do not overlap */
    CHECK_EQ((CP_DETAIL << CS_SHIFT(CS_USB)) & (CP_DETAIL << CS_SHIFT(CS_SPK)), 0);
    CHECK_EQ((CP_DETAIL << CS_SHIFT(CS_USB)) & 7, 0);
    /* the values status.c documents for the two builds */
    CHECK_EQ(codec_status(codec_status(0, CS_USB, codec_pick(1, 1, 0)), CS_SPK, codec_pick(1, 1, 0)), 0x0C37);
    CHECK_EQ(codec_status(codec_status(0, CS_USB, codec_pick(0, 0, 1)), CS_SPK, codec_pick(0, 0, 1)), 0x1044);
}

/* The ARM's text for every case, for both codecs */
static void text(void)
{
    char line[160];

    CHECK(codec_info_is_answer(0x00010003u));
    CHECK(codec_info_is_answer(0x0001FFFFu));
    CHECK(!codec_info_is_answer(0x1C600000u));  /* an S-meter word */
    CHECK(!codec_info_is_answer(0xF1445350u));  /* a version word */
    CHECK(!codec_info_is_answer(0x40000144u));  /* DB000023's answer */

    for (int which = 0; which < 2; which++)
        for (int pin = 0; pin < 2; pin++)
            for (int a12 = 0; a12 < 2; a12++)
                for (int a18 = 0; a18 < 2; a18++) {
                    int r = codec_pick(pin, a12, a18);
                    uint32_t w = 0x10000u | (uint32_t)codec_status(0, which, r);
                    int warn = codec_info_text(w, which, line, sizeof line);
                    int ak = (r & CP_AK) != 0;

                    CHECK(has(line, which ? "speaker (IC251)" : "USB (IC301)"));
                    CHECK(has(line, ak ? "AK4951 at 0x12" : "at 0x18"));
                    CHECK_EQ(warn, (r & (CP_DISAGREE | CP_NONE | CP_BOTH)) != 0);
                    CHECK_EQ(has(line, "I2C probe agree)"), !warn);
                    CHECK_EQ(has(line, "disagree"), (r & CP_DISAGREE) != 0);
                    /* the set-up's kind first, by the pin: never "by the I2C probe" */
                    CHECK(!has(line, "by the I2C probe"));
                    CHECK_EQ(has(line, "by the pin"), (r & (CP_DISAGREE | CP_NONE | CP_BOTH)) != 0);
                    CHECK_EQ(has(line, "no I2C answer"), (r & CP_NONE) != 0);
                    CHECK_EQ(has(line, "both 0x12 and 0x18"), (r & CP_BOTH) != 0);
                    /* the other codec's line does not read this one's
                       bits: its own are 0 (not chosen as an AK4951, no
                       flags) */
                    CHECK_EQ(codec_info_text(w, !which, line, sizeof line), 0);
                    CHECK(has(line, which ? "USB (IC301)" : "speaker (IC251)"));
                    CHECK(has(line, "at 0x18 (pin and I2C probe agree)"));
                }

    /* the two builds, as status.c gives them */
    CHECK_EQ(codec_info_text(0x10C37u, 0, line, sizeof line), 0);
    CHECK_STR(line, "codec USB (IC301): AK4951 at 0x12 (pin and I2C probe agree)");
    CHECK_EQ(codec_info_text(0x10C37u, 1, line, sizeof line), 0);
    CHECK_STR(line, "codec speaker (IC251): AK4951 at 0x12 (pin and I2C probe agree)");
    CHECK_EQ(codec_info_text(0x11044u, 1, line, sizeof line), 0);
    CHECK(has(line, "TLV320AIC310x-like codec at 0x18 (pin and I2C probe agree)"));
    /* a program without the probe: the pins alone, no warning */
    CHECK_EQ(codec_info_text(0x10003u, 0, line, sizeof line), 0);
    CHECK(has(line, "AK4951 at 0x12 (by the pin only"));
    CHECK_EQ(codec_info_text(0x10000u, 1, line, sizeof line), 0);
    CHECK(has(line, "at 0x18 (by the pin only"));
    /* cut to the buffer, still ended */
    codec_info_text(0x10C37u, 0, line, 10);
    CHECK_EQ(strlen(line), 9);
}

int main(void)
{
    decisions();
    status_word();
    text();
    return check_done("test_codec_detect");
}
