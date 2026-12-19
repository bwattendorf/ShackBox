/* m17net.c: the M17 reflector packets built and parsed from the layouts
 * m17net.h quotes ([V]), the base-40 examples [V] gives, the CRC against
 * a bit-by-bit one written here from [V]'s parameters, and the link
 * against a simulated reflector. Callsigns are placeholders. */
#include "host.h"
#include "../modes/crc.c"
#include "../app/m17net.c"

/* [V]: CRC-16, poly 0x5935, initial 0xFFFF, MSB first, bit by bit */
static uint16_t crc_ref(const uint8_t *p, int n)
{
    uint16_t c = 0xFFFF;

    for (int i = 0; i < n; i++)
        for (int b = 7; b >= 0; b--) {
            int top = (c >> 15) ^ (p[i] >> b & 1);

            c = (uint16_t)(c << 1);
            if (top)
                c ^= 0x5935;
        }
    return c;
}

static void calls(void)
{
    uint8_t c[6];
    static const uint8_t n0call[6] = { 0x00, 0x00, 0x4B, 0x13, 0xD1, 0x06 };
    static const uint8_t w2fbi[6] = { 0x00, 0x00, 0x01, 0x61, 0xAE, 0x1F };

    CHECK_EQ(m17n_call6("N0CALL", c), 0);
    CHECK(!memcmp(c, n0call, 6));
    CHECK_EQ(m17n_call6("W2FBI", c), 0);
    CHECK(!memcmp(c, w2fbi, 6));
    CHECK_EQ(m17n_call6("n0call", c), 0);           /* lower case as upper */
    CHECK(!memcmp(c, n0call, 6));
    CHECK_EQ(m17n_call6("K1ABC-1/P", c), 0);        /* 9: the most */
    CHECK_EQ(m17n_call6("K1ABC-1/PX", c), -1);
    CHECK_EQ(m17n_call6("", c), -1);
    CHECK_EQ(m17n_call6("K1A#C", c), -1);
    /* the largest, 9 times '.' (39): 40^9 - 1 fits the 6 bytes */
    CHECK_EQ(m17n_call6(".........", c), 0);
    uint64_t v = 0;
    for (int i = 0; i < 6; i++)
        v = v << 8 | c[i];
    CHECK_EQ(v, 262143999999999ull);
}

static void packets(void)
{
    uint8_t c6[6], b[64], lich[28], pay[16];
    struct m17n_stream s;

    m17n_call6("N0CALL", c6);
    CHECK_EQ(m17n_conn(b, c6, 'C'), 11);
    CHECK(!memcmp(b, "CONN", 4));
    CHECK(!memcmp(b + 4, c6, 6));
    CHECK_EQ(b[10], 'C');
    CHECK_EQ(m17n_pong(b, c6), 10);
    CHECK(!memcmp(b, "PONG", 4));
    CHECK(!memcmp(b + 4, c6, 6));
    CHECK_EQ(m17n_disc(b, c6), 10);
    CHECK(!memcmp(b, "DISC", 4));

    for (int i = 0; i < 28; i++)
        lich[i] = (uint8_t)(0x30 + i);
    for (int i = 0; i < 16; i++)
        pay[i] = (uint8_t)(0xA0 + i);
    CHECK_EQ(m17n_stream(b, 0xBEEF, lich, 7, 0, pay), 54);
    CHECK(!memcmp(b, "M17 ", 4));
    CHECK_EQ(b[4], 0xBE);
    CHECK_EQ(b[5], 0xEF);
    CHECK(!memcmp(b + 6, lich, 28));
    CHECK_EQ(b[34], 0);
    CHECK_EQ(b[35], 7);
    CHECK(!memcmp(b + 36, pay, 16));
    CHECK_EQ((b[52] << 8 | b[53]), crc_ref(b, 52));
    CHECK_EQ(m17n_parse(b, 54, &s), M17N_STREAM);
    CHECK_EQ(s.id, 0xBEEF);
    CHECK_EQ(s.fn, 7);
    CHECK_EQ(s.last, 0);
    CHECK(s.lich == b + 6);
    CHECK(s.payload == b + 36);
    /* the last frame: 0x8000, and the CRC made after it */
    m17n_stream(b, 1, lich, 0x7FFF, 1, pay);
    CHECK_EQ(b[34], 0xFF);
    CHECK_EQ(b[35], 0xFF);
    CHECK_EQ((b[52] << 8 | b[53]), crc_ref(b, 52));
    CHECK_EQ(m17n_parse(b, 54, &s), M17N_STREAM);
    CHECK_EQ(s.last, 1);
    CHECK_EQ(s.fn, 0x7FFF);
    m17n_stream(b, 1, lich, 0x8005, 0, pay);        /* the bit is ours to set, not the caller's */
    CHECK_EQ(b[34], 0x00);
    /* a bad CRC, a wrong length: dropped ([V]) */
    m17n_stream(b, 1, lich, 3, 1, pay);
    b[40] ^= 1;
    CHECK_EQ(m17n_parse(b, 54, &s), M17N_JUNK);
    b[40] ^= 1;
    CHECK_EQ(m17n_parse(b, 53, &s), M17N_JUNK);
    CHECK_EQ(m17n_parse(b, 54, &s), M17N_STREAM);

    CHECK_EQ(m17n_parse((const uint8_t *)"ACKN", 4, &s), M17N_ACKN);
    CHECK_EQ(m17n_parse((const uint8_t *)"NACK", 4, &s), M17N_NACK);
    CHECK_EQ(m17n_parse((const uint8_t *)"ACKNx", 5, &s), M17N_JUNK);
    m17n_call6("M17-XXX", c6);
    memcpy(b, "PING", 4);
    memcpy(b + 4, c6, 6);
    CHECK_EQ(m17n_parse(b, 10, &s), M17N_PING);
    CHECK_EQ(m17n_parse(b, 9, &s), M17N_JUNK);
    memcpy(b, "DISC", 4);
    CHECK_EQ(m17n_parse(b, 10, &s), M17N_DISC);
    CHECK_EQ(m17n_parse(b, 4, &s), M17N_DISC);
    CHECK_EQ(m17n_parse(b, 3, &s), M17N_JUNK);
    memcpy(b, "PONG", 4);
    CHECK_EQ(m17n_parse(b, 10, &s), M17N_PONG);
}

