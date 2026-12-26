/* pota_spot.c and pota_tune.c: the POTA and SOTA spot lists (the
 * simulator card's hand-written fixtures, sim/card/IC-705/POTA, and bad
 * and fuzzed text), the spots' age, and what a touch tunes: only
 * radio_request(), never a transmit path. */
#include <fcntl.h>
#include <unistd.h>
#include "host.h"
#include "lib.h"
#include "../app/pota.c"
#include "../app/pota_spot.c"
#include "../app/civil.c"

/* -- the radio, as pota_tune.c sees it: a request recorded; every way to
 * transmit counted, and each must stay at none */
static int requests, last_mode = -2;
static uint32_t last_hz;
static int transmit_calls;
volatile int radio_want_tx;
void radio_request(uint32_t hz, int mode)
{
    requests++;
    last_hz = hz;
    last_mode = mode;
}
void radio_tx_ask(int seconds, int src) { transmit_calls++; }
int tx_guard_may_key(int src, uint32_t hz, int mode, int digital) { transmit_calls++; return 0; }
void tx_guard_keyed(int on) { transmit_calls++; }
void tx_guard_ptt(int held) { transmit_calls++; }
int radio_tx_audio_source(int src) { transmit_calls++; return 0; }
#include "../app/pota_tune.c"

static char text[16384];

static int read_fixture(const char *name)
{
    char path[128];
    int fd, n;

    format(path, sizeof path, "../../../sim/card/IC-705/POTA/%s", name);
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    n = (int)read(fd, text, sizeof text);
    close(fd);
    return n;
}

static struct pota_spots sp;

static int64_t at(const char *iso)
{
    return pota_spot_time(iso, (int)strlen(iso));
}

static void pota_fixture(void)
{
    int n = read_fixture("POTASPOT.JSN");
    char t[16];

    CHECK(n > 0);
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, text, n, &sp), 4);
    CHECK_EQ(sp.bad, 0);
    /* newest first */
    CHECK_STR(sp.s[0].call, "N5CALL");
    CHECK_STR(sp.s[0].ref, "XX-0003");
    CHECK_EQ(sp.s[0].hz, 146520000);
    CHECK_STR(sp.s[0].mode, "FM");
    CHECK_EQ(sp.s[0].prog, POTA_PROG_POTA);
    CHECK_STR(sp.s[1].call, "N0CALL");
    CHECK_EQ(sp.s[1].hz, 14062000);
    CHECK_STR(sp.s[2].call, "N2CALL/P");
    CHECK_EQ(sp.s[2].hz, 7255500);
    CHECK_STR(sp.s[2].mode, "SSB");
    CHECK_STR(sp.s[3].ref, "XY-10001");
    CHECK_EQ(sp.s[3].t, at("2026-12-16T13:05:00"));
    pota_spot_age(t, sizeof t, &sp.s[1], at("2026-12-16T14:46:55"));
    CHECK_STR(t, "6m");
    pota_spot_age(t, sizeof t, &sp.s[3], at("2026-12-16T14:46:55"));
    CHECK_STR(t, "1h41");
    pota_spot_age(t, sizeof t, &sp.s[3], 0);
    CHECK_STR(t, "--");
    pota_spot_age(t, sizeof t, &sp.s[3], at("2026-12-18T13:05:00"));
    CHECK_STR(t, "2d");
}

static void sota_fixture(void)
{
    int n = read_fixture("SOTASPOT.JSN");

    CHECK(n > 0);
    CHECK_EQ(pota_spot_parse(POTA_PROG_SOTA, text, n, &sp), 3);
    CHECK_EQ(sp.bad, 0);
    CHECK_STR(sp.s[0].call, "N6CALL/P");
    CHECK_STR(sp.s[0].ref, "XX/AA-001");
    CHECK_EQ(sp.s[0].hz, 14062000);
    CHECK_STR(sp.s[0].mode, "CW");          /* in capitals */
    CHECK_EQ(sp.s[0].t, at("2026-12-16T14:42:00"));
    CHECK_STR(sp.s[1].ref, "XX/BB-012");
    CHECK_EQ(sp.s[1].hz, 146520000);
    CHECK_STR(sp.s[2].ref, "XY3/CC-100");
    CHECK_EQ(sp.s[2].hz, 7032000);
    /* the same text as POTA's: no "activator" or "reference": nothing */
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, text, n, &sp), 0);
    CHECK_EQ(sp.bad, 0);
}

