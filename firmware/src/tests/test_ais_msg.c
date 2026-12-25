/* ais_msg.c: the ship table (merging, making room, newest first), the
 * list's columns, positions as text, where a ship goes on the radar, and
 * when AIS.TXT is full. MMSIs are made up with country digits no country
 * has (100, 101), so no real ship is named; positions are open sea. */
#include "host.h"
#include "../apps/ais/ais_msg.c"

static struct sbx_ais_msg pos_msg(uint32_t mmsi, int type, int32_t lat, int32_t lon, int sog, int cog)
{
    struct sbx_ais_msg m;

    memset(&m, 0, sizeof m);
    m.type = type;
    m.mmsi = mmsi;
    m.has_pos = 1;
    m.lat = lat;
    m.lon = lon;
    m.sog = sog;
    m.cog = cog;
    m.heading = 511;
    m.status = 0;
    return m;
}

#define DEG 600000                      /* 1/10000 minute a degree */
#define MIN 10000

static void test_table(void)
{
    static struct ais_table t;
    struct sbx_ais_msg m;
    uint8_t order[AIS_SHIPS];
    int k;

    ais_table_clear(&t);
    CHECK_EQ(ais_table_order(&t, order), 0);
    m = pos_msg(100000001, 1, 50 * DEG + 12345, -(4 * DEG + 30 * MIN), 123, 2345);
    k = ais_table_put(&t, &m, 100);
    CHECK(k >= 0);
    CHECK_EQ(t.s[k].mmsi, 100000001);
    CHECK_EQ(t.s[k].cls, 'A');
    CHECK(t.s[k].has_pos);
    CHECK_EQ(t.s[k].lat, 50 * DEG + 12345);
    CHECK_EQ(t.s[k].sog, 123);
    CHECK_EQ(t.s[k].cog, 2345);
    CHECK_EQ(t.s[k].heading, AIS_NO_HDG);
    CHECK_EQ(t.s[k].status, 0);
    CHECK_STR(t.s[k].name, "");

    /* type 5: the name and call sign merged into the same ship; padding cut */
    memset(&m, 0, sizeof m);
    m.type = 5;
    m.mmsi = 100000001;
    memcpy(m.name, "N0CALL TEST VESSEL@@", 20);
    memcpy(m.callsign, "K1ABC  ", 7);
    m.ship_type = 70;
    CHECK_EQ(ais_table_put(&t, &m, 110), k);
    CHECK_STR(t.s[k].name, "N0CALL TEST VESSEL");
    CHECK_STR(t.s[k].call, "K1ABC");
    CHECK_EQ(t.s[k].ship_type, 70);
    CHECK(t.s[k].has_pos);              /* the position kept */
    CHECK_EQ(t.s[k].msgs, 2);
    CHECK_EQ(t.s[k].heard, 110);

    /* class B: 18 the position, 24 A the name, 24 B the call sign */
    m = pos_msg(101000002, 18, 50 * DEG, -4 * DEG, 55, 900);
    k = ais_table_put(&t, &m, 120);
    CHECK_EQ(t.s[k].cls, 'B');
    CHECK_EQ(t.s[k].status, 15);        /* class B has none */
    memset(&m, 0, sizeof m);
    m.type = 24;
    m.mmsi = 101000002;
    m.part = 0;
    memcpy(m.name, "SAMPLE YACHT", 12);
    ais_table_put(&t, &m, 121);
    m.part = 1;
    m.name[0] = 0;
    memcpy(m.callsign, "N0CALL", 6);
    m.ship_type = 37;
    ais_table_put(&t, &m, 122);
    CHECK_STR(t.s[k].name, "SAMPLE YACHT");
    CHECK_STR(t.s[k].call, "N0CALL");
    CHECK_EQ(t.s[k].ship_type, 37);
    CHECK_EQ(t.s[k].cls, 'B');

    /* not available and out of range: kept as unknown */
    m = pos_msg(100000003, 3, 91 * DEG, 181 * DEG, 1023, 3600);
    m.heading = 400;
    k = ais_table_put(&t, &m, 130);
    CHECK(!t.s[k].has_pos);
    CHECK_EQ(t.s[k].sog, AIS_NO_SOG);
    CHECK_EQ(t.s[k].cog, AIS_NO_COG);
    CHECK_EQ(t.s[k].heading, AIS_NO_HDG);
    m.mmsi = 0;
    CHECK_EQ(ais_table_put(&t, &m, 131), -1);

    /* newest first */
    CHECK_EQ(ais_table_order(&t, order), 3);
    CHECK_EQ(t.s[order[0]].mmsi, 100000003);
    CHECK_EQ(t.s[order[1]].mmsi, 101000002);
    CHECK_EQ(t.s[order[2]].mmsi, 100000001);

    /* full: the one heard longest ago makes room */
    for (uint32_t i = 0; i < AIS_SHIPS - 3; i++) {
        m = pos_msg(100000100 + i, 1, 50 * DEG, -4 * DEG, 0, 0);
        ais_table_put(&t, &m, 200 + i);
    }
    CHECK_EQ(ais_table_order(&t, order), AIS_SHIPS);
    m = pos_msg(100000999, 1, 50 * DEG, -4 * DEG, 0, 0);
    k = ais_table_put(&t, &m, 400);
    CHECK_EQ(ais_table_order(&t, order), AIS_SHIPS);
    CHECK_EQ(t.s[order[0]].mmsi, 100000999);
    for (int i = 0; i < AIS_SHIPS; i++)
        CHECK(t.s[i].mmsi != 100000001);   /* heard at 110: the oldest, gone */
    CHECK_EQ(t.s[k].msgs, 1);
    CHECK_STR(t.s[k].name, "");
}

