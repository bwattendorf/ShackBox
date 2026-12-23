/* ysfnet.c: the YSF reflector packets built and parsed from the layouts
 * ysfnet.h quotes ([V], and our reading it marks), a frame built by the
 * radio's own YSF transmitter (modes/ysf_core.c) carried through a YSFD
 * and read back by its own receiver, and the link against a simulated
 * reflector. Callsigns are placeholders. */
#include "host.h"
#include "ysf_core.h"
#include "../app/ysfnet.c"

static void calls(void)
{
    char c[11];

    CHECK_EQ(ysfn_call10("n0call", c), 0);
    CHECK_STR(c, "N0CALL    ");
    CHECK_EQ(ysfn_call10("K1ABC-12AB", c), 0);
    CHECK_STR(c, "K1ABC-12AB");
    CHECK_EQ(ysfn_call10("K1ABC-12ABC", c), -1);
    CHECK_STR(c, "");
    CHECK_EQ(ysfn_call10("", c), -1);
    CHECK_EQ(ysfn_call10("K1\tAB", c), -1);
}

static void packets(void)
{
    uint8_t b[200], frame[120], dib[480], back[480];
    char room[11];
    struct ysfn_data d;

    CHECK_EQ(ysfn_poll(b, "N0CALL    "), 14);
    CHECK(!memcmp(b, "YSFPN0CALL    ", 14));
    CHECK_EQ(ysfn_unlink(b, "N0CALL    "), 14);
    CHECK(!memcmp(b, "YSFUN0CALL    ", 14));

    /* the reflector's answer: its room's name ([V]) */
    memcpy(b, "YSFPAMERICA   ", 14);
    CHECK_EQ(ysfn_parse(b, 14, room, &d), YSFN_POLL);
    CHECK_STR(room, "AMERICA");
    CHECK_EQ(ysfn_parse(b, 13, room, &d), YSFN_JUNK);

    for (int i = 0; i < 480; i++)
        dib[i] = (uint8_t)((i * 7 + i / 5) & 3);
    ysfn_pack(dib, frame);
    ysfn_unpack(frame, back);
    CHECK(!memcmp(dib, back, 480));
    CHECK_EQ(frame[0], (dib[0] << 6 | dib[1] << 4 | dib[2] << 2 | dib[3]));

    CHECK_EQ(ysfn_data(b, "K1ABC", "N0CALL", "ALL", 5, 0, frame), 155);
    CHECK(!memcmp(b, "YSFD", 4));
    CHECK(!memcmp(b + 4, "K1ABC     ", 10));
    CHECK(!memcmp(b + 14, "N0CALL    ", 10));
    CHECK(!memcmp(b + 24, "ALL       ", 10));
    CHECK_EQ(b[34], 10);
    CHECK(!memcmp(b + 35, frame, 120));
    CHECK_EQ(ysfn_parse(b, 155, room, &d), YSFN_DATA);
    CHECK_STR(d.gw, "K1ABC");
    CHECK_STR(d.src, "N0CALL");
    CHECK_STR(d.dst, "ALL");
    CHECK_EQ(d.counter, 5);
    CHECK_EQ(d.end, 0);
    CHECK(d.frame == b + 35);
    ysfn_data(b, "K1ABC", "N0CALL", "ALL", 200, 1, frame);     /* the counter wraps in 7 bits */
    CHECK_EQ(b[34], ((200 & 0x7F) << 1 | 1));
    CHECK_EQ(ysfn_parse(b, 155, room, &d), YSFN_DATA);
    CHECK_EQ(d.end, 1);
    /* [V]'s end rule on a YSFD of another size: 35 bytes or more, bit 0 of byte 34 */
    CHECK_EQ(ysfn_parse(b, 35, room, &d), YSFN_END);
    b[34] = 0;
    CHECK_EQ(ysfn_parse(b, 35, room, &d), YSFN_JUNK);
    CHECK_EQ(ysfn_parse(b, 34, room, &d), YSFN_JUNK);
    CHECK_EQ(ysfn_parse(b, 201, room, &d), YSFN_JUNK);
    CHECK_EQ(ysfn_parse((const uint8_t *)"YSFS", 4, room, &d), YSFN_JUNK);
    CHECK_EQ(ysfn_parse((const uint8_t *)"YSF", 3, room, &d), YSFN_JUNK);
    /* callsigns too long are cut; control characters go as spaces */
    ysfn_data(b, "ABCDEFGHIJKL", "N0\nCALL", "", 0, 0, frame);
    CHECK(!memcmp(b + 4, "ABCDEFGHIJ", 10));
    CHECK(!memcmp(b + 14, "N0 CALL   ", 10));
    CHECK(!memcmp(b + 24, "          ", 10));
}

/* the radio's own YSF frame, carried: the sync where [Y] puts it, the
 * voice back out of the radio's own receiver */
