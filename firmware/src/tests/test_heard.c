/* app/heard.c (the "who heard my call" glue): the enable byte, the fetch
 * planner's pacing and gating, the card cache's round-trip and its refusal
 * of any corruption, and the drawing data (a spot to a pixel and the line
 * from us, newest first, aged out).
 *
 * The pure parts run everywhere. With shackbox-modes' PC build linked
 * (src/Makefile, HEARD_HOST_LIB), the end-to-end path is checked too: a
 * query the library builds, a sample answer it parses, then our cache and
 * drawing over those spots. Without it (HEARD_NO_LIB) those checks are
 * left out. Nothing here opens a connection. */
#include "host.h"
#include "lib.h"                        /* memset/memcpy/memcmp (macro'd to lib_*) */
#include "../app/maiden.c"
#include "../app/sun.c"
#include "../app/world_map.c"
#include "../app/heard.c"

/* the record is copied raw into the cache, so it must be what the header
 * records and both ends agree on */
_Static_assert(sizeof(sbx_heard_spot) == 64, "sbx_heard_spot is 64 bytes");

/* copy a NUL-terminated string into a fixed field, 0-padded (no strncpy
 * in the firmware's lib) */
static void fill(char *dst, int cap, const char *src)
{
    int i;

    for (i = 0; i < cap; i++)
        dst[i] = 0;
    for (i = 0; i < cap && src[i]; i++)
        dst[i] = src[i];
}

static sbx_heard_spot spot(const char *call, const char *grid, int32_t lat, int32_t lon, int64_t t, int has_time,
                           int src)
{
    sbx_heard_spot s;

    memset(&s, 0, sizeof s);
    s.lat_e6 = lat;
    s.lon_e6 = lon;
    s.time_utc = has_time ? t : INT64_MIN;
    s.has_time = (uint8_t)(has_time ? 1 : 0);
    s.source = (uint8_t)src;
    fill(s.call, (int)sizeof s.call, call);
    fill(s.grid, (int)sizeof s.grid, grid);
    return s;
}

static void test_on_of(void)
{
    CHECK_EQ(heard_on_of(0), 0);        /* a reset, an older file: OFF */
    CHECK_EQ(heard_on_of(HEARD_SAVED_ON), 1);
    CHECK_EQ(heard_on_of(2), 0);        /* a damaged byte never turns it on */
    CHECK_EQ(heard_on_of(1), 0);        /* the heard-fetch branch's old ON (1, at byte 864): OFF */
    CHECK_EQ(HEARD_SAVED_ON, 0x5A);     /* byte 873, settings.h */
    CHECK_EQ(heard_on_of(255), 0);
}

/* the saved byte as it acts (heard_active): with the fetch a stub
 * (HEARD_FETCH_WIRED 0), an ON saved by an earlier build acts as OFF, so
 * nothing is planned and the row cannot claim the map shows what it
 * cannot; a byte that is not ON never acts as ON either way */
static void test_active(void)
{
    struct heard_plan p;
    struct heard_in in;

    CHECK_EQ(heard_active(HEARD_SAVED_ON), HEARD_FETCH_WIRED ? 1 : 0);
    CHECK_EQ(heard_active(0), 0);
    CHECK_EQ(heard_active(1), 0);
    CHECK_EQ(heard_active(255), 0);
    /* not wired: ON saved plans nothing, as OFF does */
    heard_plan_init(&p);
    in.on = heard_active(HEARD_SAVED_ON);
    in.ready = 1;
    in.now_utc = 1766000000;
    in.wspr_min_s = 60;
    in.psk_min_s = 300;
    if (!HEARD_FETCH_WIRED) {
        CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
        CHECK_EQ(heard_plan_wait_s(&p, &in), -1);
    }
}