/* a simulated reflector */
static struct m17l l;
static uint32_t t;
static int up, nack, conns, pongs, discs;

static void reflector(const uint8_t *p, int n)
{
    struct m17n_stream s;

    if (n == 11 && !memcmp(p, "CONN", 4)) {
        conns++;
        if (up)
            m17l_heard(&l, t, m17n_parse((const uint8_t *)(nack ? "NACK" : "ACKN"), 4, &s));
    } else if (n == 10 && !memcmp(p, "PONG", 4)) {
        pongs++;
    } else if (n == 10 && !memcmp(p, "DISC", 4)) {
        discs++;
    }
}

static void run(uint32_t ms, int net, int ping)
{
    for (uint32_t e = 0; e <= ms; e += 100, t += 100) {
        uint8_t out[M17N_OUT_MAX], pg[10];
        struct m17n_stream s;
        int n;

        if (ping && up && t % 5000 == 0) {          /* [V]: every 5 s */
            memcpy(pg, "PING", 4);
            m17n_call6("M17-XXX", pg + 4);
            m17l_heard(&l, t, m17n_parse(pg, 10, &s));
        }
        while ((n = m17l_step(&l, t, net, out)) > 0)
            reflector(out, n);
    }
}

static void link_sm(void)
{
    struct m17n_stream s;
    uint8_t out[10];

    m17l_init(&l);
    t = 0;
    up = 1;
    nack = 0;
    m17l_want(&l, 1, "N0CALL", 'C');
    run(0, 0, 1);
    CHECK_EQ(l.state, M17L_NO_NET);
    run(200, 1, 1);
    CHECK_EQ(l.state, M17L_LINKED);
    CHECK_EQ(conns, 1);
    run(60000, 1, 1);
    CHECK_EQ(l.state, M17L_LINKED);
    CHECK(pongs >= 11);                 /* each PING answered */
    /* PINGs stop: lost */
    run(M17L_SILENT_MS + 500, 1, 0);
    CHECK_EQ(l.state, M17L_WAITING);
    CHECK_EQ(l.losses, 1);
    run(M17L_BACKOFF_MS + 500, 1, 1);
    CHECK_EQ(l.state, M17L_LINKED);
    /* another module: DISC, then CONN to it */
    conns = discs = 0;
    m17l_want(&l, 1, "N0CALL", 'D');
    run(200, 1, 1);
    CHECK_EQ(discs, 1);
    CHECK_EQ(conns, 1);
    CHECK_EQ(l.mod, 'D');
    CHECK_EQ(l.state, M17L_LINKED);
    /* the reflector disconnects us */
    m17l_heard(&l, t, m17n_parse((const uint8_t *)"DISC", 4, &s));
    CHECK_EQ(l.state, M17L_WAITING);
    run(M17L_BACKOFF_MS * 2 + 500, 1, 1);
    CHECK_EQ(l.state, M17L_LINKED);
    /* refused */
    nack = 1;
    m17l_want(&l, 1, "N0CALL", 'Z');
    run(300, 1, 1);
    CHECK_EQ(l.state, M17L_WAITING);
    CHECK_EQ(l.nacks, 1);
    nack = 0;
    /* nobody there */
    up = 0;
    conns = 0;
    m17l_init(&l);
    m17l_want(&l, 1, "N0CALL", 'A');
    run(M17L_ANSWER_MS * M17L_TRIES + 500, 1, 1);
    CHECK_EQ(conns, M17L_TRIES);
    CHECK_EQ(l.state, M17L_WAITING);
    /* LINK off: DISC; switching off: DISC */
    up = 1;
    run(M17L_BACKOFF_MS + 500, 1, 1);
    CHECK_EQ(l.state, M17L_LINKED);
    discs = 0;
    m17l_want(&l, 0, "N0CALL", 'A');
    run(100, 1, 1);
    CHECK_EQ(discs, 1);
    CHECK_EQ(l.state, M17L_OFF);
    m17l_want(&l, 1, "N0CALL", 'A');
    run(200, 1, 1);
    CHECK_EQ(m17l_disc_now(&l, out), 10);
    CHECK(!memcmp(out, "DISC", 4));
    CHECK_EQ(m17l_disc_now(&l, out), 0);
    /* not wanted: no call, no module */
    m17l_init(&l);
    m17l_want(&l, 1, "", 'A');
    CHECK(!l.want);
    m17l_want(&l, 1, "N0CALL", 0);
    CHECK(!l.want);
    m17l_want(&l, 1, "N0#CALL", 'A');
    CHECK(!l.want);
}

int main(void)
{
    calls();
    packets();
    link_sm();
    return check_done("test_m17net");
}
