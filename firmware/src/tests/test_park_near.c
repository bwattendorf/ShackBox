/* The nearest parks from a list on the card (app/park_near.c), and WWFF
 * references (app/pota.c): the programs' own files as they come, quotes,
 * any column order, closed places, bad lines, any cut of the text, noise. */
#include <stdlib.h>
#include "host.h"
#include "../app/pota.c"
#include "../app/rpt.c"
#include "../app/park_near.c"

static struct park_near p, q;

static void feed(struct park_near *n, int prog, const char *t, int cut)
{
    int len = (int)strlen(t);

    park_near_start(n, prog, 42360100, -71058900);
    for (int i = 0; i < len; i += cut)
        park_near_feed(n, t + i, len - i < cut ? len - i : cut);
    park_near_end(n);
}

static void lists(void)
{
    static const char pota[] = "\xEF\xBB\xBF\"reference\",\"name\",\"active\",\"entityId\",\"locationDesc\",\"latitude\",\"longitude\",\"grid\"\r\n"
        "\"US-0003\",\"Far, with a comma\",\"1\",\"291\",\"US-CA\",\"37.7749\",\"-122.4194\",\"CM87\"\r\n"
        "\"US-0001\",\"Near \"\"One\"\"\",\"1\",\"291\",\"US-MA\",\"42.45\",\"-71.0589\",\"FN42\"\r\n"
        "\"US-0004\",\"Closed\",\"0\",\"291\",\"US-MA\",\"42.3601\",\"-71.0589\",\"FN42\"\r\n"
        "\"US-0005\",\"No place\",\"1\",\"291\",\"US-MA\",\"\",\"\",\"\"\r\n"
        "\"US-0002\",\"West\",\"1\",\"291\",\"US-MA\",\"42.3601\",\"-72.0\",\"FN32\"";
    static const char sota[] = "SOTA Summits List (Date=28/12/2026)\nSummitCode,AssociationName,RegionName,SummitName,AltM,AltFt,"
        "GridRef1,GridRef2,Longitude,Latitude,Points\nW1/EM-001,USA,Eastern Mass,Made Up Hill,192,630,-71.1,42.2,-71.1140,42.2119,1\n";
    static const char wwff[] = "reference,status,name,longitude,latitude\nKFF-0001,active,A,-71,42\nKFF-0002,deleted,B,-71.05,42.36\n"
        "US-0001,active,not theirs,-71.05,42.36\n";

    for (int cut = 1; cut < 40; cut += 3) {
        feed(&p, POTA_PROG_POTA, pota, cut);
        CHECK_EQ(p.heading, 1);
        CHECK_EQ(p.n, 3);
        CHECK_STR(p.best[0].ref, "US-0001");
        CHECK_STR(p.best[0].name, "Near \"One\"");
        CHECK_EQ(p.best[0].point, 0);
        CHECK(p.best[0].m > 9900 && p.best[0].m < 10100);       /* 0.0899 degrees north */
        CHECK_STR(p.best[1].ref, "US-0002");
        CHECK_EQ(p.best[1].point, 6);
        CHECK(p.best[1].m > 76500 && p.best[1].m < 78500);      /* 0.9411 degrees west at 42 N */
        CHECK_STR(p.best[2].name, "Far, with a comma");
        feed(&p, POTA_PROG_SOTA, sota, cut);
        CHECK_EQ(p.n, 1);
        CHECK_STR(p.best[0].ref, "W1/EM-001");
        CHECK_STR(p.best[0].name, "Made Up Hill");
        CHECK_EQ(p.best[0].point, 4);
        feed(&p, POTA_PROG_WWFF, wwff, cut);
        CHECK_EQ(p.n, 1);
        CHECK_STR(p.best[0].ref, "KFF-0001");
    }
    feed(&p, POTA_PROG_POTA, "US-0001,no heading,42,-71\n", 7);
    CHECK_EQ(p.heading, 0);
    CHECK_EQ(p.n, 0);
}

/* the eight nearest of many, as a plain sort has them */
static void many(void)
{
    static uint32_t all[2000];
    char t[120];
    int point;

    srand(4);
    for (int round = 0; round < 20; round++) {
        park_near_start(&p, POTA_PROG_POTA, 42360100, -71058900);
        park_near_feed(&p, "ref,lat,lon\n", 12);
        for (int i = 0; i < 2000; i++) {
            int32_t la = rand() % 89000000 - 40000000, lo = rand() % 359000000 - 179000000;
            int n = format(t, sizeof t, "US-%04d,%s%u.%06u,%s%u.%06u\n", i, la < 0 ? "-" : "", (unsigned)(abs(la) / 1000000),
                           (unsigned)(abs(la) % 1000000), lo < 0 ? "-" : "", (unsigned)(abs(lo) / 1000000), (unsigned)(abs(lo) % 1000000));

            park_near_feed(&p, t, n);
            all[i] = rpt_metres(42360100, -71058900, la, lo, &point);
            CHECK(point >= 0 && point < 8);
        }
        CHECK_EQ((int)p.rows, 2000);
        CHECK_EQ(p.n, PARK_NEAR_N);
        for (int k = 0; k < PARK_NEAR_N; k++) {
            int least = 0;

            for (int i = 1; i < 2000; i++)
                if (all[i] < all[least])
                    least = i;
            CHECK_EQ(p.best[k].m, all[least]);
            all[least] = 0xFFFFFFFF;
        }
    }
}

