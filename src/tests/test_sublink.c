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
    return check_done("test_sublink");
}
