/* pkt_cfg: the packet BBS's settable AUTO limits (app/pkt_cfg.c): the
 * defaults are today's; each range as Bruce set it; a value outside is
 * refused, never clamped; the card file round-trips, and a damaged,
 * short, other-version or out-of-range file gives the defaults. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/pkt_cfg.c"

static void defaults(void)
{
    struct pkt_cfg c;

    pkt_cfg_defaults(&c);
    CHECK_EQ(c.v[PKT_CFG_CONNS], PKT_AUTO_PER_HOUR);
    CHECK_EQ(c.v[PKT_CFG_CONN_MIN] * 60, PKT_AUTO_CONN_S);
    CHECK_EQ(c.v[PKT_CFG_IDLE_MIN] * 60, PKT_AUTO_IDLE_S);
    CHECK_EQ(c.v[PKT_CFG_AIR_S], PKT_AUTO_AIR_S);
    CHECK_EQ(c.v[PKT_CFG_REST_S], PKT_AUTO_REST_S);
    CHECK_EQ(c.v[PKT_CFG_PACLEN], PKT_PACLEN);
    CHECK_EQ(c.v[PKT_CFG_WINDOW], PKT_WINDOW);
    CHECK(pkt_cfg_valid(&c));
}

static void ranges(void)
{
    static const struct { int i; long lo, hi; const char *name; } r[] = {
        { PKT_CFG_CONNS, 1, 10, "conns" },
        { PKT_CFG_CONN_MIN, 1, 30, "conn" },
        { PKT_CFG_IDLE_MIN, 1, 10, "idle" },
        { PKT_CFG_AIR_S, 10, 300, "keyed" },
        { PKT_CFG_REST_S, 10, 600, "rest" },
        { PKT_CFG_PACLEN, 32, 256, "frame" },
        { PKT_CFG_WINDOW, 1, 7, "window" },
    };
    struct pkt_cfg c, before;

    CHECK_EQ((int)(sizeof r / sizeof r[0]), PKT_CFG_N);
    for (unsigned k = 0; k < sizeof r / sizeof r[0]; k++) {
        int i = r[k].i;

        pkt_cfg_defaults(&c);
        CHECK_EQ(pkt_cfg_items[i].lo, r[k].lo);
        CHECK_EQ(pkt_cfg_items[i].hi, r[k].hi);
        CHECK(pkt_cfg_items[i].def >= r[k].lo && pkt_cfg_items[i].def <= r[k].hi);
        CHECK_EQ(pkt_cfg_find(r[k].name), i);
        CHECK_EQ(pkt_cfg_set(&c, i, r[k].lo), 0);
        CHECK_EQ(c.v[i], r[k].lo);
        CHECK_EQ(pkt_cfg_set(&c, i, r[k].hi), 0);
        CHECK_EQ(c.v[i], r[k].hi);
        before = c;
        /* outside: refused, nothing changed (not clamped to the edge) */
        CHECK_EQ(pkt_cfg_set(&c, i, r[k].lo - 1), -1);
        CHECK_EQ(pkt_cfg_set(&c, i, r[k].hi + 1), -1);
        CHECK_EQ(pkt_cfg_set(&c, i, 0), -1);
        CHECK_EQ(pkt_cfg_set(&c, i, -1), -1);
        CHECK_EQ(pkt_cfg_set(&c, i, 70000), -1);
        CHECK(!memcmp(&c, &before, sizeof c));
    }
    CHECK_EQ(pkt_cfg_find("WINDOW"), PKT_CFG_WINDOW);   /* any case */
    CHECK_EQ(pkt_cfg_find("win"), -1);
    CHECK_EQ(pkt_cfg_find(""), -1);
    CHECK_EQ(pkt_cfg_find(0), -1);
    CHECK_EQ(pkt_cfg_set(&c, -1, 5), -1);
    CHECK_EQ(pkt_cfg_set(&c, PKT_CFG_N, 5), -1);
    /* the tables the code sizes from them */
    CHECK_EQ(pkt_cfg_items[PKT_CFG_CONNS].hi, PKT_CFG_CONNS_MAX);
    CHECK_EQ(pkt_cfg_items[PKT_CFG_PACLEN].hi, PKT_CFG_PACLEN_MAX);
}

static void file(void)
{
    struct pkt_cfg c, d;
    uint8_t b[PKT_CFG_BYTES];

    pkt_cfg_defaults(&c);
    pkt_cfg_set(&c, PKT_CFG_CONNS, 2);
    pkt_cfg_set(&c, PKT_CFG_AIR_S, 300);
    pkt_cfg_set(&c, PKT_CFG_PACLEN, 256);
    pkt_cfg_encode(&c, b);
    CHECK(!memcmp(b, "PKTC", 4));
    CHECK_EQ(pkt_cfg_decode(b, sizeof b, &d), 0);
    CHECK(!memcmp(&c, &d, sizeof c));
    /* every single byte damaged: refused, the defaults */
    for (int i = 0; i < PKT_CFG_BYTES; i++) {
        struct pkt_cfg def;

        b[i] ^= 0x10;
        CHECK_EQ(pkt_cfg_decode(b, sizeof b, &d), -1);
        pkt_cfg_defaults(&def);
        CHECK(!memcmp(&d, &def, sizeof d));
        b[i] ^= 0x10;
    }
    CHECK_EQ(pkt_cfg_decode(b, sizeof b - 1, &d), -1);  /* short */
    CHECK_EQ(pkt_cfg_decode(0, 0, &d), -1);
    /* another version, a good CRC: refused */
    c.v[0] = 3;
    pkt_cfg_encode(&c, b);
    b[4] = PKT_CFG_VERSION + 1;
    {
        uint16_t crc = crc_x25(b, PKT_CFG_BYTES - 2);

        b[PKT_CFG_BYTES - 2] = (uint8_t)crc;
        b[PKT_CFG_BYTES - 1] = (uint8_t)(crc >> 8);
    }
    CHECK_EQ(pkt_cfg_decode(b, sizeof b, &d), -1);
    /* a value out of range written with a good CRC (by hand): refused */
    c.v[PKT_CFG_WINDOW] = 9;
    pkt_cfg_encode(&c, b);
    CHECK_EQ(pkt_cfg_decode(b, sizeof b, &d), -1);
    CHECK_EQ(d.v[PKT_CFG_WINDOW], PKT_WINDOW);
}

int main(void)
{
    defaults();
    ranges();
    file();
    return check_done("test_pkt_cfg");
}
