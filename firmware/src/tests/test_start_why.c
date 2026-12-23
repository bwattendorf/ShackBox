/* start_why.c: the start's reason from DSFR, DSSSR and WRCSR, in words */
#include <stdio.h>
#include "host.h"
#include "../app/start_why.c"

static int has(const char *s, const char *part)
{
    int n = (int)strlen(part);

    for (; *s; s++)
        if (!strncmp(s, part, n))
            return 1;
    return 0;
}

static void power_on(void)
{
    char t[300];
    int n = start_why_text(t, sizeof t, 0x0400, 0x0400, 0);

    printf("%s\n", t);
    CHECK_EQ(n, (int)strlen(t));
    CHECK(has(t, "switched on with POWER"));
    CHECK(has(t, "wake sources left set (DSSSR): POWER;"));
    CHECK(has(t, "no chip watchdog reset flagged"));
    CHECK(has(t, "DSFR 0400 DSSSR 0400 WRCSR 00"));
    CHECK(!has(t, "bit "));
}

static void other_sources(void)
{
    char t[300];

    /* POWER with another factor too */
    start_why_text(t, sizeof t, 0x0404, 0x0404, 0);
    printf("%s\n", t);
    CHECK(has(t, "switched on with POWER (a wake from deep standby, with bit 2 too)"));
    CHECK(has(t, "DSSSR): POWER, bit 2;"));
    /* not POWER at all */
    start_why_text(t, sizeof t, 0x0009, 0x0409, 0);
    printf("%s\n", t);
    CHECK(has(t, "woken from deep standby, not by POWER (by bit 0, bit 3)"));
    CHECK(has(t, "POWER, bit 0, bit 3;"));
    CHECK(!has(t, "switched on with POWER"));
}

static void no_wake(void)
{
    char t[300];

    start_why_text(t, sizeof t, 0, 0, 0);
    printf("%s\n", t);
    CHECK(has(t, "no deep-standby wake recorded"));
    CHECK(has(t, "DSSSR): none;"));
    CHECK(has(t, "DSFR 0000 DSSSR 0000 WRCSR 00"));
}

static void watchdog(void)
{
    char t[300];

    start_why_text(t, sizeof t, 0x0400, 0x0400, 0x80 | 0x40);
    printf("%s\n", t);
    CHECK(has(t, "the chip's watchdog reset it before (WRCSR.WOVF)"));
    CHECK(has(t, "WRCSR C0"));
    start_why_text(t, sizeof t, 0x0400, 0x0400, 0x40);    /* RSTE alone: no reset */
    CHECK(has(t, "no chip watchdog reset flagged"));
}

static void short_buffers(void)
{
    /* every size: always ended, never past it, the length returned right */
    static const uint16_t v[][2] = { { 0x0400, 0x0400 }, { 0xFFFF, 0xFFFF }, { 0, 0 }, { 0x0009, 0x0409 } };

    for (int k = 0; k < 4; k++)
        for (int size = 1; size < 260; size++) {
            char t[300];
            int n;

            memset(t, 'x', sizeof t);
            n = start_why_text(t, size, v[k][0], v[k][1], 0x80);
            CHECK(n >= 0 && n < size);
            CHECK_EQ(n, (int)strlen(t));
            CHECK(t[size] == 'x' || size == (int)sizeof t);
        }
    CHECK_EQ(start_why_text(0, 10, 0x400, 0x400, 0), 0);
    {
        char c = 'x';

        CHECK_EQ(start_why_text(&c, 0, 0x400, 0x400, 0), 0);
        CHECK_EQ(c, 'x');
    }
}

/* main.c's 256-byte buffer holds the whole line, register values too,
 * in the longest usual case: no wake, a watchdog reset */
static void fits_main(void)
{
    char t[256];
    int n = start_why_text(t, sizeof t, 0, 0, 0x80);

    printf("%d: %s\n", n, t);
    CHECK(n < (int)sizeof t - 1);
    CHECK(has(t, "DSFR 0000 DSSSR 0000 WRCSR 80"));
}

static void all_bits(void)
{
    char t[300];

    start_why_text(t, sizeof t, 0xFFFF, 0xFFFF, 0xFF);
    printf("%s\n", t);
    CHECK(has(t, "switched on with POWER"));
    CHECK(has(t, "bit 15"));
    CHECK(!has(t, "bit 10"));                  /* POWER by name, not by number */
}

/* Fix 2026-12-23: a start with the rails already on (a USB restart on
 * the radio) said "switched on with POWER": DSFR keeps the power-on's
 * wake until the next switch-off. Now the line says the rails were on,
 * names that wake, and still fits main.c's buffer at its longest. */
static void restart(void)
{
    char t[256];
    int n = start_why_text_at(t, sizeof t, 0x0400, 0, 0, 1);

    printf("%d: %s\n", n, t);
    CHECK(!has(t, "switched on with POWER"));
    CHECK(has(t, "rails already on"));
    CHECK(has(t, "wake: POWER;"));
    CHECK(has(t, "DSFR 0400 DSSSR 0000 WRCSR 00"));
    n = start_why_text_at(t, sizeof t, 0x0400, 0x0400, 0x80, 1);       /* the longest usual */
    printf("%d: %s\n", n, t);
    CHECK(n < (int)sizeof t - 1);
    CHECK(has(t, "WRCSR 80"));
    /* no wake recorded: the restart flag changes nothing (no wake to misname) */
    char u[256];
    start_why_text_at(t, sizeof t, 0, 0, 0, 1);
    start_why_text(u, sizeof u, 0, 0, 0);
    CHECK(host_same(t, u));
    /* rails off: the old line, word for word */
    start_why_text_at(t, sizeof t, 0x0400, 0x0400, 0, 0);
    start_why_text(u, sizeof u, 0x0400, 0x0400, 0);
    CHECK(host_same(t, u));
    CHECK(has(t, "switched on with POWER"));
}

int main(void)
{
    power_on();
    restart();
    other_sources();
    no_wake();
    watchdog();
    short_buffers();
    all_bits();
    fits_main();
    return check_done("test_start_why");
}
