/* A start of the radio with SET > Function > Transmit remembered (Bruce,
 * 2026-12-26): what turns it on, and that nothing keys by itself then.
 *   - every value of the settings' byte: ON for TXG_SAVED_ON alone, never
 *     for the 1 older builds wrote; every one as an older build reads it;
 *   - every keying source there is at a power-on with Transmit left ON and
 *     everything of its own left ON: refused until a hand touched the radio
 *     since the start, but for the PTTs' and the key's own fresh press;
 *   - a PTT, a paddle, a Bluetooth headset's line, a mic key, a front key
 *     or the screen held since the start: no press, no touch;
 *   - the release's FPGA design, known by its SHA-256 alone.
 * tools/test_tx_paths.py checks that radio.c, main.c and the app kit go
 * through these. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/tx_enable.c"
#include "../drivers/ptt_line.h"
#include "../app/fpga_choice.h"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static const char *const names[TXG_SRC_N] = {
    "mic PTT", "BT PTT", "console tx on", "BK-IN paddle, key", "VOX", "automatic", "FT8", "WSPR",
    "APRS beacon", "digipeater", "packet, BBS", "CW keyer, beacon", "web PTT", "RTTY", "PSK", "FSK Hell",
    "sweep", "sweep ID", "timed APRS", "FT4", "SSTV", "JT65", "Olivia", "DV memory", "DV reply",
    "Feld Hell", "DTMF", "voice memory", "ARDOP", "PC TX (USB)", "XARA", "hotspot", "JS8", "DV picture",
    "tuner", "JT9",
};

/* the power-on, as app/main.c card_ready: the statics' own values are
 * checked by at_power_on() first */
static void start(uint8_t saved)
{
    struct settings s;
    char t[64];

    memset(&s, 0, sizeof s);
    s.tx_enable = saved;
    tx_guard_init();
    tx_enable_load(&s);
    CHECK_EQ(tx_guard_enabled(), 0);    /* until the rest is loaded */
    tx_enable_remember(&s);
    while (tx_guard_note(t, sizeof t))
        ;
}

static int asks(int src)
{
    int fm = src == TXG_SRC_BBS;        /* the BBS's AUTO: its exception's own segment */

    return fm ? tx_guard_may_key(src, MHZ(145.61), RADIO_FM, 0) : tx_guard_may_key(src, MHZ(146.52), RADIO_FM, 0);
}

static void at_power_on(void)
{
    /* the firmware calls no tx_guard_init: .bss */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_hand(), 0);
    CHECK_EQ(tx_guard_idle_ms(), 0xFFFFFFFFu);
    CHECK_EQ(tx_guard_touched_within(0xFFFFFFFFu), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    tx_guard_set_enabled(1);
    tx_guard_clock(60000);                      /* its gap, counted from power-on */
    CHECK_EQ(asks(TXG_SRC_AUTO), TXG_OK);       /* no touch asked for (Bruce, 2026-12-29) */
    CHECK_EQ(tx_guard_raw_ok(1), 1);
}

/* what the builds before this one take as ON (their tx_guard_enabled_of,
 * v0.6.0-beta.0 to beta.3, the int16 builds: saved == 1) */
static int older_on(int saved)
{
    return saved == 1;
}

static void every_byte(void)
{
    int on = 0;

    for (int b = 0; b < 256; b++) {
        start((uint8_t)b);
        CHECK_EQ(tx_guard_enabled(), b == TXG_SAVED_ON);
        if (tx_guard_enabled())
            on++;
        /* an app never takes the file's byte, whatever it is */
        {
            struct settings s;

            memset(&s, 0, sizeof s);
            s.tx_enable = (uint8_t)b;
            tx_guard_init();
            tx_enable_load_carried(&s, 0);
            CHECK_EQ(tx_guard_enabled(), 0);
        }
    }
    CHECK_EQ(on, 1);
    CHECK(TXG_SAVED_ON != 1 && TXG_SAVED_ON != 0 && TXG_SAVED_ON <= 0xFF);
    CHECK_EQ(older_on(TXG_SAVED_ON), 0);        /* an older build: OFF */
    /* the menu writes it, and 0; and it comes back as left, OFF too */
    {
        struct settings s;

        memset(&s, 0, sizeof s);
        s.tx_enable = 1;                /* an older build's file */
        start(s.tx_enable);
        CHECK_EQ(tx_guard_enabled(), 0);
        /* by the console's injected touch: ON now, not remembered */
        tx_enable_toggle(&s);
        CHECK_EQ(tx_guard_enabled(), 1);
        CHECK_EQ(s.tx_enable, 0);
        start(s.tx_enable);
        CHECK_EQ(tx_guard_enabled(), 0);
        tx_guard_operator();
        tx_guard_clock(TX_ENABLE_HAND_MS + 1);
        tx_enable_toggle(&s);
        CHECK_EQ(s.tx_enable, 0);       /* a hand too long ago is no hand now */
        /* by a hand: remembered */
        start(s.tx_enable);
        tx_guard_operator();
        tx_enable_toggle(&s);
        CHECK_EQ(tx_guard_enabled(), 1);
        CHECK_EQ(s.tx_enable, TXG_SAVED_ON);
        start(s.tx_enable);
        CHECK_EQ(tx_guard_enabled(), 1);
        tx_enable_toggle(&s);
        CHECK_EQ(s.tx_enable, 0);
        start(s.tx_enable);
        CHECK_EQ(tx_guard_enabled(), 0);
    }
}

