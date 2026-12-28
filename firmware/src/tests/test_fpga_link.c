/* fpga_link.c: every word ShackBox's ARM makes for Open705's FPGA design,
 * bit for bit. The words here are written out by hand from his design's
 * own description (fpga/rtl/scope_set.sv, trx.sv; fpga/model/scope.py),
 * not worked out with fpga_link.c's arithmetic: when a build of his
 * changes a word, this test and fpga_link.c change, and nothing else
 * (tools/test_fpga_link.py). */
#include "host.h"
#include "../drivers/fpga_link.c"

static void formats(void)
{
    CHECK_EQ(fpga_link_formats(), 0x1A000001u);
    CHECK_EQ(radio_fpga_ours, 0);               /* stock's FPGA until someone says otherwise */
}

/* the 00 word: bit 23 is transmit, and only @tx sets it */
static void word00(void)
{
    CHECK_EQ(FPGA_LINK_TX, 0x00800000u);
    /* the words of radio.c's transmit sequence, as stock sends them: dd is
     * the mode's byte, 03 << 8 here */
    CHECK_EQ(fpga_link_word00(0, 0x00000002 | 0x0300), 0x00000302u);    /* before: receive still */
    CHECK_EQ(fpga_link_word00(1, 0x00000002 | 0x0300), 0x00800302u);    /* transmit */
    CHECK_EQ(fpga_link_word00(1, 0x00000412 | 0x0300), 0x00800712u);    /* transmit, the audio on */
    CHECK_EQ(fpga_link_word00(0, 0x00000006 | 0x0300), 0x00000306u);    /* receive again */
    CHECK_EQ(fpga_link_word00(0, 0x00400006 | 0x0300), 0x00400306u);    /* a receive mode's word */
    /* nothing but the bit differs, whatever the rest */
    for (uint32_t rest = 0; rest < 0x00800000u; rest += 0x1234F) {
        CHECK_EQ(fpga_link_word00(0, rest), rest);
        CHECK_EQ(fpga_link_word00(1, rest), rest | 0x00800000u);
        CHECK_EQ(fpga_link_word00(0, rest) >> 23, 0u);          /* a 00 word, not transmitting */
        CHECK_EQ(fpga_link_word00(1, rest) >> 24, 0u);          /* still a 00 word */
        CHECK_EQ(fpga_link_word00(7, rest), rest | 0x00800000u);
    }
}

/* The line as radio.c drives it: every word through fpga_link_out (cmd()),
 * the forced off's word from fpga_link_force_off. what_line[] keeps what
 * went out, as the FPGA (fpga/rtl/trx.sv: transmits while the last 00
 * word had bit 23) and the SHARC see it. */
static uint32_t what_line[32];
static int line_n;

static void send(uint32_t w)
{
    if (line_n < 32)
        what_line[line_n++] = fpga_link_out(w);
}

/* radio_tx_force_off's part: the off word, if there is one to send */
static int force_off(int can_send)
{
    uint32_t w = fpga_link_force_off(0x00000002 | 0x0300);

    if (w && can_send)
        send(w);
    return w != 0;
}

/* the FPGA's view: transmitting after what went out */
static int fpga_keyed(void)
{
    for (int i = line_n; i-- > 0;)
        if (what_line[i] >> 24 == 0)
            return (what_line[i] & 0x00800000u) != 0;
    return 0;
}

static void key_up(void)
{
    line_n = 0;
    fpga_link_key_up();
    send(fpga_link_word00(0, 0x00000002 | 0x0300));
    send(fpga_link_word00(1, 0x00000002 | 0x0300));
    send(fpga_link_word00(1, 0x00000412 | 0x0300));
}

static void normal_off(void)
{
    send(fpga_link_word00(1, 0x00000002 | 0x0300));    /* tx_off's ramp down */
    send(0x020001A0u);
    send(fpga_link_word00(0, 0x00000006 | 0x0300));
}

