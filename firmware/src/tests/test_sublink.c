/* sublink.c: frames from the sub-CPU into its register block */
#include "host.h"
#include "../drivers/sublink.c"

static int take(const uint8_t *b, int n)
{
    return take_frame(b, n);
}
#define TAKE(...) take((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

int main(void)
{
    CHECK_EQ(TAKE(0xFC, 0x00, 0x71, 0x4D, 0x70, 0xFE), 1);
    CHECK_EQ(regs[0], 0x71);
    CHECK_EQ(regs[2], 0x70);

    /* a value of 0xF0 or more as "ff <low nibble>" */
    CHECK_EQ(TAKE(0xFC, 0x33, 0xFF, 0x05, 0x08, 0xFE), 1);
    CHECK_EQ(regs[0x33], 0xF5);
    CHECK_EQ(regs[0x34], 0x08);

    /* idle bytes before the start: skipped */
    CHECK_EQ(TAKE(0xFF, 0xFF, 0xFC, 0x34, 0x01, 0xFE), 1);
    CHECK_EQ(regs[0x34], 0x01);

    /* not a frame: nothing changes */
    CHECK_EQ(TAKE(0xFC, 0x34, 0x02, 0x03), 0);          /* no end byte */
    CHECK_EQ(TAKE(0xFC, 0xFE), 0);                      /* too short */
    CHECK_EQ(TAKE(0xFF, 0xFF, 0xFF), 0);                /* only idle */
    CHECK_EQ(regs[0x34], 0x01);

    /* no values; values past the block are dropped */
    CHECK_EQ(TAKE(0xFC, 0x10, 0xFE), 1);
    CHECK_EQ(TAKE(0xFC, SUBLINK_REGS - 1, 0x11, 0x22, 0xFE), 1);
    CHECK_EQ(regs[SUBLINK_REGS - 1], 0x11);

    /* "ff" as the last value has no nibble after it: taken as 0xFF */
    CHECK_EQ(TAKE(0xFC, 0x20, 0xFF, 0xFE), 1);
    CHECK_EQ(regs[0x20], 0xFF);
    CHECK(sublink_regs() == regs);

    /* the start: the sub-CPU reset first, as stock (SCRES, P10_7: latch
     * low, an output 10 ms, an input again, 10 ms), then the frames */
    {
        uint32_t t0 = host_ticks;

        sublink_start();
        CHECK_EQ(stats.resets, 1);
        CHECK_EQ(REG32(0xFCFE3128), 0x00800000);    /* PSR10: the latch low */
        CHECK_EQ(REG32(0xFCFE3828), 0x00800080);    /* PMSR10: released, an input */
        CHECK_EQ(REG16(0xFCFE3428) & 0x80, 0);      /* PMC10: a GPIO */
        CHECK(host_ticks - t0 >= 20 * TICKS_PER_MS);
        CHECK(stats.sent > 0);                      /* the start frames after it */
    }

    /* the radio init asked again (the V/UHF LO after a cold start): one
     * frame, register 13 = 01 (SUBCPU.md 2.7: bit 0 the radio init alone,
     * not the report header of the start's 03), no reset of the sub-CPU */
    {
        unsigned sent = stats.sent, resets = stats.resets;
        unsigned k;

        sublink_radio_init();
        CHECK_EQ(stats.sent, sent + 1);
        CHECK_EQ(stats.resets, resets);
        CHECK_EQ(stats.radio_inits, 1);
        k = (recent_i - 1) % NRECENT;
        CHECK_EQ(recent[k].n, 4);
        CHECK_EQ(recent[k].b[0], 0xFC);
        CHECK_EQ(recent[k].b[1], 13);
        CHECK_EQ(recent[k].b[2], 0x01);
        CHECK_EQ(recent[k].b[3], 0xFE);
    }
    /* the PA's supply and thermistor as one word each: a count that goes
     * up with every report, << 16 | the value (sublink.h). Bruce's radio
     * after a transmission, 2026-12-26: VDL 645, THML 91 */
    {
        static const uint8_t now[] = { 0xFC, 0x20, 0x7F, 0x07, 0x7F, 0x07, 0x7F, 0x07, 0x7F, 0x06, 0x41, 0x05,
                                       0x05, 0x00, 0x5B, 0x07, 0x38, 0x05, 0x1C, 0x06, 0x2E, 0xFE };
        uint32_t v, h;

        CHECK_EQ(sublink_thml(), 0);                    /* none in the frames above */
        CHECK_EQ(sublink_vdl(), 0);
        CHECK_EQ(take(now, sizeof now), 1);
        CHECK_EQ(sublink_vdl(), 1u << 16 | 645);
        CHECK_EQ(sublink_thml(), 1u << 16 | 91);
        CHECK_EQ(take(now, sizeof now), 1);             /* the same again: new all the same */
        CHECK_EQ(sublink_vdl(), 2u << 16 | 645);
        CHECK_EQ(sublink_thml(), 2u << 16 | 91);
        /* one of them alone */
        CHECK_EQ(TAKE(0xFC, 0x2B, 0x04, 0x56, 0xFE), 1);
        CHECK_EQ(sublink_thml(), 3u << 16 | 598);
        CHECK_EQ(sublink_vdl(), 2u << 16 | 645);
        CHECK_EQ(TAKE(0xFC, 0x29, 0x05, 0x02, 0xFE), 1);
        CHECK_EQ(sublink_vdl(), 3u << 16 | 642);
        CHECK_EQ(sublink_thml(), 3u << 16 | 598);
        /* half of one, other bytes, no frame: not new */
        v = sublink_vdl(), h = sublink_thml();
        TAKE(0xFC, 0x2B, 0x07, 0xFE);
        TAKE(0xFC, 0x2C, 0x07, 0x07, 0xFE);
        TAKE(0xFC, 0x2A, 0x07, 0xFE);
        TAKE(0xFC, 0x27, 0x07, 0x07, 0xFE);
        TAKE(0xFC, 0x33, 0x0F, 0x08, 0xFE);
        TAKE(0xFC, 0x2B, 0x07, 0x7F);
        CHECK_EQ(sublink_vdl(), v);
        CHECK_EQ(sublink_thml(), h);
        /* no sample yet */
        TAKE(0xFC, 0x29, 0x07, 0x7F, 0x07, 0x7F, 0xFE);
        CHECK_EQ(sublink_thml(), 4u << 16 | 1023);
        CHECK_EQ(sublink_vdl(), 4u << 16 | 1023);
        /* round: 65535, then 1, never 0 ("none yet") */
        for (int i = 4; i < 65535; i++)
            TAKE(0xFC, 0x29, 0x05, 0x02, 0x00, 0x5B, 0xFE);
        CHECK_EQ(sublink_thml(), 65535u << 16 | 91);
        TAKE(0xFC, 0x29, 0x05, 0x02, 0x00, 0x5B, 0xFE);
        CHECK_EQ(sublink_thml(), 1u << 16 | 91);
        CHECK_EQ(sublink_vdl(), 1u << 16 | 642);
        /* how old each is: since ITS last report, whole frames only */
        host_ticks += 700 * TICKS_PER_MS;
        CHECK_EQ(sublink_vdl_age() / 10, 70);
        TAKE(0xFC, 0x2B, 0x00, 0x5B, 0xFE);
        CHECK_EQ(sublink_thml_age(), 0);
        host_ticks += 300 * TICKS_PER_MS;
        CHECK_EQ(sublink_thml_age() / 10, 30);
        CHECK_EQ(sublink_vdl_age() / 10, 100);
        TAKE(0xFC, 0x2B, 0x00, 0xFE);
        CHECK_EQ(sublink_thml_age() / 10, 30);
    }
    return check_done("test_sublink");
}