static void test_text(void)
{
    static struct ais_ship s;
    struct ais_cols c;
    char t[40];

    ais_pos_text(t, sizeof t, 50 * DEG + 12 * MIN + 3456, -(4 * DEG + 30 * MIN + 1234));
    CHECK_STR(t, "50 12.346N 004 30.123W");
    ais_pos_text(t, sizeof t, -(33 * DEG + 59 * MIN + 9996), 151 * DEG);
    CHECK_STR(t, "34 00.000S 151 00.000E");    /* rounded up into the next degree */
    ais_pos_text(t, sizeof t, 0, -180 * DEG);
    CHECK_STR(t, "00 00.000N 180 00.000W");

    ais_age_text(t, sizeof t, 45);
    CHECK_STR(t, "45s");
    ais_age_text(t, sizeof t, 600);
    CHECK_STR(t, "10m");
    ais_age_text(t, sizeof t, 7200);
    CHECK_STR(t, "2h");
    ais_age_text(t, sizeof t, 200000);
    CHECK_STR(t, "2d");

    memset(&s, 0, sizeof s);
    s.mmsi = 1234567;
    s.heard = 1000;
    s.has_pos = 1;
    s.lat = 50 * DEG;
    s.lon = -4 * DEG;
    s.sog = 123;
    s.cog = 2345;
    ais_cols(&c, &s, 1030);
    CHECK_STR(c.mmsi, "001234567");     /* MMSIs always nine digits */
    CHECK_STR(c.name, "-");
    CHECK_STR(c.pos, "50 00.000N 004 00.000W");
    CHECK_STR(c.course, "234 12.3");
    CHECK_STR(c.age, "30s");
    memcpy(s.call, "K1ABC", 6);
    s.has_pos = 0;
    s.sog = AIS_NO_SOG;
    s.cog = AIS_NO_COG;
    ais_cols(&c, &s, 1000);
    CHECK_STR(c.name, "K1ABC");
    CHECK_STR(c.pos, "---");
    CHECK_STR(c.course, "--- ---");
    memcpy(s.name, "SAMPLE YACHT", 13);
    s.sog = 1022;                       /* 102.2 knots or more: shown as such */
    ais_cols(&c, &s, 1000);
    CHECK_STR(c.name, "SAMPLE YACHT");
    CHECK_STR(c.course, "--- 102.2");
}