/* everything a source could still have from before, on */
static void all_left_on(void)
{
    tx_guard_bbs_auto(1);
    tx_guard_hotspot_unattended(1);
    tx_guard_set_fdv_open(1);
}

static void every_source(void)
{
    printf("  power-on, Transmit left ON, no hand on the radio yet:\n");
    for (int src = -1; src <= TXG_SRC_N; src++) {
        int own = src == TXG_SRC_MIC || src == TXG_SRC_BT || src == TXG_SRC_KEY, sweep = src == TXG_SRC_SWEEP || src == TXG_SRC_SWEEP_ID || src == TXG_SRC_TUNE, first, held, later;

        start(TXG_SAVED_ON);
        CHECK_EQ(tx_guard_enabled(), 1);
        all_left_on();
        tx_guard_clock(10);
        first = asks(src);
        CHECK_EQ(first, sweep ? TXG_LOCKED : TXG_OK);
        /* an hour later the same: it does not come with time */
        for (int m = 0; m < 60; m++)
            tx_guard_clock(60000);
        CHECK_EQ(asks(src), sweep ? TXG_LOCKED : TXG_OK);
        /* the line held since the start: it does not key */
        start(TXG_SAVED_ON);
        all_left_on();
        tx_guard_ptt(1);
        tx_guard_key(1);
        CHECK_EQ(tx_guard_hand(), 0);
        held = asks(src);
        CHECK_EQ(held, own ? TXG_HELD_START : sweep ? TXG_LOCKED : TXG_OK);
        /* a hand on the radio: as ever */
        start(TXG_SAVED_ON);
        all_left_on();
        tx_guard_operator();
        later = asks(src);
        CHECK_EQ(later, first);
        if (src >= 0 && src < TXG_SRC_N)
            printf("    %-18s %-26s held: %-26s touched: %s\n", names[src], first ? tx_guard_why_text(first) : "keys",
                   tx_guard_why_text(held), later ? tx_guard_why_text(later) : "as before");
    }
    /* an armed mode needs a press just now: none at a start (gen_tx_arm,
       dv_send), nor a session; the raw writes ask for none */
    start(TXG_SAVED_ON);
    CHECK_EQ(tx_guard_touched_within(3000), 0);
    CHECK_EQ(tx_guard_ardop_session(1), TXG_NO_OPERATOR);
    CHECK_EQ(tx_guard_pctx_session(1), TXG_NO_OPERATOR);
    CHECK_EQ(tx_guard_xara_session(1), TXG_NO_OPERATOR);
    CHECK_EQ(tx_guard_raw_ok(1), 1);
    tx_guard_operator();
    CHECK_EQ(tx_guard_touched_within(3000), 1);
    CHECK_EQ(tx_guard_raw_ok(1), 1);
    /* Transmit left OFF: that, first, for all */
    start(0);
    for (int src = -1; src <= TXG_SRC_N; src++)
        CHECK_EQ(asks(src), TXG_TX_OFF);
}

/* the lines, as radio.c asks them: @down polls of 10 ms held from the
 * start, then let go 5, then pressed 5. The poll of the first press edge
 * granted, -1 none */
static int ptt_keys_at(int down, int *touched)
{
    struct ptt_line l = PTT_LINE_INIT;
    int at = -1, held = 0;
    uint32_t now = 0xFFFFFFF0u;         /* ticks wrap */

    start(TXG_SAVED_ON);
    for (int k = 0; k < down + 10; k++, now += 10) {
        int e = ptt_line_poll(&l, k < down || k >= down + 5, now, 20);

        if (e >= 0)
            held = e;
        if (ptt_line_known(&l))
            tx_guard_ptt(held);
        if (k < down && tx_guard_hand())
            *touched = 1;
        if (e == 1 && asks(TXG_SRC_MIC) == TXG_OK && at < 0)
            at = k;
    }
    return at;
}

