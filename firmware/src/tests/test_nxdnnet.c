/* nxdnnet.c: the NXDN reflector link shim over the Rust session
 * (sbx_nxdn_*). A full link round trip against a simulated reflector (the
 * accept echoes our poll and talk group), a relayed data frame reporting
 * the source, talk group and stream-end, a frame for another talk group
 * ignored, the state the page reads, restart when the callsign or talk
 * group changes, and the empty-call / no-talk-group refusals. Callsigns
 * are placeholders (K1ABC). Links the host shackbox-modes library; skipped
 * with a note when it is not built. */
#include <stdio.h>
#include "host.h"
#ifndef HSN_NO_LIB
#include "shackbox_hsnet.h"
#include "../app/nxdnnet.c"

/* the reflector's accept: "NXDNP", our 10-byte callsign, the 16-bit tg */
static int echo_of(const char *call, uint16_t tg, uint8_t out[17])
{
    int i = 0;

    memcpy(out, "NXDNP", 5);
    for (; call[i] && i < 10; i++)
        out[5 + i] = (uint8_t)call[i];
    for (; i < 10; i++)
        out[5 + i] = ' ';
    out[15] = (uint8_t)(tg >> 8);
    out[16] = (uint8_t)tg;
    return 17;
}

static void round_trip(void)
{
    const char *why = "x";
    uint8_t out[32], echo[17], d[43];
    struct sbx_hsn_event ev;
    int n;

    nxdnnet_configure("K1ABC", 65000, 1, &why);
    CHECK_STR(why, "");

    /* the first tick sends the 17-byte poll (NXDNP) and moves to linking */
    n = nxdnnet_step(0, 1, out, sizeof out);
    CHECK_EQ(n, 17);
    CHECK(!memcmp(out, "NXDNP", 5));
    CHECK_EQ(nxdnnet_state(), NXDNN_LINKING);

    /* the reflector accepts: linked */
    echo_of("K1ABC", 65000, echo);
    CHECK_EQ(nxdnnet_in(100, echo, 17, &ev), SBX_HSN_ACCEPT);
    CHECK_EQ(nxdnnet_state(), NXDNN_LINKED);

    /* a data frame for our talk group: source, dest, group, end */
    memset(d, 0, sizeof d);
    memcpy(d, "NXDND", 5);
    d[5] = 0x00;
    d[6] = 0x64;        /* source 100 */
    d[7] = 0xFD;
    d[8] = 0xE8;        /* dest 65000 */
    d[9] = 0x01 | 0x08; /* group + end */
    CHECK_EQ(nxdnnet_in(200, d, 43, &ev), SBX_HSN_DATA);
    CHECK_EQ((long long)ev.source, 100);
    CHECK_EQ((long long)ev.dest, 65000);
    CHECK_EQ(ev.group, 1);
    CHECK_EQ(ev.end, 1);

    /* a data frame for another talk group is not ours */
    d[7] = 0xEE;
    d[8] = 0x48;        /* dest 61000 */
    CHECK_EQ(nxdnnet_in(250, d, 43, &ev), SBX_HSN_JUNK);

    /* unlink */
    n = nxdnnet_close(out, sizeof out);
    CHECK_EQ(n, 17);
    CHECK(!memcmp(out, "NXDNU", 5));
    CHECK_EQ(nxdnnet_state(), NXDNN_OFF);
}

static void refusals(void)
{
    const char *why = "";
    uint8_t out[32];

    nxdnnet_configure("", 65000, 1, &why);       /* no call */
    CHECK(why[0] != 0);
    CHECK_EQ(nxdnnet_step(0, 1, out, sizeof out), 0);

    nxdnnet_configure("K1ABC", 0, 1, &why);      /* no talk group */
    CHECK(why[0] != 0);
    nxdnnet_configure("K1ABC", 70000, 1, &why);  /* talk group over 65535 */
    CHECK(why[0] != 0);

    /* a new talk group restarts the session */
    nxdnnet_configure("K1ABC", 65000, 1, &why);
    CHECK_STR(why, "");
    {
        uint8_t echo[17];

        nxdnnet_step(0, 1, out, sizeof out);
        echo_of("K1ABC", 65000, echo);
        nxdnnet_in(10, echo, 17, NULL);
    }
    CHECK_EQ(nxdnnet_state(), NXDNN_LINKED);
    nxdnnet_configure("K1ABC", 61000, 1, &why);  /* new tg: restarts */
    nxdnnet_step(20, 1, out, sizeof out);
    CHECK_EQ(nxdnnet_state(), NXDNN_LINKING);
    CHECK_EQ((long long)sbx_nxdn_talkgroup(), 61000);
    nxdnnet_close(out, sizeof out);
}

int main(void)
{
    round_trip();
    refusals();
    return check_done("test_nxdnnet");
}
#else
int main(void)
{
    puts("test_nxdnnet: skipped (no host shackbox-modes library built)");
    return 0;
}
#endif