static void test_place(void)
{
    int32_t e, n;

    /* the cosine: 1 at the equator, 0.5 at 60 degrees, 0 at the poles */
    CHECK_EQ(ais_cos_q15(0), 32768);
    CHECK(ais_cos_q15(60 * DEG) >= 16383 && ais_cos_q15(60 * DEG) <= 16385);
    CHECK(ais_cos_q15(-60 * DEG) == ais_cos_q15(60 * DEG));
    CHECK(ais_cos_q15(45 * DEG) >= 23169 && ais_cos_q15(45 * DEG) <= 23171);    /* 0.70711 */
    CHECK(ais_cos_q15(89 * DEG + 59 * MIN) >= 0 && ais_cos_q15(89 * DEG + 59 * MIN) < 20);
    CHECK_EQ(ais_cos_q15(90 * DEG), 0);
    for (int d = 0; d < 90; d++)        /* never rising */
        CHECK(ais_cos_q15((d + 1) * DEG) <= ais_cos_q15(d * DEG));

    /* a minute north is 1852 m; a minute east at 60 degrees, 926 m */
    CHECK_EQ(ais_offset(60000000, 0, 60 * DEG + MIN, 0, &e, &n), 0);
    CHECK_EQ(e, 0);
    CHECK_EQ(n, 1852);
    CHECK_EQ(ais_offset(60000000, 10000000, 60 * DEG, 10 * DEG + MIN, &e, &n), 0);
    CHECK(e >= 925 && e <= 927);
    CHECK_EQ(n, 0);
    /* south-west, and across the date line */
    CHECK_EQ(ais_offset(0, 0, -10 * MIN, -10 * MIN, &e, &n), 0);
    CHECK_EQ(e, -18520);
    CHECK_EQ(n, -18520);
    CHECK_EQ(ais_offset(0, 179990000, 0, -(179 * DEG + 59 * MIN), &e, &n), 0);  /* 179.99E to 179.98333W */
    CHECK(e > 1500 && e < 3000);
    CHECK_EQ(ais_offset(0, -179990000, 0, 179 * DEG + 59 * MIN, &e, &n), 0);
    CHECK(e < -1500 && e > -3000);
    CHECK_EQ(ais_offset(0, 0, 5 * DEG, 0, &e, &n), -1);    /* 555 km: too far */

    CHECK_EQ(ais_dist(3000, 4000), 5000);
    CHECK_EQ(ais_dist(-3000, -4000), 5000);
    CHECK_EQ(ais_dist(0, 0), 0);
    CHECK_EQ(ais_dist(500000, 500000), 707106);

    CHECK_EQ(ais_bearing(0, 0), 0);
    CHECK_EQ(ais_bearing(0, 100), 0);
    CHECK_EQ(ais_bearing(100, 0), 90);
    CHECK_EQ(ais_bearing(0, -100), 180);
    CHECK_EQ(ais_bearing(-100, 0), 270);
    CHECK_EQ(ais_bearing(100, 100), 45);
    CHECK_EQ(ais_bearing(-100, -100), 225);
    CHECK_EQ(ais_bearing(1000, 1732), 30);     /* tan 30 = 0.577 */
    CHECK_EQ(ais_bearing(1732, -1000), 120);
    CHECK_EQ(ais_bearing(-1000, -1732), 210);
    CHECK_EQ(ais_bearing(-1732, 1000), 300);
    CHECK_EQ(ais_bearing(-1, 100000), 0);      /* 359.9994: rounded to 360, said as 0 */
}

static void test_rotate(void)
{
    CHECK(!ais_rotate_due(0, AIS_FILE_MAX + 10));
    CHECK(!ais_rotate_due(AIS_FILE_MAX - 100, 100));
    CHECK(ais_rotate_due(AIS_FILE_MAX - 100, 101));
}

int main(void)
{
    test_table();
    test_text();
    test_place();
    test_rotate();
    return check_done("ais_msg");
}