static void small_cases(void)
{
    static const char *const empty[] = { "[]", " [ ] ", "[{}]", "[{\"x\":[1,{\"y\":\"]\"}]}]" };
    static const char *const bad[] = {
        "", "{", "[", "[{", "[{\"activator\"", "[{\"activator\":}]", "[1]", "null", "[{\"a\":\"\\q\"}]",
        "[{\"a\":\"\\u12\"}]", "[{\"a\":tru e}]", "[{\"a\":1,}]", "[{\"a\" 1}]", "[{}{}]",
        "[{\"a\":\"no end}]",
    };
    const char *one = "[{\"activator\":\"n0call\",\"reference\":\"xx-0001\",\"frequency\":\"14062.5\","
                      "\"mode\":\"cw\",\"spotTime\":\"2026-12-16T14:40:00Z\",\"extra\":{\"deep\":[[[{}]]]}},"
                      "{\"activator\":\"N1CALL\",\"reference\":\"not a park\",\"frequency\":\"14062\"},"
                      "{\"activator\":\"N1\",\"reference\":\"XX-0002\",\"frequency\":\"14062\"},"
                      "{\"activator\":\"N1CALL\",\"reference\":\"XX-0002\",\"frequency\":\"abc\"},"
                      "{\"activator\":\"N1CALL\",\"reference\":\"XX-0002\",\"frequency\":14070}]";
    char deep[200];
    int k = 0;

    for (unsigned i = 0; i < sizeof empty / sizeof empty[0]; i++) {
        CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, empty[i], (int)strlen(empty[i]), &sp), 0);
        CHECK_EQ(sp.bad, 0);
    }
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, bad[i], (int)strlen(bad[i]), &sp), 0);
        CHECK_EQ(sp.bad, 1);
    }
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, 0, 10, &sp), 0);
    CHECK_EQ(pota_spot_parse(POTA_PROG_NONE, "[]", 2, &sp), 0);
    /* bad spots left out, good ones kept; a number for the frequency too */
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, one, (int)strlen(one), &sp), 2);
    CHECK_EQ(sp.bad, 0);
    CHECK_STR(sp.s[0].call, "N0CALL");
    CHECK_STR(sp.s[0].ref, "XX-0001");
    CHECK_EQ(sp.s[0].hz, 14062500);
    CHECK_EQ(sp.s[1].hz, 14070000);
    CHECK_EQ(sp.s[1].t, 0);                 /* no time: last */
    /* a good spot, then nonsense: the spot is kept, the list marked bad */
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, one, (int)strlen(one) - 1, &sp), 2);
    CHECK_EQ(sp.bad, 1);
    /* nesting past the limit stops it */
    deep[k++] = '[';
    deep[k++] = '{';
    deep[k++] = '"', deep[k++] = 'x', deep[k++] = '"', deep[k++] = ':';
    while (k < 150)
        deep[k++] = '[';
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, deep, k, &sp), 0);
    CHECK_EQ(sp.bad, 1);
    /* times and frequencies */
    CHECK_EQ(at("1970-01-01T00:00:00"), 0);
    CHECK_EQ(at("2026-12-16T14:40:00") - at("2026-12-15T14:40:00"), 86400);
    CHECK_EQ(at("2026-12-16T14:40:00.123"), at("2026-12-16T14:40:00"));
    CHECK_EQ(at("2026-12-16 14:40:00"), at("2026-12-16T14:40:00"));
    CHECK_EQ(at("2026-13-16T14:40:00"), -1);
    CHECK_EQ(at("2026-12-16T14:40"), -1);
    CHECK_EQ(at("2026-12-16T14:40:00+01"), -1);
    CHECK_EQ(pota_hz("14062", 5, 1000), 14062000);
    CHECK_EQ(pota_hz("14.0625", 7, 1000000), 14062500);
    CHECK_EQ(pota_hz("", 0, 1000), 0);
    CHECK_EQ(pota_hz("-5", 2, 1000), 0);
    CHECK_EQ(pota_hz("99999999999", 11, 1000), 0);
    CHECK_EQ(pota_hz("5000000", 7, 1000), 0);    /* past 32 bits of Hz */
}