static void forced_offs(void)
{
    /* nothing keyed: nothing to send */
    CHECK_EQ(fpga_link_keyed(), 0);
    CHECK_EQ(fpga_link_force_off(0x0302), 0u);

    /* keyed, then forced off: the 00 word with transmit clear goes out at once */
    key_up();
    CHECK_EQ(fpga_link_keyed(), 1);
    CHECK_EQ(fpga_keyed(), 1);
    CHECK_EQ(force_off(1), 1);
    CHECK_EQ(what_line[line_n - 1], 0x00000302u);
    CHECK_EQ(fpga_keyed(), 0);
    CHECK_EQ(fpga_link_keyed(), 0);
    /* a second forced off sends nothing (idempotent) */
    CHECK_EQ(force_off(1), 0);
    CHECK_EQ(line_n, 4);
    /* the radio task's tx_off afterwards does not key the FPGA again, not even for its ramp down */
    normal_off();
    CHECK_EQ(what_line[4], 0x00000302u);
    for (int i = 4; i < line_n; i++)
        CHECK_EQ(what_line[i] & 0x00800000u, 0u);
    CHECK_EQ(fpga_keyed(), 0);

    /* a normal off, then a forced one: nothing more goes out */
    key_up();
    normal_off();
    CHECK_EQ(what_line[3], 0x00800302u);        /* the ramp down kept, as stock */
    CHECK_EQ(fpga_keyed(), 0);
    CHECK_EQ(force_off(1), 0);
    CHECK_EQ(line_n, 6);

    /* forced off while the line was busy (an interrupt in the middle of
     * the radio task's word): not sent then; the task's next word of any
     * kind is followed by it, and a 00 word that would key again goes
     * out with transmit clear (tx_on still running, say) */
    key_up();
    CHECK_EQ(force_off(0), 1);
    CHECK_EQ(fpga_keyed(), 1);
    CHECK_EQ(fpga_link_off_due(), 1);
    send(fpga_link_word00(1, 0x00000412 | 0x0300));
    CHECK_EQ(what_line[line_n - 1], 0x00000712u);
    CHECK_EQ(fpga_keyed(), 0);
    CHECK_EQ(fpga_link_off_due(), 0);
    key_up();
    CHECK_EQ(force_off(0), 1);
    send(0x45800000u);                          /* not a 00 word: the off is still due */
    CHECK_EQ(fpga_link_off_due(), 1);
    CHECK_EQ(force_off(1), 1);
    CHECK_EQ(fpga_keyed(), 0);
    CHECK_EQ(fpga_link_off_due(), 0);

    /* the next key-up keys again */
    key_up();
    CHECK_EQ(fpga_keyed(), 1);
    CHECK_EQ(what_line[2], 0x00800712u);
    normal_off();
    CHECK_EQ(fpga_keyed(), 0);
}

static void scope_rate(void)
{
    static const struct { int khz; uint32_t w18, w19; } t[] = {
        /* 1 MHz: R 51 (64 512 / 51 = 1265 kHz, 1.26 spans), 51^4 needs 23
         * bits, less 6 is 17; the span 10000 x 100 Hz */
        { 1000, 0x18110033u, 0x19002710u },
        /* 50 kHz: R 1032, 1032^4 needs 41 bits, 35 */
        { 50, 0x18230408u, 0x190001F4u },
        /* all the ADC sees: R 1, nothing dropped */
        { 32256, 0x18000001u, 0x1904EC00u },
        /* the narrowest: R at its most, 16384 = 2^14, 56 bits, 50 */
        { 1, 0x18324000u, 0x1900000Au },
        { 5, 0x18302851u, 0x19000032u },        /* R 10321: 54 bits (10321^4 > 2^53), 48 = 0x30 */
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        uint32_t w[2] = { 0, 0 };

        fpga_link_scope_rate(t[i].khz, w);
        CHECK_EQ(w[0], t[i].w18);
        CHECK_EQ(w[1], t[i].w19);
    }
    /* every span the screen can ask for: an 18 and a 19 word, R 1 ..
     * 16384, the samples' rate at least 1.25 spans while R is not at its
     * end, and R^4 / 2^ss within 7 bits (what scope_set.sv's CIC keeps) */
    for (int khz = 1; khz <= 32256; khz++) {
        uint32_t w[2], r, ss;
        uint64_t r4;

        fpga_link_scope_rate(khz, w);
        r = w[0] & 0xFFFF;
        ss = w[0] >> 16 & 0xFF;
        r4 = (uint64_t)r * r * r * r;
        CHECK_EQ(w[0] >> 24, 0x18u);
        CHECK_EQ(w[1] >> 24, 0x19u);
        CHECK_EQ(w[1] & 0xFFFFFF, (uint32_t)khz * 10);
        CHECK(r >= 1 && r <= 16384);
        CHECK(r == 16384 || (uint64_t)khz * 1000 * 5 * r <= 64512000ull * 4);
        CHECK(r == 1 || (uint64_t)khz * 1000 * 5 * (r + 1) > 64512000ull * 4 || r == 16384);
        CHECK(ss < 64 && (r4 >> ss) <= 64);
        CHECK(ss == 0 || (r4 >> ss) > 16);
    }
}

