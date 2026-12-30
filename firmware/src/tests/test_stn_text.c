/* app/stn_text.c: the station page's rows. Each says where it came from and
 * how old that is; a row with nothing says why, never a bare "not found";
 * the distance and bearing; every reason LOOK UP can have; what is offered
 * beside a typed call; the web's JSON escaped and bounded. Made-up people. */
#include "host.h"
#include "../lib/lib.h"
#include "shackbox_lookup.h"
#include "../app/stn_text.h"
#include "../ui/lang.h"

#define NOW 1797000000u

/* @part is in @t */
static int has(const char *t, const char *part)
{
    for (; *t; t++)
        if (!strncmp(t, part, strlen(part)))
            return 1;
    return 0;
}

static struct stn_info i;
static struct stn_heard h;
static struct stn_view v;
static struct stn_row r;

static void fresh(void)
{
    memset(&i, 0, sizeof i);
    memset(&h, 0, sizeof h);
    memset(&v, 0, sizeof v);
    h.ago_s = STN_AGO_NONE;
    v.i = &i;
    v.h = &h;
    v.now = NOW;
    v.whole = 1;
    strcpy(i.call, "K1ABC");
    for (int k = 0; k < STN_F_N; k++)
        i.st[k] = STN_ST_MISS;
}

static struct stn_from from(int src, uint32_t at, int svc)
{
    struct stn_from f;

    memset(&f, 0, sizeof f);
    f.src = (uint8_t)src;
    f.at = at;
    f.svc = (uint8_t)svc;
    return f;
}

static void test_from(void)
{
    char t[40];

    stn_from_text(from(STN_S_IDS, NOW, 0), NOW, t, sizeof t);
    CHECK(!strncmp(t, "IDS.BIN 2026-12-", 16));         /* a file: its date */
    stn_from_text(from(STN_S_STATIONS, 0, 0), NOW, t, sizeof t);
    CHECK_STR(t, "STATIONS.CSV");                       /* no date: none made up */
    stn_from_text(from(STN_S_SENT, NOW - 130, 0), NOW, t, sizeof t);
    CHECK_STR(t, "sent 2 min ago");
    stn_from_text(from(STN_S_ONLINE, NOW - 12 * 86400, SBX_LOOKUP_QRZ), NOW, t, sizeof t);
    CHECK(has(t, "QRZ") && has(t, "12 days ago"));
    stn_from_text(from(STN_S_ONLINE, NOW - 5, SBX_LOOKUP_HAMQTH), 0, t, sizeof t);
    CHECK(has(t, "HamQTH 2026-12-"));                /* no clock: no age, the date */
    stn_from_text(from(STN_S_PREFIX, 0, 0), NOW, t, sizeof t);
    CHECK_STR(t, "call prefix");
    stn_from_text(from(STN_S_NONE, NOW, 0), NOW, t, sizeof t);
    CHECK_STR(t, "");
    stn_from_text(from(200, NOW, 0), NOW, t, sizeof t);
    CHECK_STR(t, "");
}