static void many(void)
{
    static char big[POTA_SPOTS_N * 3 * 120];
    int n = 1;

    big[0] = '[';
    for (int i = 0; i < POTA_SPOTS_N * 3; i++)
        n += format(big + n, (int)sizeof big - n,
                    "%s{\"activator\":\"N%dCALL\",\"reference\":\"XX-%04d\",\"frequency\":\"14062\","
                    "\"spotTime\":\"2026-12-16T%02d:%02d:00\"}",
                    i ? "," : "", i % 10, i, i / 60, i % 60);
    big[n++] = ']';
    CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, big, n, &sp), POTA_SPOTS_N);
    CHECK_STR(sp.s[0].ref, "XX-0071");      /* the newest kept, newest first */
    CHECK_STR(sp.s[POTA_SPOTS_N - 1].ref, "XX-0048");
    for (int i = 1; i < POTA_SPOTS_N; i++)
        CHECK(sp.s[i - 1].t >= sp.s[i].t);
}

static void fuzz(void)
{
    int n = read_fixture("POTASPOT.JSN"), m = read_fixture("SOTASPOT.JSN");
    static char base[2][16384], buf[16384];
    int len[2], ok = 0, rounds = 30000;
    uint32_t seed = 4242;

    CHECK(n > 0 && m > 0);
    read_fixture("POTASPOT.JSN");
    memcpy(base[0], text, n);
    len[0] = n;
    read_fixture("SOTASPOT.JSN");
    memcpy(base[1], text, m);
    len[1] = m;
    for (int r = 0; r < rounds; r++) {
        int w = r & 1, l = len[w], got, good = 1;

        memcpy(buf, base[w], l);
        for (int k = 0; k < 1 + r % 8; k++) {
            seed = seed * 1103515245u + 12345u;
            buf[(seed >> 8) % l] = r % 5 == 0 ? "{}[]\",:\\"[(seed >> 24) % 8] : (char)(seed >> 24);
        }
        if (r % 4 == 0)
            l = (int)((seed >> 3) % l);
        got = pota_spot_parse(w ? POTA_PROG_SOTA : POTA_PROG_POTA, buf, l, &sp);
        good = got >= 0 && got <= POTA_SPOTS_N && got == sp.n;
        for (int i = 0; i < sp.n && good; i++)
            good = strlen(sp.s[i].call) <= POTA_CALL_MAX && strlen(sp.s[i].ref) <= POTA_REF_MAX &&
                   strlen(sp.s[i].mode) <= POTA_MODE_MAX && sp.s[i].hz && sp.s[i].ref[0];
        ok += good;
    }
    CHECK_EQ(ok, rounds);
    /* random bytes */
    for (int r = 0; r < 20000; r++) {
        int l = 1 + r % 200;

        for (int i = 0; i < l; i++) {
            seed = seed * 1103515245u + 12345u;
            buf[i] = (char)(seed >> 24);
        }
        buf[0] = '[';
        pota_spot_parse(POTA_PROG_POTA, buf, l, &sp);
        CHECK(sp.n <= POTA_SPOTS_N);
    }
}