static void lines(void)
{
    int touched = 0;

    /* held through the start, for any time: only the fresh press keys, and
       only it is a touch */
    for (int down = 3; down < 40; down++) {
        CHECK_EQ(ptt_keys_at(down, &touched), down + 7);
        CHECK_EQ(touched, 0);
    }
    /* a blip shorter than the debounce at the start is nothing */
    CHECK_EQ(ptt_keys_at(1, &touched), 8);
    CHECK_EQ(ptt_keys_at(0, &touched), 7);
    CHECK_EQ(touched, 0);
    /* a stuck PTT is no press, and keys nothing itself */
    start(TXG_SAVED_ON);
    tx_guard_ptt(1);
    CHECK_EQ(asks(TXG_SRC_BT), TXG_HELD_START);
    tx_guard_ptt(0);
    CHECK_EQ(tx_guard_hand(), 0);       /* letting go is no press */
    tx_guard_ptt(1);
    CHECK_EQ(tx_guard_hand(), 1);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);
    CHECK_EQ(asks(TXG_SRC_CW), TXG_OK);
    /* the KEY jack: shorted since the start (a mono plug, a stuck paddle) */
    start(TXG_SAVED_ON);
    for (int k = 0; k < 100; k++) {
        tx_guard_key(3);
        CHECK_EQ(asks(TXG_SRC_KEY), TXG_HELD_START);
    }
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);        /* the mic's own line is another */
    for (int k = 0; k < 50; k++) {      /* a stuck, noisy line: open for a few readings, then closed again */
        for (int o = 0; o < k % TXG_KEY_OPEN_POLLS; o++)
            tx_guard_key(0);
        CHECK_EQ(asks(TXG_SRC_KEY), TXG_HELD_START);
        tx_guard_key(1);
        CHECK_EQ(asks(TXG_SRC_KEY), TXG_HELD_START);
    }
    for (int k = 0; k < TXG_KEY_OPEN_POLLS; k++)
        tx_guard_key(0);
    tx_guard_key(1);
    CHECK_EQ(asks(TXG_SRC_KEY), TXG_OK);
    for (int k = 0; k < 20; k++) {      /* let go once: every dot at once from here on */
        tx_guard_key(0);
        tx_guard_key(1);
        CHECK_EQ(asks(TXG_SRC_KEY), TXG_OK);
    }
    start(TXG_SAVED_ON);                /* its first reading open, the next closed: noise, not a press */
    tx_guard_key(0);
    tx_guard_key(1);
    CHECK_EQ(asks(TXG_SRC_KEY), TXG_HELD_START);
    /* an online update at work: nobody keys, the operator either */
    start(TXG_SAVED_ON);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);
    tx_guard_card_work(1);
    for (int src = 0; src < TXG_SRC_N; src++)
        CHECK(asks(src) != TXG_OK);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_CARD_WORK);
    CHECK(tx_guard_why_text(TXG_CARD_WORK)[0] != 0);
    tx_guard_card_work(0);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);
    /* the console's raw words say why not */
    start(TXG_SAVED_ON);
    CHECK(tx_guard_raw_why(1) == 0);            /* no touch asked for */
    CHECK_STR(tx_guard_raw_why(0), "the USB console only");
    start(0);
    CHECK_STR(tx_guard_raw_why(1), "transmit is off (SET > Function > Transmit)");
    start(TXG_SAVED_ON);
    tx_guard_operator();
    CHECK(tx_guard_raw_why(1) == 0);
    tx_guard_keyed(1);
    CHECK_STR(tx_guard_raw_why(1), "not while transmitting");
    tx_guard_keyed(0);
    /* a Bluetooth headset's: asserted while it is away, or since it
       connected, or told as pressed only a moment after; let go for the
       settle time and PTT_FRESH_POLLS polls, then the first press counts */
    {
        enum { S = PTT_LINK_SETTLE_MS };
        struct ptt_link p = { 0 };
        uint32_t t = 0xFFFFFF00u;       /* the clock's wrap in the way */

        for (int link = 1; link < 4; link++) {  /* connected, and again later: each time the same */
            for (int k = 0; k < 20; k++)
                CHECK_EQ(ptt_line_fresh(&p, 0, link - 1, 1, t++, S), 0);
            /* the button down through the connect, for long */
            for (int k = 0; k < 3 * S; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 0);
            for (int k = 0; k < PTT_FRESH_POLLS - 1; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 0, t++, S), 0);
            CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 0);        /* a glitch */
            for (int k = 0; k < PTT_FRESH_POLLS; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 0, t++, S), 0);
            CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 1);
            CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 1);
        }
        /* down through the connect, but told so only @late ms after it: no
           press, however long; let go and pressed again: one */
        for (int late = 0; late < S; late += 50) {
            int link = 100 + late;

            for (int k = 0; k <= late; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 0, t++, S), 0);
            for (int k = 0; k < 2 * S; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 0);
            for (int k = 0; k < PTT_FRESH_POLLS; k++)
                CHECK_EQ(ptt_line_fresh(&p, 1, link, 0, t++, S), 0);
            CHECK_EQ(ptt_line_fresh(&p, 1, link, 1, t++, S), 1);
        }
        /* a headset that tells only changes: nothing told since the connect,
           its first press after the settle time counts */
        for (int k = 0; k < S + 10; k++)
            CHECK_EQ(ptt_line_fresh(&p, 1, 7, 0, t++, S), 0);
        CHECK_EQ(ptt_line_fresh(&p, 1, 7, 1, t++, S), 1);
        /* connected again between two polls: only the number says so */
        CHECK_EQ(ptt_line_fresh(&p, 1, 8, 1, t++, S), 0);
        CHECK_EQ(ptt_line_fresh(&p, 1, 8, 1, t++, S), 0);
    }
}