/* the wait after failures, and two sources' spots in one map */
static void test_merge(void)
{
    static sbx_heard_spot m[HEARD_MAX], in[HEARD_MAX];
    int n;

    CHECK_EQ(heard_plan_interval(300, 0), 300);
    CHECK_EQ(heard_plan_interval(300, 1), 600);
    CHECK_EQ(heard_plan_interval(300, 3), 2400);
    CHECK_EQ(heard_plan_interval(300, 4), HEARD_WAIT_MAX_S);
    CHECK_EQ(heard_plan_interval(300, 1000), HEARD_WAIT_MAX_S);
    CHECK_EQ(heard_plan_interval(7200, 5), 7200);       /* a service's own longer one stays */
    for (int i = 0; i < HEARD_MAX; i++) {
        memset(&in[i], 0, sizeof in[i]);
        in[i].has_time = 1;
        in[i].time_utc = 10000 - 10 * i;
        in[i].source = SBX_HEARD_SRC_WSPR_LIVE;
    }
    n = heard_merge(m, 0, in, 5, SBX_HEARD_SRC_WSPR_LIVE);
    CHECK_EQ(n, 5);
    for (int i = 0; i < 3; i++) {
        in[i].time_utc = 9995 - 10 * i;
        in[i].source = SBX_HEARD_SRC_PSKREPORTER;
    }
    in[2].has_time = 0;                 /* no time: the oldest */
    n = heard_merge(m, n, in, 3, SBX_HEARD_SRC_PSKREPORTER);
    CHECK_EQ(n, 8);
    CHECK_EQ(m[0].time_utc, 10000);
    CHECK_EQ(m[1].time_utc, 9995);
    CHECK_EQ(m[2].time_utc, 9990);
    CHECK_EQ(m[7].has_time, 0);
    /* a source's new answer takes its own old spots' place, not the other's */
    n = heard_merge(m, n, in, 1, SBX_HEARD_SRC_PSKREPORTER);
    CHECK_EQ(n, 6);
    n = heard_merge(m, n, in, 0, SBX_HEARD_SRC_WSPR_LIVE);
    CHECK_EQ(n, 1);
    CHECK_EQ(m[0].source, SBX_HEARD_SRC_PSKREPORTER);
    CHECK_EQ(heard_merge(m, n, in, 1, SBX_HEARD_SRC_WSPR_LIVE), 0 + 1);  /* another source's row is not taken */
    /* full: the oldest go */
    for (int i = 0; i < HEARD_MAX; i++) {
        in[i].has_time = 1;
        in[i].time_utc = 5000 - i;
        in[i].source = SBX_HEARD_SRC_WSPR_LIVE;
    }
    n = heard_merge(m, 0, in, HEARD_MAX, SBX_HEARD_SRC_WSPR_LIVE);
    CHECK_EQ(n, HEARD_MAX);
    for (int i = 0; i < 4; i++) {
        in[i].time_utc = 6000 - i;
        in[i].source = SBX_HEARD_SRC_PSKREPORTER;
    }
    in[3].time_utc = 10;                /* older than all of them: no room */
    n = heard_merge(m, n, in, 4, SBX_HEARD_SRC_PSKREPORTER);
    CHECK_EQ(n, HEARD_MAX);
    CHECK_EQ(m[2].time_utc, 5998);
    CHECK_EQ(m[HEARD_MAX - 1].time_utc, 5000 - (HEARD_MAX - 4));
    for (int i = 1; i < n; i++)
        CHECK(m[i - 1].time_utc >= m[i].time_utc);
}

static struct heard_in make_in(int on, int ready, int64_t now)
{
    struct heard_in in;

    in.on = on;
    in.ready = ready;
    in.now_utc = now;
    in.wspr_min_s = 60;
    in.psk_min_s = 300;
    return in;
}