static void own_frames(void)
{
    uint8_t dib[480], frame[120], back[480], pkt[155], dch[10], voice[5][9];
    static const uint8_t sync[5] = { 0xD4, 0x71, 0xC9, 0x63, 0x4D };
    ysf_fich_t f = { 0 };
    struct ysfn_data d;
    char room[11];
    static ysf_rx r;
    int got = 0;

    f.fi = YSF_FI_CC;
    f.dt = YSF_DT_VD2;
    f.fn = 1;
    f.ft = 6;
    for (int k = 0; k < 5; k++)
        for (int i = 0; i < 9; i++)
            voice[k][i] = (uint8_t)(k * 31 + i * 17);
    ysf_vd2_dch(1, "ALL", "N0CALL", YSF_RADIO_ID, dch);
    ysf_tx_vd2(&f, dch, voice, dib);
    ysfn_pack(dib, frame);
    CHECK(!memcmp(frame, sync, 5));
    ysfn_data(pkt, "K1ABC", "N0CALL", "ALL", 0, 0, frame);
    CHECK_EQ(ysfn_parse(pkt, 155, room, &d), YSFN_DATA);
    ysfn_unpack(d.frame, back);
    ysf_rx_init(&r);
    for (int rep = 0; rep < 2; rep++)
        for (int i = 0; i < 480; i++)
            if (ysf_rx_dibit(&r, back[i]) == YSF_RX_FRAME && r.voices == 5)
                got = 1;
    CHECK(got);
    CHECK(r.fich_ok);
    CHECK_EQ(r.fich.dt, YSF_DT_VD2);
    for (int k = 0; k < 5; k++)
        CHECK(!memcmp(r.voice[k], voice[k], 9) || r.voice_err[k] == 0);
}

/* a simulated reflector */
static struct ysfl l;
static uint32_t t;
static int up, polls, unlinks;

static void reflector(const uint8_t *p, int n)
{
    if (n == 14 && !memcmp(p, "YSFP", 4)) {
        polls++;
        if (up) {
            uint8_t a[14];
            char room[11];
            struct ysfn_data d;

            memcpy(a, "YSFPAMERICA   ", 14);
            ysfl_heard(&l, t, ysfn_parse(a, 14, room, &d), room);
        }
    } else if (n == 14 && !memcmp(p, "YSFU", 4)) {
        unlinks++;
    }
}

static void run(uint32_t ms, int net)
{
    for (uint32_t e = 0; e <= ms; e += 100, t += 100) {
        uint8_t out[YSFN_OUT_MAX];
        int n;

        while ((n = ysfl_step(&l, t, net, out)) > 0)
            reflector(out, n);
    }
}

static void link_sm(void)
{
    uint8_t out[14];

    ysfl_init(&l);
    up = 1;
    ysfl_want(&l, 1, "N0CALL");
    run(0, 0);
    CHECK_EQ(l.state, YSFL_NO_NET);
    run(200, 1);
    CHECK_EQ(l.state, YSFL_LINKED);
    CHECK_STR(l.room, "AMERICA");
    polls = 0;
    run(YSFL_POLL_MS * 6, 1);
    CHECK_EQ(l.state, YSFL_LINKED);
    CHECK(polls >= 5 && polls <= 7);
    up = 0;
    run(YSFL_SILENT_MS + 500, 1);
    CHECK_EQ(l.state, YSFL_WAITING);
    CHECK_EQ(l.losses, 1);
    CHECK_STR(l.room, "");              /* the lost room's name is not shown */
    up = 1;
    run(YSFL_BACKOFF_MS + 500, 1);
    CHECK_EQ(l.state, YSFL_LINKED);
    CHECK_STR(l.room, "AMERICA");
    /* no network (the host changed and is not found): no old name */
    run(100, 0);
    CHECK_EQ(l.state, YSFL_NO_NET);
    CHECK_STR(l.room, "");
    run(200, 1);
    CHECK_STR(l.room, "AMERICA");
    /* another call: unlink, poll again */
    unlinks = polls = 0;
    ysfl_want(&l, 1, "K1ABC");
    run(200, 1);
    CHECK_EQ(unlinks, 1);
    CHECK(polls >= 1);
    CHECK_EQ(l.state, YSFL_LINKED);
    CHECK(!memcmp(l.call10, "K1ABC     ", 10));
    /* off */
    unlinks = 0;
    ysfl_want(&l, 0, "K1ABC");
    run(100, 1);
    CHECK_EQ(unlinks, 1);
    CHECK_EQ(l.state, YSFL_OFF);
    CHECK_STR(l.room, "");
    ysfl_want(&l, 1, "K1ABC");
    run(200, 1);
    CHECK_EQ(ysfl_unlink_now(&l, out), 14);
    CHECK(!memcmp(out, "YSFU", 4));
    CHECK_EQ(ysfl_unlink_now(&l, out), 0);
    /* nobody there */
    ysfl_init(&l);
    up = 0;
    polls = 0;
    ysfl_want(&l, 1, "N0CALL");
    run(YSFL_ANSWER_MS * YSFL_TRIES + 500, 1);
    CHECK_EQ(polls, YSFL_TRIES);
    CHECK_EQ(l.state, YSFL_WAITING);
    /* a stray answer while waiting does nothing */
    ysfl_heard(&l, t, YSFN_POLL, "X");
    CHECK_EQ(l.state, YSFL_WAITING);
    ysfl_want(&l, 1, "");
    CHECK(!l.want);
}

int main(void)
{
    calls();
    packets();
    own_frames();
    link_sm();
    return check_done("test_ysfnet");
}