/* a restart, an app's start and the way back: what a power-on would not
 * start does not start either; the hand-over's Transmit still goes */
static void restarts(void)
{
    struct settings s;
    int carry;

    memset(&s, 0, sizeof s);
    s.tx_enable = TXG_SAVED_ON;
    start(TXG_SAVED_ON);
    tx_guard_operator();
    carry = tx_enable_carry();
    CHECK_EQ(carry, TX_CARRY_ON);
    tx_guard_init();                    /* the app */
    tx_enable_load_carried(&s, carry);
    CHECK_EQ(tx_guard_enabled(), 1);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);
    CHECK_EQ(asks(TXG_SRC_XARA), TXG_OK);
    start(s.tx_enable);                 /* and back */
    CHECK_EQ(tx_guard_enabled(), 1);
    for (int src = TXG_SRC_AUTO; src < TXG_SRC_N; src++)
        CHECK_EQ(asks(src), src == TXG_SRC_SWEEP || src == TXG_SRC_SWEEP_ID || src == TXG_SRC_TUNE ? TXG_LOCKED : TXG_OK);
}

/* the release's design */
static void hex_in(const char *h, uint8_t *b)
{
    for (int i = 0; i < 32; i++) {
        int hi = h[2 * i], lo = h[2 * i + 1];

        b[i] = (uint8_t)((hi <= '9' ? hi - '0' : hi - 'a' + 10) << 4 | (lo <= '9' ? lo - '0' : lo - 'a' + 10));
    }
}