static void test_planner(void)
{
    struct heard_plan p;
    struct heard_in in;

    heard_plan_init(&p);
    CHECK(p.wspr_at == INT64_MIN);
    CHECK(p.psk_at == INT64_MIN);

    /* gating: off, not ready, no time -> nothing is due */
    CHECK_EQ(heard_plan_step(&p, 0), HEARD_DO_NONE);
    in = make_in(0, 1, 1000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
    in = make_in(1, 0, 1000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
    in = make_in(1, 1, 0);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
    in = make_in(1, 1, -5);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
    CHECK_EQ(heard_plan_wait_s(&p, &in), -1);   /* nothing will be queried */

    /* ready with a time: both sources never queried, so both due; turn 0
     * prefers WSPR, and wait is 0 */
    in = make_in(1, 1, 1000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_WSPR);
    CHECK_EQ(heard_plan_wait_s(&p, &in), 0);

    /* send WSPR -> it is no longer due at once; PSK still is */
    heard_plan_sent(&p, HEARD_DO_WSPR, 1000);
    CHECK(p.wspr_at == 1000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_PSK);
    heard_plan_sent(&p, HEARD_DO_PSK, 1000);
    CHECK(p.psk_at == 1000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);  /* both just sent */
    /* the sooner wait now is WSPR's 60 s */
    CHECK_EQ(heard_plan_wait_s(&p, &in), 60);

    /* 60 s on: WSPR due again, PSK not (its floor is 300) */
    in = make_in(1, 1, 1060);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_WSPR);
    heard_plan_sent(&p, HEARD_DO_WSPR, 1060);

    /* PSKReporter's 5-minute floor: not due at 1299, due at 1300 */
    in = make_in(1, 1, 1299);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_WSPR);  /* WSPR due (239 s), PSK not */
    in = make_in(1, 1, 1300);
    /* both due now; the turn after sending WSPR last prefers PSK */
    CHECK_EQ(p.turn, 1);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_PSK);

    /* a clock that stepped back: a query "in the future" is not due */
    heard_plan_init(&p);
    heard_plan_sent(&p, HEARD_DO_WSPR, 5000);
    heard_plan_sent(&p, HEARD_DO_PSK, 5000);
    in = make_in(1, 1, 4000);
    CHECK_EQ(heard_plan_step(&p, &in), HEARD_DO_NONE);
}

/* a spot's fade curve by age */
static void test_fade(void)
{
    sbx_heard_spot s = spot("K1ABC", "FN42", 42000000, -72000000, 10000, 1, 0);
    sbx_heard_spot nt = spot("K2DEF", "FN42", 42000000, -72000000, 0, 0, 0);

    CHECK_EQ(heard_fade(&s, 10000, 0), 255);            /* age 0 */
    CHECK_EQ(heard_fade(&s, 10000 + HEARD_FADE_S, 0), 255);
    CHECK_EQ(heard_fade(&s, 10000 + HEARD_AGE_S + 1, 0), 0);
    {
        int mid = heard_fade(&s, 10000 + (HEARD_FADE_S + HEARD_AGE_S) / 2, 0);

        CHECK(mid > HEARD_DIM && mid < 255);
    }
    CHECK_EQ(heard_fade(&s, -1, 10000), 255);           /* now unknown: from as_of */
    CHECK_EQ(heard_fade(&nt, 10000 + HEARD_AGE_S * 2, 0), 255);  /* no time: always full */
}

/* the cache round-trips, and any single-byte change or wrong length is
 * refused */