static void test_known(void)
{
    fresh();
    strcpy(i.name, "Test Person");
    i.name_from = from(STN_S_CONTACT, 0, 0);
    strcpy(i.city, "Sampletown");
    strcpy(i.state, "CT");
    strcpy(i.country, "United States");
    i.place_from = from(STN_S_IDS, NOW - 86400 * 9, 0);
    i.country_from = from(STN_S_PREFIX, 0, 0);
    i.has_pos = 1;
    i.lat_e6 = 41000000;
    i.lon_e6 = -73000000;
    strcpy(i.grid, "FN31MA");
    i.pos_from = from(STN_S_SENT, NOW - 60, 0);
    i.dmr[0] = 3100001;
    i.dmr[1] = 3100002;
    i.n_dmr = 4;
    i.nxdn = 1234;
    i.id_from = from(STN_S_IDS, NOW - 86400 * 9, 0);
    stn_row(&v, STN_R_NAME, &r);
    CHECK_STR(r.text, "Test Person");
    CHECK_STR(r.from, "your contact");
    stn_row(&v, STN_R_PLACE, &r);
    CHECK_STR(r.text, "Sampletown, CT, United States");
    CHECK(!strncmp(r.from, "IDS.BIN 2026-", 13));
    /* our own place not known: said, not a distance from nowhere */
    stn_row(&v, STN_R_WHERE, &r);
    CHECK(!strncmp(r.text, "FN31MA", 6) && has(r.text, "no GPS fix"));
    v.have_own = 1;
    v.own_lat_e6 = 41000000;
    v.own_lon_e6 = -75000000;           /* two degrees west: 168 km, it is due east */
    stn_row(&v, STN_R_WHERE, &r);
    CHECK_STR(r.text, "FN31MA  168 km  89\xC2\xB0 E");
    CHECK_STR(r.from, "sent 1 min ago");
    i.approx = 1;
    stn_row(&v, STN_R_WHERE, &r);
    CHECK_STR(r.text, "FN31MA  about 168 km  89\xC2\xB0 E");
    i.home = 1;                         /* a portable's: its home, not where it is */
    stn_row(&v, STN_R_WHERE, &r);
    CHECK_STR(r.text, "home FN31MA  about 168 km  89\xC2\xB0 E");
    stn_row(&v, STN_R_IDS, &r);
    CHECK_STR(r.text, "DMR 3100001, 3100002 +2  NXDN 1234");
    CHECK(!strncmp(r.from, "IDS.BIN", 7));
    h.have = h.has_snr = 1;
    h.hz = 14074000;
    h.snr = -12;
    strcpy(h.mode, "FT8");
    h.ago_s = 7200;
    stn_row(&v, STN_R_HEARD, &r);
    CHECK_STR(r.text, "14.074 MHz  FT8  -12 dB");
    CHECK_STR(r.from, "2 h ago");
    h.ago_s = STN_AGO_NONE;
    stn_row(&v, STN_R_HEARD, &r);
    CHECK_STR(r.from, "");              /* when is not known: not said */
    i.st[STN_F_LOGS] = STN_ST_FOUND;
    i.past.n = 3;
    i.past.last.date = 20261207;
    strcpy(i.past.last.band, "20m");
    strcpy(i.past.last.mode, "FT8");
    i.past.last.log = STN_L_POTA;
    stn_row(&v, STN_R_LOGS, &r);
    CHECK_STR(r.text, "3 contacts, last 2026-12-07 20m FT8");
    CHECK_STR(r.from, "POTA log");
    i.past.cut = 1;
    stn_row(&v, STN_R_LOGS, &r);
    CHECK(has(r.text, "(newest logs)"));
    i.st[STN_F_ONLINE] = STN_ST_FOUND;
    i.dxcc = 291;
    i.cq = 5;
    i.itu = 8;
    stn_row(&v, STN_R_SAVED, &r);
    CHECK_STR(r.text, "answer saved: DXCC 291, CQ 5, ITU 8");
}

/* nothing known, whatever the reason: each row says something, marked
 * missing, and none says "not found" */
static void test_why(void)
{
    char t[256];

    for (int st = 0; st <= STN_ST_CHECKING; st++) {
        for (int whole = 0; whole < 2; whole++) {
            for (int id = 0; id < 2; id++) {
                fresh();
                v.whole = whole;
                if (id)
                    i.call[0] = 0;
                for (int k = 0; k < STN_F_N; k++)
                    i.st[k] = (uint8_t)st;
                for (int k = 0; k < STN_ROWS; k++) {
                    stn_row(&v, k, &r);
                    CHECK(r.text[0] != 0);
                    if (st != STN_ST_FOUND)
                        CHECK_EQ(r.missing, 1);
                    CHECK(!has(r.text, "not found"));
                    CHECK(strlen(r.text) < sizeof r.text - 1);
                }
                stn_looked(&v, t, sizeof t);
                CHECK(strlen(t) > 8 && strlen(t) < sizeof t - 1);
                CHECK(!has(t, "not found"));
            }
        }
    }
    fresh();
    i.st[STN_F_PLUG] = STN_ST_NOBUILD;
    i.st[STN_F_IDS] = STN_ST_NOID;
    i.st[STN_F_STATIONS] = STN_ST_NOFILE;
    stn_looked(&v, t, sizeof t);
    CHECK_STR(t, "code plug: not in this version; IDS.BIN: needs its ID, not known; STATIONS.CSV: not on the card");
    for (int k = 0; k < STN_F_N; k++)
        i.st[k] = STN_ST_NOCARD;
    stn_looked(&v, t, sizeof t);
    CHECK_STR(t, "no SD card");                         /* once, not for each file */
    i.st[STN_F_LOGS] = STN_ST_MISS;
    i.past.cut = 1;                     /* not every log was read: not claimed */
    stn_row(&v, STN_R_LOGS, &r);
    CHECK_STR(r.text, "no contact with it in the newest logs");
    /* every why-not of LOOK UP has its own words */
    for (int a = 0; a < STN_WHY_N; a++) {
        CHECK(strlen(stn_why_text(a)) > 10);
        for (int b = 0; b < a; b++)
            CHECK(strcmp(stn_why_text(a), stn_why_text(b)));
    }
    CHECK_STR(stn_why_text(-1), stn_why_text(STN_WHY_NO_TLS));
    CHECK_STR(stn_why_text(STN_WHY_N), stn_why_text(STN_WHY_NO_TLS));
    fresh();
    CHECK_EQ(stn_lookup_why(&i), STN_WHY_APP);          /* a program without a look-up */
    i.call[0] = 0;
    CHECK_EQ(stn_lookup_why(&i), STN_WHY_NO_CALL);
}