static void noise(void)
{
    static char b[4096];
    static const char some[] = "reference,name,latitude,longitude\"\r\n-.0123456789US";

    srand(9);
    for (int round = 0; round < 3000; round++) {
        int n = rand() % (int)sizeof b;

        for (int i = 0; i < n; i++)
            b[i] = round & 1 ? (char)rand() : some[rand() % (int)(sizeof some - 1)];
        park_near_start(&q, 1 + round % 3, rand() % 180000000 - 90000000, rand() % 360000000 - 180000000);
        if (round % 4)
            park_near_feed(&q, "ref,name,lat,lon\n", 17);
        park_near_feed(&q, b, n);
        park_near_end(&q);
        CHECK(q.n >= 0 && q.n <= PARK_NEAR_N && q.len == 0);
    }
}

static void wwff(void)
{
    static const char *const good[] = { "KFF-1234", "ONFF-0010", "VKFF-0123", "9AFF-0001", "4OFF-9999", "FFF-0001", "ZZZFF-9999" };
    static const char *const bad[] = { "US-1234", "KFF-123", "KFF-12345", "FF-1234", "11FF-1234", "ABCDFF-1234", "KFF1234", "", "K/FF-1234" };
    char t[POTA_REF_MAX + 1], rec[POTA_ADIF_REC_MAX];
    uint8_t b[4];
    struct pota_qso a, c;
    int at = 0, n;

    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++) {
        CHECK_EQ(pota_ref_valid(POTA_PROG_WWFF, good[i], t), 1);
        CHECK_EQ(pota_ref_valid(POTA_PROG_POTA, good[i], t), 0);
        CHECK_EQ(pota_ref_prog(good[i]), POTA_PROG_WWFF);
        CHECK_EQ(pota_wwff_pack(good[i], b), 1);
        CHECK_EQ(pota_wwff_unpack(b, t), 1);
        CHECK_STR(t, good[i]);
    }
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(pota_ref_valid(POTA_PROG_WWFF, bad[i], t), 0);
        CHECK_EQ(pota_wwff_pack(bad[i], b), 0);
        CHECK(!b[0] && !b[1] && !b[2] && !b[3]);
    }
    srand(2);
    for (int i = 0; i < 200000; i++) {          /* any bytes: none, or one of the form */
        for (int k = 0; k < 4; k++)
            b[k] = (uint8_t)rand();
        n = pota_wwff_unpack(b, t);
        CHECK(n ? pota_ref_prog(t) == POTA_PROG_WWFF : !t[0]);
    }
    memset(&a, 0, sizeof a);
    strcpy(a.call, "N0CALL");
    a.date = 20261228;
    a.time = 150000;
    a.hz = 14244000;
    strcpy(a.mode, "SSB");
    a.my_prog = a.their_prog = POTA_PROG_WWFF;
    strcpy(a.my_ref, "KFF-1234");
    strcpy(a.their_ref, "ONFF-0010");
    n = pota_adif_record(rec, sizeof rec, &a, "W1BAW");
    CHECK(n > 0);
    CHECK_EQ(pota_adif_next(rec, n, &at, &c), 1);
    CHECK_EQ(c.my_prog, POTA_PROG_WWFF);
    CHECK_STR(c.my_ref, "KFF-1234");
    CHECK_EQ(c.their_prog, POTA_PROG_WWFF);
    CHECK_STR(c.their_ref, "ONFF-0010");
    {   /* SIG_INFO alone, another program's */
        static const char o[] = "<CALL:6>N0CALL<QSO_DATE:8>20261228<TIME_ON:6>150000<MODE:2>CW<MY_SIG:4>WWFF<MY_SIG_INFO:8>KFF-1234<EOR>";

        at = 0;
        CHECK_EQ(pota_adif_next(o, (int)sizeof o - 1, &at, &c), 1);
        CHECK_EQ(c.my_prog, POTA_PROG_WWFF);
    }
}

int main(void)
{
    lists();
    many();
    noise();
    wwff();
    return check_done("test_park_near");
}