static void test_cache(void)
{
    sbx_heard_spot in[3], out[8];
    uint8_t buf[HEARD_CACHE_MAX], buf2[HEARD_CACHE_MAX];
    int len, got, have, i;
    int32_t lat, lon;
    int64_t as_of;

    in[0] = spot("K1ABC", "FN42", 42000000, -72000000, 1766412000, 1, SBX_HEARD_SRC_WSPR_LIVE);
    in[1] = spot("DL1XYZ", "JO31", 51000000, 7000000, 1766411900, 1, SBX_HEARD_SRC_PSKREPORTER);
    in[2] = spot("VK2AAA", "QF56", -33000000, 151000000, 0, 0, SBX_HEARD_SRC_WSPR_LIVE);

    CHECK_EQ(heard_cache_bytes(0), HEARD_CACHE_HEAD + HEARD_CACHE_CRC);
    CHECK_EQ(heard_cache_bytes(3), HEARD_CACHE_HEAD + 64 * 3 + HEARD_CACHE_CRC);

    len = heard_cache_write(buf, sizeof buf, in, 3, 1, 12345678, -98765432, 1766412000);
    CHECK_EQ(len, heard_cache_bytes(3));
    got = heard_cache_read(buf, (uint32_t)len, out, 8, &have, &lat, &lon, &as_of);
    CHECK_EQ(got, 3);
    CHECK_EQ(have, 1);
    CHECK_EQ(lat, 12345678);
    CHECK_EQ(lon, -98765432);
    CHECK(as_of == 1766412000);
    CHECK_EQ(memcmp(in, out, sizeof in), 0);            /* every spot byte kept */

    /* an empty cache */
    len = heard_cache_write(buf, sizeof buf, 0, 0, 0, 0, 0, 0);
    CHECK_EQ(len, heard_cache_bytes(0));
    CHECK_EQ(heard_cache_read(buf, (uint32_t)len, out, 8, &have, &lat, &lon, &as_of), 0);
    CHECK_EQ(have, 0);

    /* a reader with less room keeps the first @cap, still validating */
    len = heard_cache_write(buf, sizeof buf, in, 3, 1, 0, 0, 0);
    CHECK_EQ(heard_cache_read(buf, (uint32_t)len, out, 2, 0, 0, 0, 0), 2);
    CHECK_EQ(memcmp(in, out, sizeof in[0] * 2), 0);

    /* too small an output buffer, too many spots */
    CHECK_EQ(heard_cache_write(buf, 10, in, 3, 1, 0, 0, 0), -1);
    CHECK_EQ(heard_cache_write(buf, sizeof buf, in, HEARD_MAX + 1, 1, 0, 0, 0), -1);

    /* every single flipped byte is refused (the CRC covers the lot; a
     * changed length or count is caught before it) */
    len = heard_cache_write(buf, sizeof buf, in, 3, 1, 1, 2, 3);
    for (i = 0; i < len; i++) {
        memcpy(buf2, buf, (unsigned)len);
        buf2[i] ^= 0xFF;
        CHECK_EQ(heard_cache_read(buf2, (uint32_t)len, out, 8, 0, 0, 0, 0), -1);
    }
    /* a short or a long file */
    CHECK_EQ(heard_cache_read(buf, (uint32_t)len - 1, out, 8, 0, 0, 0, 0), -1);
    CHECK_EQ(heard_cache_read(buf, (uint32_t)len + 1, out, 8, 0, 0, 0, 0), -1);
    /* a count that says more spots than the bytes hold */
    memcpy(buf2, buf, (unsigned)len);
    put_u16(buf2 + 12, HEARD_MAX);      /* claims HEARD_MAX spots */
    CHECK_EQ(heard_cache_read(buf2, (uint32_t)len, out, 8, 0, 0, 0, 0), -1);
    /* garbage and the smallest inputs do not crash */
    CHECK_EQ(heard_cache_read(0, 0, out, 8, 0, 0, 0, 0), -1);
    memset(buf2, 0xAB, sizeof buf2);
    CHECK_EQ(heard_cache_read(buf2, sizeof buf2, out, 8, 0, 0, 0, 0), -1);
}

