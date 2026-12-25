/* p25net.c: the P25 reflector link shim over the Rust session
 * (sbx_p25_*). A full link round trip against a simulated reflector (the
 * accept echoes our poll), a relayed LDU1 frame reporting the unit id and
 * a stream-end, the state the page reads, restart only when the callsign
 * changes, and the empty / bad callsign refusals. Callsigns are
 * placeholders (K1ABC). Links the host shackbox-modes library; skipped
 * with a note when it is not built. */
#include <stdio.h>
#include "host.h"
#ifndef HSN_NO_LIB
#include "shackbox_hsnet.h"
#include "../app/p25net.c"

/* the reflector's accept: 0xF0 then our 10-byte, space-padded callsign */
static int echo_of(const char *call, uint8_t out[11])
{
    int i = 0;

    out[0] = 0xF0;
    for (; call[i] && i < 10; i++)
        out[1 + i] = (uint8_t)call[i];
    for (; i < 10; i++)
        out[1 + i] = ' ';
    return 11;
}

static void round_trip(void)
{
    const char *why = "x";
    uint8_t out[32], echo[11];
    struct sbx_hsn_event ev;
    int n;

    p25net_configure("K1ABC", 1, &why);
    CHECK_STR(why, "");

    /* the first tick sends the 11-byte poll (0xF0) and moves to linking */
    n = p25net_step(0, 1, out, sizeof out);
    CHECK_EQ(n, 11);
    CHECK_EQ(out[0], 0xF0);
    CHECK_EQ(p25net_state(), P25N_LINKING);

    /* the reflector accepts: linked */
    echo_of("K1ABC", echo);
    CHECK_EQ(p25net_in(100, echo, 11, &ev), SBX_HSN_ACCEPT);
    CHECK_EQ(ev.kind, SBX_HSN_ACCEPT);
    CHECK_EQ(p25net_state(), P25N_LINKED);

    /* an LDU1 frame: the unit id, not a stream end, keeps the link alive */
    {
        uint8_t ldu1[5] = { 0x66, 0x00, 0x12, 0x34, 0xAA };

        CHECK_EQ(p25net_in(200, ldu1, 5, &ev), SBX_HSN_DATA);
        CHECK_EQ((long long)ev.source, 0x1234);
        CHECK_EQ(ev.dest, 0);
        CHECK_EQ(ev.end, 0);
    }
    /* a stream-end frame (byte 0 == 0x80) */
    {
        uint8_t endf[3] = { 0x80, 0, 0 };

        p25net_in(300, endf, 3, &ev);
        CHECK_EQ(ev.end, 1);
    }

    /* switching off sends the one-byte unlink (0xF1) */
    n = p25net_close(out, sizeof out);
    CHECK_EQ(n, 1);
    CHECK_EQ(out[0], 0xF1);
    CHECK_EQ(p25net_state(), P25N_OFF);
}

static void refusals(void)
{
    const char *why = "";
    uint8_t out[32];

    /* an empty call cannot link, and nothing is sent */
    p25net_configure("", 1, &why);
    CHECK(why[0] != 0);
    CHECK_EQ(p25net_step(0, 1, out, sizeof out), 0);

    /* a bad call is refused too */
    p25net_configure("W1AW!", 1, &why);
    CHECK(why[0] != 0);

    /* a good call links; the same call again does not reset the link */
    p25net_configure("K1ABC", 1, &why);
    CHECK_STR(why, "");
    p25net_step(0, 1, out, sizeof out);          /* poll */
    {
        uint8_t echo[11];

        echo_of("K1ABC", echo);
        p25net_in(10, echo, 11, NULL);
    }
    CHECK_EQ(p25net_state(), P25N_LINKED);
    p25net_configure("K1ABC", 1, &why);          /* same call: still linked */
    CHECK_EQ(p25net_state(), P25N_LINKED);

    /* a new call restarts the session (back to linking after a poll) */
    p25net_configure("K1XYZ", 1, &why);
    p25net_step(20, 1, out, sizeof out);
    CHECK_EQ(p25net_state(), P25N_LINKING);
    p25net_close(out, sizeof out);
}

static void counters(void)
{
    const char *why = "";
    uint8_t out[32], echo[11];

    p25net_configure("K1ABC", 1, &why);
    p25net_step(0, 1, out, sizeof out);
    echo_of("K1ABC", echo);
    p25net_in(10, echo, 11, NULL);
    /* a tick past the keep-alive interval (5 s) re-sends the poll */
    CHECK(p25net_step(6000, 1, out, sizeof out) > 0);
    CHECK(p25net_polls() >= 1);
    p25net_close(out, sizeof out);
}

int main(void)
{
    round_trip();
    refusals();
    counters();
    return check_done("test_p25net");
}
#else
int main(void)
{
    puts("test_p25net: skipped (no host shackbox-modes library built)");
    return 0;
}
#endif