static struct pota_spot spot(uint32_t hz, const char *mode)
{
    struct pota_spot s;

    memset(&s, 0, sizeof s);
    strcpy(s.call, "N0CALL");
    strcpy(s.ref, "XX-0001");
    s.hz = hz;
    strcpy(s.mode, mode);
    return s;
}

static void tuning(void)
{
    static const struct { uint32_t hz; const char *mode; int want; } t[] = {
        { 14062000, "CW", RADIO_CW }, { 7255500, "SSB", RADIO_LSB }, { 14250000, "SSB", RADIO_USB },
        { 3900000, "USB", RADIO_USB }, { 14285000, "LSB", RADIO_LSB }, { 146520000, "FM", RADIO_FM },
        { 29000000, "AM", RADIO_AM }, { 14074000, "FT8", RADIO_USB }, { 14080000, "FT4", RADIO_USB },
        { 14080000, "RTTY", RADIO_RTTY }, { 14080000, "DATA", RADIO_USB }, { 14080000, "", -1 },
        { 14080000, "OTHER", -1 }, { 30000, "CW", RADIO_CW }, { 470000000, "FM", RADIO_FM },
    };
    struct pota_spot s;
    uint32_t hz;
    int mode;

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        s = spot(t[i].hz, t[i].mode);
        CHECK_EQ(pota_spot_tune(&s, &hz, &mode), 0);
        CHECK_EQ(hz, t[i].hz);
        CHECK_EQ(mode, t[i].want);
        /* a touch: one receive request, that frequency and mode */
        requests = 0;
        CHECK_EQ(pota_tune_to(&s), 0);
        CHECK_EQ(requests, 1);
        CHECK_EQ(last_hz, t[i].hz);
        CHECK_EQ(last_mode, t[i].want);
    }
    /* outside what the receiver covers: nothing asked */
    requests = 0;
    s = spot(29999, "CW");
    CHECK_EQ(pota_tune_to(&s), -1);
    s = spot(470000001, "FM");
    CHECK_EQ(pota_tune_to(&s), -1);
    s = spot(1240000000, "FM");
    CHECK_EQ(pota_tune_to(&s), -1);
    CHECK_EQ(pota_tune_to(0), -1);
    CHECK_EQ(requests, 0);
    /* every spot of both fixtures touched: tuned, and never a transmit path */
    for (int w = 0; w < 2; w++) {
        int n = read_fixture(w ? "SOTASPOT.JSN" : "POTASPOT.JSN");

        pota_spot_parse(w ? POTA_PROG_SOTA : POTA_PROG_POTA, text, n, &sp);
        for (int i = 0; i < sp.n; i++)
            CHECK_EQ(pota_tune_to(&sp.s[i]), 0);
    }
    CHECK_EQ(requests, 7);
    CHECK_EQ(transmit_calls, 0);
    CHECK_EQ(radio_want_tx, 0);
}

/* the park's state, for the needed marks: only when it is in one */
static void park_state(void)
{
    static const struct { const char *loc, *want; } t[] = {
        { "\"US-CT\"", "CT" }, { "\"US-CT,US-NY\"", "" }, { "\"CA-ON\"", "" }, { "null", "" }, { "\"US-\"", "" },
        { "\"US-CT,US-NY,US-MA,US-VT,US-NH,US-ME\"", "" },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        int n = format(text, sizeof text, "[{\"activator\":\"K1ABC\",\"reference\":\"US-0001\","
                         "\"frequency\":\"14062\",\"mode\":\"CW\",\"locationDesc\":%s}]", t[i].loc);

        CHECK_EQ(pota_spot_parse(POTA_PROG_POTA, text, n, &sp), 1);
        CHECK_STR(sp.s[0].state, t[i].want);
    }
}

int main(void)
{
    park_state();
    pota_fixture();
    sota_fixture();
    small_cases();
    many();
    fuzz();
    tuning();
    return check_done("test_pota_spot");
}