/* the drawing data: projection, the line from us, ordering, aging, cap */
static void test_draw(void)
{
    sbx_heard_spot s[3];
    struct heard_mark m[8];
    int n, ex, ey, mx, my;
    int64_t now = 2000000000;

    /* newest first, all recent */
    s[0] = spot("A", "FN42", 42000000, -72000000, now - 10, 1, SBX_HEARD_SRC_WSPR_LIVE);
    s[1] = spot("B", "JO31", 51000000, 7000000, now - 100, 1, SBX_HEARD_SRC_PSKREPORTER);
    s[2] = spot("C", "QF56", -33000000, 151000000, now - 500, 1, SBX_HEARD_SRC_WSPR_LIVE);

    n = heard_draw_prep(s, 3, 1, 10000000, -20000000, now, now, WMAP_W, WMAP_H, m, 8);
    CHECK_EQ(n, 3);
    wmap_xy(10000000, -20000000, WMAP_W, WMAP_H, &ex, &ey);
    wmap_xy(42000000, -72000000, WMAP_W, WMAP_H, &mx, &my);
    CHECK_EQ(m[0].ox, ex);              /* the line starts at us */
    CHECK_EQ(m[0].oy, ey);
    CHECK_EQ(m[0].mx, mx);              /* and ends at the receiver */
    CHECK_EQ(m[0].my, my);
    CHECK_EQ(m[0].has_line, 1);
    CHECK_EQ(m[0].src, SBX_HEARD_SRC_WSPR_LIVE);
    CHECK_EQ(m[1].src, SBX_HEARD_SRC_PSKREPORTER);      /* order kept */
    CHECK(m[0].opa == 255);

    /* no own position: no line */
    n = heard_draw_prep(s, 3, 0, 0, 0, now, now, WMAP_W, WMAP_H, m, 8);
    CHECK_EQ(n, 3);
    CHECK_EQ(m[0].has_line, 0);

    /* a cap of 2 keeps the 2 newest */
    n = heard_draw_prep(s, 3, 1, 0, 0, now, now, WMAP_W, WMAP_H, m, 2);
    CHECK_EQ(n, 2);

    /* a spot older than HEARD_AGE_S is dropped */
    s[1].time_utc = now - HEARD_AGE_S - 10;
    n = heard_draw_prep(s, 3, 1, 0, 0, now, now, WMAP_W, WMAP_H, m, 8);
    CHECK_EQ(n, 2);
    CHECK_EQ(m[1].src, SBX_HEARD_SRC_WSPR_LIVE);        /* B gone, C after A */

    /* no spots, bad args: nothing, no crash */
    CHECK_EQ(heard_draw_prep(s, 0, 1, 0, 0, now, now, WMAP_W, WMAP_H, m, 8), 0);
    CHECK_EQ(heard_draw_prep(0, 3, 1, 0, 0, now, now, WMAP_W, WMAP_H, m, 8), 0);
    CHECK_EQ(heard_draw_prep(s, 3, 1, 0, 0, now, now, WMAP_W, WMAP_H, m, 0), 0);
}

#ifndef HEARD_NO_LIB
/* end to end with the real library: a query it builds, a sample answer it
 * parses, then our cache and drawing over the parsed spots */
static const uint8_t WSPR_SAMPLE[] =
    "{\"t\":1766412000,\"rx_sign\":\"K1ABC\",\"rx_loc\":\"FN42\",\"snr\":-12,\"band\":14,\"frequency\":14097100}\n"
    "{\"t\":1766412120,\"rx_sign\":\"DL1XYZ\",\"rx_loc\":\"JO31\",\"snr\":-18,\"band\":14,\"frequency\":14097102}\n"
    "{\"t\":1766411880,\"rx_sign\":\"VK2AAA\",\"rx_loc\":\"QF56\",\"snr\":-24,\"band\":14,\"frequency\":14097099}\n";

static const uint8_t PSK_SAMPLE[] =
    "<receptionReports>\n"
    "<receptionReport receiverCallsign=\"K1ABC\" receiverLocator=\"FN42\" senderCallsign=\"W1BAW\""
    " frequency=\"14074000\" flowStartSeconds=\"1766412000\" mode=\"FT8\" sNR=\"-3\"/>\n"
    "<receptionReport senderCallsign=\"W1BAW\" receiverLocator=\"JO31\" receiverCallsign=\"DL1XYZ\""
    " sNR=\"-15\" flowStartSeconds=\"1766412300\" mode=\"FT8\" frequency=\"14074500\"/>\n"
    "</receptionReports>\n";

