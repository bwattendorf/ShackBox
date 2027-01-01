/* fpga_choice.c: SET > Function > FPGA's decisions. Every start-up case
 * (the setting x FPGATEST.BIN on the card x whether ours started), the
 * settings' byte, and the menu row, which only sets the value: transmit's
 * refusal on the test FPGA is tx_guard's (tests/test_tx_guard.c). */
#include <stddef.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "settings.h"
#include "../app/fpga_choice.c"
#include "../drivers/tx_guard.c"

/* @s holds @part */
static int has(const char *s, const char *part)
{
    for (; s && *s; s++) {
        int i = 0;

        while (part[i] && s[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return 0;
}

static void decode(void)
{
    /* the byte: 1 is ours, every other value stock's */
    CHECK_EQ(fpga_choice_decode(0), FPGA_STOCK);
    CHECK_EQ(fpga_choice_decode(FPGA_CHOICE_OURS), FPGA_OURS);
    for (int b = 0; b < 256; b++)
        CHECK_EQ(fpga_choice_decode((uint8_t)b), b == 1 ? FPGA_OURS : FPGA_STOCK);
    CHECK_EQ(fpga_choice_encode(FPGA_STOCK), 0);
    CHECK_EQ(fpga_choice_encode(FPGA_OURS), 1);
    CHECK_EQ(fpga_choice_encode(7), 0);
    CHECK_EQ(fpga_choice_decode(fpga_choice_encode(FPGA_OURS)), FPGA_OURS);
    CHECK_EQ(fpga_choice_decode(fpga_choice_encode(FPGA_STOCK)), FPGA_STOCK);
    CHECK_STR(fpga_choice_name(FPGA_STOCK, 0), "Stock");
    CHECK_STR(fpga_choice_name(FPGA_OURS, 0), "ShackBox (test)");
    CHECK_STR(fpga_choice_name(-1, 0), "Stock");
    /* where it is in SETTINGS.BIN: byte 348, the struct 1036 (the scanner's bytes, CI-V's, the theme's, the GPS Logger's, Web PTT, Field Day's, COMP's, upstream's keyer and battery bytes, the DV TX settings and the hotspot's after it) */
    CHECK_EQ((int)offsetof(struct settings, tx_enable), 344);
    CHECK_EQ((int)offsetof(struct settings, fpga_choice), 348);
    CHECK_EQ((int)offsetof(struct settings, hw_wdt), 349);
    CHECK_EQ((int)offsetof(struct settings, aprs_comment), 816);
    CHECK_EQ((int)sizeof(struct settings), 1096);  /* keyer 412..423, DV TX 424..463, hotspot 464..615, voice 616..639, data pages 640..727, start-up Morse 728..759, voice pass 2 760..775, data pass 2 776..859, weather units 860, PSKReporter 861, padding 862..863, sharc-rx's 864..869 (padding), hotspot XCODE 870, padding 871, 800 MHz RX 872, Heard Map 873, padding 874..875, duplex 876..887, FM tone 888..895, VOX 896..898, padding 899..933, Power Save 934..938, setup wizard 939, dTX/SPLIT/Busy Lockout 940..951, D-STAR TX message 952..971 (test_settings) */
    /* a saved 0 (Stock chosen, or saved by a build before the default
     * changed): stock's */
    {
        struct settings s;

        memset(&s, 0, sizeof s);
        CHECK_EQ(fpga_choice_decode(s.fpga_choice), FPGA_STOCK);
    }
    /* the default, a new card or a file without byte 348: Open705's */
    CHECK_EQ(FPGA_CHOICE_DEFAULT, FPGA_CHOICE_OURS);
    CHECK_EQ(fpga_choice_decode(FPGA_CHOICE_DEFAULT), FPGA_OURS);
}

/* a new radio on the default: Open705's FPGA when FPGATEST.BIN is on the
 * card and starts, transmit refused on it; stock's, said so, when the
 * file is missing or does not start */
static void start_default(void)
{
    int choice = fpga_choice_decode(FPGA_CHOICE_DEFAULT);
    const char *note;

    /* FPGATEST.BIN missing: nothing tried, stock's (card FPGA.BIN, else
     * the radio's flash, drivers/dsp.c), and the operator told */
    CHECK_EQ(fpga_choice_try(choice, 0), 0);
    CHECK_EQ(fpga_choice_start(choice, 0, 0, 0, &note), FPGA_STOCK);
    CHECK(note && has(note, "FPGATEST.BIN is not on the card"));
    CHECK(note && has(note, "running stock's FPGA"));
    /* on the card, did not start: stock's, told */
    CHECK_EQ(fpga_choice_try(choice, 1), 1);
    CHECK_EQ(fpga_choice_start(choice, 1, 0, 0, &note), FPGA_STOCK);
    CHECK(note && has(note, "did not start"));
    /* on the card and started: ours, transmit refused until allowed */
    CHECK_EQ(fpga_choice_start(choice, 1, 1, 0, &note), FPGA_OURS);
    CHECK(note && has(note, "Transmit is refused until you allow it"));
    tx_guard_init();
    tx_guard_test_fpga(1);              /* as app/main.c, before the radio runs */
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    tx_guard_init();
}

/* the start-up decision table, every case; printed for the record */
static void start(void)
{
    static const struct {
        int choice, file, ok;           /* the setting, FPGATEST.BIN, ours started */
        int tries, runs, noted;         /* what should happen */
        const char *says;               /* a piece of the note, 0 none */
    } t[] = {
        { FPGA_STOCK, 0, 0, 0, FPGA_STOCK, 0, 0 },
        { FPGA_STOCK, 0, 1, 0, FPGA_STOCK, 0, 0 },
        { FPGA_STOCK, 1, 0, 0, FPGA_STOCK, 0, 0 },     /* the file there: not used */
        { FPGA_STOCK, 1, 1, 0, FPGA_STOCK, 0, 0 },
        { FPGA_OURS, 0, 0, 0, FPGA_STOCK, 1, "is not on the card" },
        { FPGA_OURS, 0, 1, 0, FPGA_STOCK, 1, "is not on the card" },  /* ok cannot be: not tried */
        { FPGA_OURS, 1, 0, 1, FPGA_STOCK, 1, "did not start" },
        { FPGA_OURS, 1, 1, 1, FPGA_OURS, 1, "Transmit is refused until you allow it" },
    };

    printf("FPGA start-up: setting | FPGATEST.BIN | ours started | tried | runs | note\n");
    for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        const char *note = (const char *)1;
        int runs;

        CHECK_EQ(fpga_choice_try(t[i].choice, t[i].file), t[i].tries);
        runs = fpga_choice_start(t[i].choice, t[i].file, t[i].ok, 0, &note);
        CHECK_EQ(runs, t[i].runs);
        CHECK_EQ(note != 0, t[i].noted);
        if (t[i].says)
            CHECK(note && has(note, t[i].says));
        /* ours only ever when chosen, on the card, and started */
        CHECK_EQ(runs == FPGA_OURS, t[i].choice == FPGA_OURS && t[i].file && t[i].ok);
        /* stock's after a try that failed, or none: says "stock's" */
        if (note && runs == FPGA_STOCK)
            CHECK(has(note, "running stock's FPGA") != 0);
        printf("  %-14s | %-7s | %-3s | %-3s | %-14s | %s\n", fpga_choice_name(t[i].choice, 0),
               t[i].file ? "present" : "absent", !fpga_choice_try(t[i].choice, t[i].file) ? "-" :
               t[i].ok ? "ok" : "no", t[i].tries ? "yes" : "no", fpga_choice_name(runs, 0),
               note ? note : "-");
    }
    /* a setting byte that is not 1 decodes to stock's, file or not */
    for (int b = 2; b < 256; b += 37) {
        const char *note;

        CHECK_EQ(fpga_choice_try(fpga_choice_decode((uint8_t)b), 1), 0);
        CHECK_EQ(fpga_choice_start(fpga_choice_decode((uint8_t)b), 1, 1, 0, &note), FPGA_STOCK);
        CHECK(!note);
    }
}

/* SET > Function > FPGA: the row sets the byte, nothing else */
static void row(void)
{
    struct settings s, was;
    int restart = -1;

    memset(&s, 0x5A, sizeof s);         /* every other byte something */
    s.fpga_choice = 0;
    was = s;
    tx_guard_init();
    tx_guard_test_fpga(1);              /* running on ours, refused */
    CHECK_EQ(fpga_choice_toggle(&s.fpga_choice), FPGA_OURS);
    CHECK_EQ(s.fpga_choice, FPGA_CHOICE_OURS);
    was.fpga_choice = FPGA_CHOICE_OURS;
    CHECK(!memcmp(&s, &was, sizeof s)); /* nothing else changed */
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);     /* transmit not touched */
    CHECK_EQ(fpga_choice_toggle(&s.fpga_choice), FPGA_STOCK);
    CHECK_EQ(s.fpga_choice, 0);
    was.fpga_choice = 0;
    CHECK(!memcmp(&s, &was, sizeof s));
    CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    /* a byte not 1 (from some other layout) is stock's: the next is ours */
    s.fpga_choice = 0xFF;
    CHECK_EQ(fpga_choice_toggle(&s.fpga_choice), FPGA_OURS);
    CHECK_EQ(s.fpga_choice, 1);
    tx_guard_init();

    /* what it says: the next start, and a restart offered */
    CHECK(has(fpga_choice_prompt(FPGA_OURS, FPGA_STOCK, 1, 0, &restart), "next start"));
    CHECK_EQ(restart, 1);
    CHECK(has(fpga_choice_prompt(FPGA_STOCK, FPGA_OURS, 1, 0, &restart), "Restart now?"));
    CHECK_EQ(restart, 1);
    /* ours chosen, no FPGATEST.BIN: says so, stock's keeps running, no restart */
    CHECK(has(fpga_choice_prompt(FPGA_OURS, FPGA_STOCK, 0, 0, &restart), "FPGATEST.BIN is not on the card"));
    CHECK_EQ(restart, 0);
    /* what runs already: nothing to restart for */
    CHECK(has(fpga_choice_prompt(FPGA_STOCK, FPGA_STOCK, 1, 0, &restart), "already running"));
    CHECK_EQ(restart, 0);
    CHECK(has(fpga_choice_prompt(FPGA_OURS, FPGA_OURS, 1, 0, &restart), "already running"));
    CHECK_EQ(restart, 0);
    CHECK(has(fpga_choice_prompt(FPGA_STOCK, FPGA_STOCK, 0, 0, &restart), "already running"));
    CHECK_EQ(restart, 0);

    /* FPGA Running */
    CHECK_STR(fpga_choice_running_text(FPGA_STOCK, FPGA_STOCK, 0, 0), "Stock");
    CHECK_STR(fpga_choice_running_text(FPGA_STOCK, FPGA_STOCK, 1, 0), "Stock");
    CHECK_STR(fpga_choice_running_text(FPGA_STOCK, FPGA_OURS, 1, 0), "Stock, to restart");
    CHECK_STR(fpga_choice_running_text(FPGA_STOCK, FPGA_OURS, 0, 0), "Stock, no FPGATEST.BIN");
    CHECK_STR(fpga_choice_running_text(FPGA_OURS, FPGA_OURS, 1, 0), "ShackBox (test)");
    CHECK_STR(fpga_choice_running_text(FPGA_OURS, FPGA_STOCK, 1, 0), "ShackBox, to restart");
}

/* the release's design (Bruce, 2026-12-26): no "(test)" anywhere, no note
 * at the start; Stock's words the same; the rest as above */
static void release(void)
{
    const char *note = (const char *)1;
    int restart;

    CHECK_STR(fpga_choice_name(FPGA_OURS, 1), "ShackBox");
    CHECK_STR(fpga_choice_name(FPGA_STOCK, 1), "Stock");
    CHECK_EQ(fpga_choice_start(FPGA_OURS, 1, 1, 1, &note), FPGA_OURS);
    CHECK(!note);
    CHECK_EQ(fpga_choice_start(FPGA_OURS, 1, 0, 1, &note), FPGA_STOCK);
    CHECK(note && has(note, "ShackBox did not start") && has(note, "running stock's FPGA"));
    CHECK_EQ(fpga_choice_start(FPGA_STOCK, 1, 1, 1, &note), FPGA_STOCK);
    CHECK(!note);
    for (int running = FPGA_STOCK; running <= FPGA_OURS; running++)
        for (int chosen = FPGA_STOCK; chosen <= FPGA_OURS; chosen++) {
            const char *t = fpga_choice_prompt(chosen, running, 1, 1, &restart), *u;
            int r;

            CHECK(!has(t, "(test)"));
            u = fpga_choice_prompt(chosen, running, 1, 0, &r);
            CHECK_EQ(restart, r);
            CHECK_EQ(has(u, "(test)") != 0, chosen == FPGA_OURS);       /* another file: as ever */
            CHECK(!has(fpga_choice_running_text(running, chosen, 1, 1), "(test)"));
        }
    CHECK_STR(fpga_choice_running_text(FPGA_OURS, FPGA_OURS, 1, 1), "ShackBox");
}

int main(void)
{
    decode();
    release();
    start();
    start_default();
    row();
    return check_done("test_fpga_choice");
}