static void test_offer(void)
{
    char t[64];

    fresh();
    strcpy(i.country, "United States");
    stn_offer(&i, t, sizeof t);
    CHECK_STR(t, "");                   /* the country alone is no news beside a call typed */
    strcpy(i.name, "Test");
    stn_offer(&i, t, sizeof t);
    CHECK_STR(t, "Test, United States");
    strcpy(i.state, "CT");
    stn_offer(&i, t, sizeof t);
    CHECK_STR(t, "Test, CT");
    stn_offer(&i, t, 6);
    CHECK_STR(t, "Test,");
}

static void test_json(void)
{
    static char t[STN_JSON_MAX];
    int n;

    fresh();
    strcpy(i.name, "A \"B\" \\ C\x01");
    n = stn_json(&v, t, sizeof t);
    CHECK_EQ(n, (int)strlen(t));
    CHECK(has(t, "{\"call\":\"K1ABC\",\"whole\":1,\"rows\":[[\"NAME\",\"A \\\"B\\\" \\\\ C \""));
    CHECK(t[n - 1] == '}');
    CHECK(has(t, "[\"HEARD\","));
    /* nothing looked for (not a call, no ID): not "looking" for ever */
    {
        struct stn_info none;
        struct stn_q q = { .call = "?" };
        char t[256];

        stn_begin(&none, &q);
        v.i = &none;
        v.whole = 1;
        stn_looked(&v, t, sizeof t);
        CHECK_STR(t, "not a callsign");
        v.whole = 0;
        stn_looked(&v, t, sizeof t);
        CHECK(has(t, "looking"));
        v.whole = 1;
        v.i = &i;
    }
    /* not heard: here, or in a card app, which keeps no list and so cannot say so */
    {
        struct stn_heard none = { .ago_s = STN_AGO_NONE };
        struct stn_row r;

        v.h = &none;
        stn_row(&v, STN_R_HEARD, &r);
        CHECK(r.missing && !strcmp(r.text, "not heard since the radio was switched on"));
        none.not_kept = 1;
        stn_row(&v, STN_R_HEARD, &r);
        CHECK(r.missing && !strcmp(r.text, "this app keeps no list of what it heard"));
    }
    {                                   /* it reported our own signal */
        struct stn_heard me = { 0 };

        strcpy(me.me, "-12 dB  20m  5237 km  12 min");
        v.h = &me;
        stn_row(&v, STN_R_HEARD, &r);
        CHECK(!r.missing && !strcmp(r.text, "heard you: -12 dB  20m  5237 km  12 min"));
        me.have = 1;
        me.ago_s = 60;
        strcpy(me.mode, "FT8");
        stn_row(&v, STN_R_HEARD, &r);
        CHECK_STR(r.text, "FT8; heard you: -12 dB  20m  5237 km  12 min");
    }
    v.h = 0;                            /* a web page: it says that itself */
    CHECK(stn_json(&v, t, sizeof t) > 0 && !has(t, "[\"HEARD\","));
    v.h = &h;
    /* the longest there can be fits STN_JSON_MAX */
    memset(i.name, '"', sizeof i.name - 1);
    memset(i.city, '\\', sizeof i.city - 1);
    memset(i.state, '"', sizeof i.state - 1);
    memset(i.country, '"', sizeof i.country - 1);
    CHECK(stn_json(&v, t, STN_JSON_MAX) > 0);
    i.name[0] = i.city[0] = i.state[0] = i.country[0] = 0;
    n = stn_json(&v, t, sizeof t);
    for (int size = 1; size < n; size += 7)
        CHECK_EQ(stn_json(&v, t, size), -1);
}

int main(void)
{
    test_from();
    test_known();
    test_why();
    test_offer();
    test_json();
    return check_done("test_stn_text");
}