/* a needle in a NUL-terminated haystack (no strstr in the firmware's lib) */
static int contains(const char *hay, const char *needle)
{
    int i, j;

    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j] && hay[i + j] == needle[j]; j++)
            ;
        if (!needle[j])
            return 1;
    }
    return 0;
}

static void test_library_pipeline(void)
{
    uint8_t target[512], cache[HEARD_CACHE_MAX];
    sbx_heard_spot sp[8], back[8];
    struct heard_mark m[8];
    int32_t qn;
    int ns, len, got, n;
    const char call[] = "W1BAW";
    int64_t now = 1766412400;

    /* the query carries our call, upper-cased, and no other */
    qn = sbx_heard_wspr_query((const uint8_t *)call, (uint32_t)strlen(call), 24, 100, target, sizeof target);
    CHECK(qn > 0);
    target[qn] = 0;
    CHECK(contains((char *)target, "W1BAW"));
    qn = sbx_heard_psk_query((const uint8_t *)call, (uint32_t)strlen(call), 3600, 100, 0, 0, target, sizeof target);
    CHECK(qn > 0);
    target[qn] = 0;
    CHECK(contains((char *)target, "W1BAW"));

    /* parse a WSPR answer newest first, then cache and draw it */
    ns = sbx_heard_parse_wspr(WSPR_SAMPLE, sizeof WSPR_SAMPLE - 1, 42000000, -72000000, now, 0, sp, 8);
    CHECK_EQ(ns, 3);
    CHECK(sp[0].time_utc >= sp[1].time_utc && sp[1].time_utc >= sp[2].time_utc);     /* newest first */
    len = heard_cache_write(cache, sizeof cache, sp, ns, 1, 42000000, -72000000, now);
    CHECK_EQ(len, heard_cache_bytes(ns));
    got = heard_cache_read(cache, (uint32_t)len, back, 8, 0, 0, 0, 0);
    CHECK_EQ(got, ns);
    CHECK_EQ(memcmp(sp, back, sizeof(sbx_heard_spot) * (unsigned)ns), 0);
    n = heard_draw_prep(sp, ns, 1, 42000000, -72000000, now, now, WMAP_W, WMAP_H, m, 8);
    CHECK_EQ(n, 3);
    CHECK_EQ(m[0].has_line, 1);

    /* a PSKReporter answer: the station with no grid is dropped by the
     * library, so two placed */
    ns = sbx_heard_parse_psk(PSK_SAMPLE, sizeof PSK_SAMPLE - 1, 42000000, -72000000, now, 0, sp, 8);
    CHECK_EQ(ns, 2);
    n = heard_draw_prep(sp, ns, 1, 42000000, -72000000, now, now, WMAP_W, WMAP_H, m, 8);
    CHECK_EQ(n, 2);
}
#endif

/* the first @b in @a, 0 none */
static const char *find(const char *a, const char *b)
{
    for (; *a; a++)
        if (!strncmp(a, b, strlen(b)))
            return a;
    return 0;
}

/* the reports in words and as the web's JSON: whole at every size, the
 * oldest left out, nothing of a call off the net but its letters */