static void release_design(void)
{
    static uint8_t image[TXG_RELEASE_FPGA_SIZE + 1];
    uint8_t pin[32];

    hex_in(TXG_RELEASE_FPGA_SHA256, pin);
    CHECK_EQ(TXG_RELEASE_FPGA_SIZE, 334962);
    CHECK_EQ(TXG_U7_FPGA_SIZE, 334140);
    CHECK_EQ(TXG_PREV_FPGA_SIZE, 333579);
    start(TXG_SAVED_ON);
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, pin), 0);     /* not on the test FPGA */
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    /* every other hash and size: refused, asked, as ever */
    tx_guard_test_fpga(1);
    for (int i = 0; i < 256; i++) {
        pin[i / 8] ^= 1u << i % 8;
        CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, pin), 0);
        pin[i / 8] ^= 1u << i % 8;
    }
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE - 1, pin), 0);
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE + 1, pin), 0);
    CHECK_EQ(tx_guard_release_fpga(0, pin), 0);
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, 0), 0);       /* no hash */
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_TEST_FPGA);
    /* it: nothing asked, everything else still holds */
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, pin), 1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_RELEASE);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_OK);
    CHECK_EQ(asks(TXG_SRC_FT8), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(100), RADIO_FM, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_test_fpga_allow(1), -1);          /* nothing to allow */
    CHECK_EQ(tx_enable_carry(), TX_CARRY_ON);           /* an app looks at its own image */
    tx_guard_set_enabled(0);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* another design loaded over it from the console: refused again */
    tx_guard_test_fpga(1);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    CHECK_EQ(asks(TXG_SRC_MIC), TXG_TEST_FPGA);
    tx_guard_test_fpga(0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
    CHECK_EQ(tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, pin), 0);
    tx_guard_test_fpga(1);
    tx_guard_release_fpga(TXG_RELEASE_FPGA_SIZE, pin);
    tx_guard_init();
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);

    /* the release's before it (a card an update did not reach): as well,
     * each with its own size only; one bit off refused */
    {
        uint8_t prev[32], u7[32];

        hex_in(TXG_U7_FPGA_SHA256, u7);         /* update 7's: taken with its own size only */
        CHECK_EQ(tx_guard_release_fpga_size(TXG_U7_FPGA_SIZE), 1);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_U7_FPGA_SIZE, u7), 1);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_RELEASE_FPGA_SIZE, u7), 0);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_U7_FPGA_SIZE, pin), 0);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_PREV_FPGA_SIZE, u7), 0);

        hex_in(TXG_PREV_FPGA_SHA256, prev);
        CHECK_EQ(tx_guard_release_fpga_size(TXG_RELEASE_FPGA_SIZE), 1);
        CHECK_EQ(tx_guard_release_fpga_size(TXG_PREV_FPGA_SIZE), 1);
        CHECK_EQ(tx_guard_release_fpga_size(TXG_PREV_FPGA_SIZE + 1), 0);
        CHECK_EQ(tx_guard_release_fpga_size(0), 0);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_PREV_FPGA_SIZE, pin), 0);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_RELEASE_FPGA_SIZE, prev), 0);
        CHECK_EQ(tx_guard_is_release_fpga(TXG_PREV_FPGA_SIZE, 0), 0);
        CHECK_EQ(tx_guard_release_fpga(TXG_PREV_FPGA_SIZE, prev), 0);   /* on stock's */
        tx_guard_test_fpga(1);
        for (int i = 0; i < 256; i++) {
            prev[i / 8] ^= 1u << i % 8;
            CHECK_EQ(tx_guard_release_fpga(TXG_PREV_FPGA_SIZE, prev), 0);
            prev[i / 8] ^= 1u << i % 8;
        }
        CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
        CHECK_EQ(tx_guard_release_fpga(TXG_PREV_FPGA_SIZE, prev), 1);
        CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_RELEASE);
        tx_guard_test_fpga(0);
    }

    /* the image's own bytes: the right size with other bytes, none, short */
    CHECK_EQ(fpga_choice_is_release(image, TXG_RELEASE_FPGA_SIZE), 0);
    CHECK_EQ(fpga_choice_is_release(image, TXG_RELEASE_FPGA_SIZE + 1), 0);
    CHECK_EQ(fpga_choice_is_release(0, TXG_RELEASE_FPGA_SIZE), 0);
    CHECK_EQ(fpga_choice_is_release(image, 0), 0);
    tx_guard_test_fpga(1);
    CHECK_EQ(fpga_choice_started_release(image, TXG_RELEASE_FPGA_SIZE, 1), 0);
    CHECK_EQ(fpga_choice_started_release(0, TXG_RELEASE_FPGA_SIZE, 1), 0);
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    /* the file itself, where the environment says it is (SBX_FPGATEST_BIN;
       the release tool checks the one it packs) */
    {
        const char *path = getenv("SBX_FPGATEST_BIN");
        FILE *f = path ? fopen(path, "rb") : 0;

        if (f) {
            uint32_t n = (uint32_t)fread(image, 1, sizeof image, f);

            fclose(f);
            printf("  FPGATEST.BIN: %u bytes\n", (unsigned)n);
            CHECK_EQ(fpga_choice_is_release(image, n), 1);
            CHECK_EQ(fpga_choice_started_release(image, n, 0), 0);      /* not it before the start */
            CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
            CHECK_EQ(fpga_choice_started_release(image, n, 1), 1);
            CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_RELEASE);
            tx_guard_test_fpga(1);
            image[n / 2] ^= 1;          /* one bit of it changed ("fpga try" over the buffer) */
            CHECK_EQ(fpga_choice_is_release(image, n), 0);
            CHECK_EQ(fpga_choice_started_release(image, n, 1), 0);
            CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
        }
    }
}

int main(void)
{
    at_power_on();
    every_byte();
    every_source();
    lines();
    restarts();
    release_design();
    return check_done("test_tx_start");
}