static void scope_centre(void)
{
    /* below 25 MHz the ADC sees the station where it is */
    CHECK_EQ(fpga_link_adc_hz(7100000, 7100000), 7100000u);
    CHECK_EQ(fpga_link_adc_hz(7150000, 7100000), 7150000u);
    CHECK_EQ(fpga_link_scope_centre(7100000, 7100000), 0x166C5660u);
    /* 25 bits of Hz: bit 24 makes it a 17 word */
    CHECK_EQ(fpga_link_scope_centre(20000000, 20000000), 0x17312D00u);
    CHECK_EQ(fpga_link_scope_centre(16777215, 14000000), 0x16FFFFFFu);
    CHECK_EQ(fpga_link_scope_centre(16777216, 14000000), 0x17000000u);
    CHECK_EQ(fpga_link_scope_centre(0, 100000), 0x16000000u);
    /* from 25 MHz up: 25 162 000 Hz + the tuned frequency's part below
     * 1 MHz, and the window's offset from the tuned frequency kept */
    CHECK_EQ(fpga_link_adc_hz(145500000, 145500000), 25662000u);
    CHECK_EQ(fpga_link_scope_centre(145500000, 145500000), 0x17879230u);
    CHECK_EQ(fpga_link_adc_hz(145600000, 145500000), 25762000u);
    CHECK_EQ(fpga_link_adc_hz(145400000, 145500000), 25562000u);
    CHECK_EQ(fpga_link_adc_hz(433000000, 433000000), 25162000u);
    CHECK_EQ(fpga_link_adc_hz(24999999, 24999999), 24999999u);
    CHECK_EQ(fpga_link_adc_hz(25000000, 25000000), 25162000u);
    /* that is where the station is: the oscillator 39.35 MHz above its MHz
     * part, and the ADC (64.512 MHz) folding what comes out */
    for (uint32_t hz = 25000000; hz < 470000000u; hz += 1234567) {
        uint32_t lo = hz - hz % 1000000u + 39350000u;

        CHECK_EQ(fpga_link_adc_hz(hz, hz), 64512000u - (lo - hz));
    }
}

static void scope_clamp(void)
{
    CHECK_EQ(FPGA_LINK_TOP_HZ, 32256000u);
    CHECK_EQ(FPGA_LINK_MIX_HZ, 25000000u);
    CHECK_EQ(fpga_link_scope_max_khz(), 32256);
    /* inside: left alone */
    CHECK_EQ(fpga_link_scope_clamp(7100000, 7100000, 1000000), 7100000u);
    /* past the bottom, past the top: pushed back in whole */
    CHECK_EQ(fpga_link_scope_clamp(200000, 200000, 1000000), 500000u);
    CHECK_EQ(fpga_link_scope_clamp(32000000, 14000000, 1000000), 31756000u);
    CHECK_EQ(fpga_link_scope_clamp(24900000, 24900000, 20000000), 22256000u);
    /* as wide as all there is, or wider: the middle */
    CHECK_EQ(fpga_link_scope_clamp(7100000, 7100000, 32256000), 16128000u);
    CHECK_EQ(fpga_link_scope_clamp(7100000, 7100000, 40000000), 16128000u);
    /* from 25 MHz up, in the ADC's terms: 145.5 MHz is seen at
     * 25 662 000 Hz, a 1 MHz window fits; a 20 MHz one is pushed down by
     * 25 662 000 + 10 000 000 - 32 256 000 = 3 406 000 Hz */
    CHECK_EQ(fpga_link_scope_clamp(145500000, 145500000, 1000000), 145500000u);
    CHECK_EQ(fpga_link_scope_clamp(145500000, 145500000, 20000000), 142094000u);
    /* whatever is asked, the window as the ADC sees it lies in 0 .. top */
    for (uint32_t hz = 30000; hz < 470000000u; hz += 1234567)
        for (uint32_t span = 1000; span <= 32256000u; span *= 2) {
            uint32_t c = fpga_link_scope_clamp(hz, hz, span);
            uint32_t a = fpga_link_adc_hz(c, hz);

            CHECK(a >= span / 2 && a + span / 2 <= FPGA_LINK_TOP_HZ);
        }
}

static void test_streams(void)
{
    CHECK_EQ(FPGA_LINK_ID_LISTEN, 0x4C530002u);         /* "LS", design 00, step 02 */
    CHECK_EQ(FPGA_LINK_ID_PATTERNS, 0x4C530500u);
    CHECK_EQ(FPGA_LINK_SNAP_FIRST, 0x5Au);
    CHECK_EQ(FPGA_LINK_SNAP_NEXT, 0x5Bu);
}

int main(void)
{
    formats();
    word00();
    forced_offs();
    scope_rate();
    scope_centre();
    scope_clamp();
    test_streams();
    return check_done("test_fpga_link");
}