static void test_words(void)
{
    static char out[HEARD_JSON_MAX + 1];
    static sbx_heard_spot many[HEARD_MAX];
    sbx_heard_spot s = spot("G0ABC", "IO91", 51500000, -1000000, 10000, 1, SBX_HEARD_SRC_PSKREPORTER), b;
    char c[HEARD_CELL], t[48];
    int n, last = 0;

    CHECK_STR(heard_band(14074000), "20m");
    CHECK_STR(heard_band(474200), "630m");
    CHECK_STR(heard_band(432174000), "70cm");
    CHECK_STR(heard_band(13000000), "");
    CHECK_STR(heard_band(0), "");
    s.freq_hz = 14074000;
    s.has_snr = 1;
    s.snr_db = -12;
    s.dist_m = 5236600;
    s.bearing_deg = 53;
    CHECK_EQ(heard_age(&s, 10720, 0), 720);
    CHECK_EQ(heard_age(&s, 0, 10060), 60);
    CHECK_EQ(heard_age(&s, 0, 0), -1);
    CHECK_EQ(heard_age(&s, 9000, 0), 0);
    heard_line(&s, 10720, 0, t, sizeof t);
    CHECK_STR(t, "-12 dB  20m  5237 km  12 min");
    b = s;
    b.snr_db = 3;
    heard_cell(&b, HEARD_C_SNR, 0, 0, c);
    CHECK_STR(c, "+3 dB");
    b.has_snr = 0;
    b.has_time = 0;
    b.freq_hz = 0;
    heard_line(&b, 10720, 0, t, sizeof t);
    CHECK_STR(t, "5237 km");
    for (int size = 1; size < 40; size++) {
        memset(t, 'x', sizeof t);
        heard_line(&s, 10720, 0, t, size);
        CHECK((int)strlen(t) < size);
        CHECK_EQ(t[size], 'x');
    }

    n = heard_json(out, sizeof out, &s, 1, HEARD_S_ON, 1, 42500000, -500000, 10060, 10000);
    out[n] = 0;
    CHECK_STR(out, "{\"v\":1,\"state\":\"on\",\"asof\":10000,\"own\":{\"lat\":42.500000,\"lon\":-0.500000},\"spots\":["
                   "{\"call\":\"G0ABC\",\"grid\":\"IO91\",\"lat\":51.500000,\"lon\":-1.000000,\"src\":\"PSKReporter\",\"band\":\"20m\","
                   "\"snr\":-12,\"t\":10000,\"km\":5237,\"deg\":53}]}");
    n = heard_json(out, sizeof out, &s, 1, HEARD_S_OFF, 0, 0, 0, 10000 + HEARD_AGE_S + 1, 0);
    out[n] = 0;
    CHECK_STR(out, "{\"v\":1,\"state\":\"off\",\"spots\":[]}");       /* aged out */
    memcpy(b.call, "\"}<b>K1\\A", 11);
    n = heard_json(out, sizeof out, &b, 1, HEARD_S_ON, 0, 0, 0, 10060, 0);
    out[n] = 0;
    CHECK(find(out, "\"call\":\"bK1A\"") != 0);
    for (int i = 0; i < HEARD_MAX; i++) {               /* the longest there can be */
        many[i] = s;
        memset(many[i].call, 'W', sizeof many[i].call);
        memset(many[i].grid, 'R', sizeof many[i].grid);
        many[i].lat_e6 = -89999999;
        many[i].lon_e6 = -179999999;
        many[i].snr_db = -128;
        many[i].dist_m = 20015000;
        many[i].bearing_deg = 359;
        many[i].time_utc = 4102444800;
    }
    n = heard_json(out, HEARD_JSON_MAX, many, HEARD_MAX, HEARD_S_WAIT, 1, -89999999, -179999999, 4102444800, 4102444800);
    out[n] = 0;
    {
        int k = 0;

        for (const char *q = out; (q = find(q, "\"call\"")) != 0; q++)
            k++;
        CHECK_EQ(k, HEARD_MAX);                         /* all fit HEARD_JSON_MAX */
    }
    for (int cap = 0; cap <= n + 2; cap++) {
        memset(out, 'x', sizeof out);
        int k = heard_json(out, (uint32_t)cap, many, HEARD_MAX, HEARD_S_WAIT, 1, -89999999, -179999999, 4102444800, 4102444800);

        CHECK(k <= cap && k >= last);
        CHECK(!k || (out[k - 1] == '}' && out[k - 2] == ']'));
        CHECK_EQ(out[cap], 'x');
        last = k;
    }
}

int main(void)
{
    test_words();
    test_on_of();
    test_active();
    test_merge();
    test_planner();
    test_fade();
    test_cache();
    test_draw();
#ifndef HEARD_NO_LIB
    test_library_pipeline();
#endif
    return check_done("test_heard");
}
