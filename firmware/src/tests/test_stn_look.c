/* One station's facts by one rule (app/stn_look.c): calls and portable
 * calls, the order of the sources whichever answers first, what the
 * station sent over what a file says, the prefix's country and place,
 * the distance and bearing, and the logs read in any split. Made-up
 * stations only (K1ABC, W1ABC). */
#include "host.h"
#include "lib.h"
#include "../app/stn_look.c"

static struct stn_from from(int src, uint32_t at)
{
    struct stn_from f = { at, (uint8_t)src, 0 };

    return f;
}

static void test_calls(void)
{
    char c[STN_CALL];

    CHECK_EQ(stn_norm("w1abc", c), 0);
    CHECK_STR(c, "W1ABC");
    CHECK_EQ(stn_norm("<K1ABC>", c), 0);        /* FT8's hashed call */
    CHECK_STR(c, "K1ABC");
    CHECK_EQ(stn_norm("K1ABC-9", c), 0);        /* APRS's SSID */
    CHECK_STR(c, "K1ABC");
    CHECK_EQ(stn_norm("K1ABC  B", c), 0);       /* D-STAR's module */
    CHECK_STR(c, "K1ABC");
    CHECK_EQ(stn_norm("W1ABC/P", c), 0);
    CHECK_STR(c, "W1ABC/P");
    CHECK_EQ(stn_norm("W1ABC/", c), 0);
    CHECK_STR(c, "W1ABC");
    CHECK_EQ(stn_norm("", c), -1);
    CHECK_EQ(stn_norm(0, c), -1);
    CHECK_EQ(stn_norm("73", c), -1);
    CHECK_EQ(stn_norm("CQCQCQ", c), -1);
    CHECK_EQ(stn_norm("**********", c), -1);
    CHECK_EQ(stn_norm("3027527", c), -1);       /* an ID is not a call */
    CHECK_EQ(stn_norm("K1ABC\xC3\xA9", c), -1);
    CHECK_EQ(stn_norm("K1ABCDEFGHIJKLMNOP", c), -1);
    CHECK_STR(c, "");

    stn_base("W1ABC/P", c);
    CHECK_STR(c, "W1ABC");
    stn_base("VE3/W1ABC", c);
    CHECK_STR(c, "W1ABC");
    stn_base("VE3/W1ABC/QRP", c);
    CHECK_STR(c, "W1ABC");
    stn_base("W1ABC", c);
    CHECK_STR(c, "W1ABC");
    stn_base("W1ABC/6", c);
    CHECK_STR(c, "W1ABC");
    CHECK(stn_same("w1abc/p", "VE3/W1ABC"));
    CHECK(!stn_same("W1ABC", "W1ABD"));
    CHECK(!stn_same("", ""));

    /* who sent a decoded message */
    CHECK_EQ(stn_in_text("CQ K1ABC FN42", c), 0);
    CHECK_STR(c, "K1ABC");
    CHECK_EQ(stn_in_text("CQ DX K1ABC FN42", c), 0);
    CHECK_STR(c, "K1ABC");
    CHECK_EQ(stn_in_text("K1ABC W1ABC -12", c), 0);
    CHECK_STR(c, "W1ABC");
    CHECK_EQ(stn_in_text("K1ABC W1ABC RR73", c), 0);
    CHECK_STR(c, "W1ABC");
    CHECK_EQ(stn_in_text("<K1ABC> W1ABC/P R FN42", c), 0);
    CHECK_STR(c, "W1ABC/P");
    CHECK_EQ(stn_in_text("W1ABC: K1ABC HEARTBEAT SNR -05", c), 0);
    CHECK_STR(c, "W1ABC");
    CHECK_EQ(stn_in_text("RR73 FN42 73 599", c), -1);
    CHECK_EQ(stn_in_text("", c), -1);

    /* a finger on decoded text: the call there, or beside it on that line */
    {
        static const char t[] = "CQ CQ DE K1ABC K1ABC PSE K\nW1ABC/P DE K1ABC 599\nTNX";
        static const struct { int at; const char *call; } on[] = {
            { 9, "K1ABC" }, { 13, "K1ABC" }, { 14, "K1ABC" }, { 6, "K1ABC" }, { 21, "K1ABC" },
            { 27, "W1ABC/P" }, { 33, "W1ABC/P" }, { 40, "K1ABC" }, { 45, "K1ABC" },
        };
        static const int off[] = { 0, 4, 25, 26, 48, 51, 100, -1 };

        for (unsigned i = 0; i < sizeof on / sizeof on[0]; i++) {
            CHECK_EQ(stn_at_text(t, on[i].at, c), 0);
            CHECK_STR(c, on[i].call);
        }
        for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
            CHECK_EQ(stn_at_text(t, off[i], c), -1);
            CHECK_STR(c, "");
        }
        CHECK_EQ(stn_at_text("", 0, c), -1);
        CHECK_EQ(stn_at_text("K1ABC@winlink.org", 0, c), -1);
        CHECK_EQ(stn_at_text("K1ABC", 0, c), 0);
        /* a word far longer than a call, the finger in its middle: not the end of it */
        CHECK_EQ(stn_at_text("XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXK1ABC", 38, c), -1);
    }
}

/* the same words from every source, in both orders: the better one stays */
static void test_order(void)
{
    static const int names[] = { STN_S_CONTACT, STN_S_PEOPLE, STN_S_IDS, STN_S_ONLINE };
    static const char *const text[] = { "contact", "people", "ids", "online" };
    static const int places[] = { STN_S_SENT, STN_S_STATIONS, STN_S_ONLINE };
    struct stn_q q = { .call = "K1ABC" };
    struct stn_info i;

    for (int a = 0; a < 4; a++)
        for (int b = 0; b < 4; b++) {
            stn_begin(&i, &q);
            stn_name(&i, from(names[a], 5), text[a]);
            stn_name(&i, from(names[b], 6), text[b]);
            CHECK_STR(i.name, text[a < b ? a : b]);
            CHECK_EQ(i.name_from.src, names[a < b ? a : b]);
            CHECK_EQ(i.name_from.at, a <= b ? (a == b && names[a] == STN_S_ONLINE ? 6 : 5) : 6);
        }
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) {
            stn_begin(&i, &q);
            CHECK_EQ(i.approx, 1);              /* the prefix's until something says better */
            stn_pos(&i, from(places[a], 5), (a + 1) * 1000000, 1000000, 0);
            stn_pos(&i, from(places[b], 5), (b + 1) * 1000000, 1000000, 0);
            CHECK_EQ(i.lat_e6, ((a < b ? a : b) + 1) * 1000000);
            CHECK_EQ(i.pos_from.src, places[a < b ? a : b]);
            CHECK_EQ(i.approx, 0);
        }

    /* a call in two sources: each part from the best that has it */
    stn_begin(&i, &q);
    stn_name(&i, from(STN_S_ONLINE, 100), "Robert Example");
    stn_place(&i, from(STN_S_ONLINE, 100), "Boston", "MA", "United States of A");
    stn_name(&i, from(STN_S_CONTACT, 0), "Bob");
    CHECK_STR(i.name, "Bob");
    CHECK_EQ(i.name_from.src, STN_S_CONTACT);
    CHECK_STR(i.city, "Boston");
    CHECK_EQ(i.place_from.src, STN_S_ONLINE);
    CHECK_EQ(i.place_from.at, 100);
    CHECK_STR(i.country, "United States of A");         /* over the prefix's */
    CHECK_EQ(i.country_from.src, STN_S_ONLINE);
    stn_name(&i, from(STN_S_CONTACT, 0), "");           /* nothing said: nothing lost */
    CHECK_STR(i.name, "Bob");
    /* the prefix never gives a name or a town */
    stn_begin(&i, &q);
    stn_name(&i, from(STN_S_PREFIX, 0), "x");
    stn_place(&i, from(STN_S_PREFIX, 0), "x", "y", 0);
    CHECK_STR(i.name, "");
    CHECK_STR(i.city, "");
    CHECK_STR(i.country, "United States");
    CHECK_EQ(i.country_from.src, STN_S_PREFIX);

    /* the IDs: the one it called with, then a file's with the others */
    q.id = 9990001;
    q.id_kind = STN_ID_DMR;
    stn_begin(&i, &q);
    CHECK_EQ(i.dmr[0], 9990001);
    CHECK_EQ(i.n_dmr, 1);
    CHECK_EQ(i.id_from.src, STN_S_SENT);
    stn_ids(&i, from(STN_S_PEOPLE, 0), (const uint32_t[2]){ 9990001, 9990002 }, 3, 77, 0);
    CHECK_EQ(i.n_dmr, 3);
    CHECK_EQ(i.dmr[1], 9990002);
    CHECK_EQ(i.nxdn, 77);

    /* a name longer than its room is cut between characters */
    stn_begin(&i, &q);
    stn_name(&i, from(STN_S_IDS, 0), "123456789012345678901234567890123456789\xC3\xA9");
    CHECK_STR(i.name, "123456789012345678901234567890123456789");
}

static void test_portable(void)
{
    struct stn_q q = { .call = "w1abc/p" };
    struct stn_info i;

    /* /P: its own district; the home's place, said to be the home's */
    stn_begin(&i, &q);
    CHECK_STR(i.call, "W1ABC/P");
    CHECK_STR(i.base, "W1ABC");
    CHECK_EQ(i.portable, 1);
    CHECK_EQ(i.away, 0);
    CHECK_EQ(i.approx, 1);
    stn_pos(&i, from(STN_S_STATIONS, 0), 42360000, -71060000, 1);
    CHECK_EQ(i.approx, 0);
    CHECK_EQ(i.home, 1);
    /* what it sent is where it is */
    stn_pos(&i, from(STN_S_SENT, 0), 44000000, -70000000, 0);
    CHECK_EQ(i.home, 0);
    CHECK_EQ(i.lat_e6, 44000000);

    /* in Canada, or in call area 6: never its home's place */
    strcpy(q.call, "VE3/W1ABC");
    stn_begin(&i, &q);
    CHECK_EQ(i.away, 1);
    CHECK_STR(i.country, "Canada");
    stn_pos(&i, from(STN_S_STATIONS, 0), 42360000, -71060000, 1);
    CHECK_EQ(i.approx, 1);
    CHECK_EQ(i.pos_from.src, STN_S_PREFIX);
    strcpy(q.call, "W1ABC/6");
    stn_begin(&i, &q);
    CHECK_EQ(i.away, 1);
    CHECK_EQ(i.lat_e6, 37000000);
    /* a file's line for the portable call itself is its place */
    stn_pos(&i, from(STN_S_STATIONS, 0), 38000000, -121000000, 0);
    CHECK_EQ(i.approx, 0);

    /* found by its ID, the call later */
    memset(&q, 0, sizeof q);
    q.id = 9990001;
    q.id_kind = STN_ID_DMR;
    stn_begin(&i, &q);
    CHECK_STR(i.call, "");
    CHECK_EQ(i.has_pos, 0);
    stn_set_call(&i, "K1ABC");
    CHECK_STR(i.call, "K1ABC");
    CHECK_STR(i.country, "United States");
    CHECK_EQ(i.has_pos, 1);
    stn_set_call(&i, "W1ABC");              /* the first stays */
    CHECK_STR(i.call, "K1ABC");
    /* what is not a call: nothing, and no fault */
    memset(&q, 0, sizeof q);
    strcpy(q.call, "CQCQCQ");
    stn_begin(&i, &q);
    CHECK_STR(i.call, "");
}

static void test_places(void)
{
    struct stn_q q = { .call = "K1ABC", .grid = "FN42" };
    struct stn_info i;
    uint32_t km;
    int deg;

    stn_begin(&i, &q);
    CHECK_EQ(i.has_pos, 1);
    CHECK_EQ(i.approx, 0);
    CHECK_EQ(i.pos_from.src, STN_S_SENT);
    CHECK_STR(i.grid, "FN42");              /* as sent: not 6 characters made up */
    strcpy(q.grid, "ZZ99");
    stn_begin(&i, &q);
    CHECK_EQ(i.approx, 1);
    CHECK_STR(i.grid, "");
    q.grid[0] = 0;
    q.has_pos = 1;
    q.lat_e6 = 0;
    q.lon_e6 = 10000000;
    stn_begin(&i, &q);
    CHECK_STR(i.grid, "JJ50aa");
    CHECK_EQ(stn_path(&i, 0, 0, &km, &deg), 0);
    CHECK_EQ(deg, 90);
    CHECK(km >= 1108 && km <= 1116);
    CHECK_EQ(stn_path(&i, 0, 20000000, &km, &deg), 0);
    CHECK_EQ(deg, 270);
    i.lat_e6 = 10000000;
    CHECK_EQ(stn_path(&i, 0, 10000000, &km, &deg), 0);
    CHECK_EQ(deg, 0);
    CHECK_EQ(stn_path(&i, 20000000, 10000000, &km, &deg), 0);
    CHECK_EQ(deg, 180);
    CHECK_EQ(stn_path(&i, 10000000, 10000000, &km, &deg), 0);
    CHECK_EQ(km, 0);
    /* over the date line */
    i.lat_e6 = 0;
    i.lon_e6 = -179000000;
    CHECK_EQ(stn_path(&i, 0, 179000000, &km, &deg), 0);
    CHECK_EQ(deg, 90);
    CHECK(km >= 220 && km <= 224);
    /* Boston to London: 5265 km at 53 degrees (the great circle) */
    i.lat_e6 = 51507000;
    i.lon_e6 = -128000;
    CHECK_EQ(stn_path(&i, 42360000, -71058000, &km, &deg), 0);
    CHECK(km > 5230 && km < 5300);
    CHECK(deg >= 52 && deg <= 54);
    /* and back: 288 */
    i.lat_e6 = 42360000;
    i.lon_e6 = -71058000;
    CHECK_EQ(stn_path(&i, 51507000, -128000, &km, &deg), 0);
    CHECK(deg >= 287 && deg <= 289);
    i.has_pos = 0;
    CHECK_EQ(stn_path(&i, 0, 0, &km, &deg), -1);
    stn_pos(&i, from(STN_S_SENT, 0), 91000000, 0, 0);       /* off the globe */
    CHECK_EQ(i.has_pos, 0);
    {
        char g[9];

        stn_grid(90000000, 180000000, g);
        CHECK_STR(g, "RR99xx");
        stn_grid(-90000000, -180000000, g);
        CHECK_STR(g, "AA00aa");
        stn_grid(90000001, 0, g);
        CHECK_STR(g, "");
    }
}

static const char adif[] =
    "ShackBox: contacts <not a field\n<ADIF_VER:5>3.1.4<EOH>\n"
    "<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:6>120000<FREQ:9>14.074000<MODE:3>FT8<EOR>\n"
    "<call:7>K1ABC/P<qso_date:8:D>20261215<time_on:4>1830<BAND:3>40m<MODE:4>MFSK<SUBMODE:3>FT4<eor>\n"
    "<CALL:5>W1ABC<QSO_DATE:8>20261220<TIME_ON:6>120000<BAND:3>20m<MODE:3>SSB<EOR>\n"
    "<CALL:5>K1ABC<QSO_DATE:8>20261210<TIME_ON:6>010203<COMMENT:12><CALL:5>XXXX<BAND:4>70cm<MODE:2>FM<EOR>\n";

static const char contest[] =
    "S|FD|3A MA|*00\r\n"
    "Q|20260627|180102|14250000|SSB|K1ABC|3A MA|2B CT*11\r\n"
    "Q|20260627|190102|7030000|CW|K1ABC|3A MA|2B CT*11\r\n"
    "Q|20260627|200102|7030000|CW|K1AB\r\n"            /* cut short: skipped */
    "X|20260627|190102|K1ABC*11\r\n"
    "Q|20260627|210102|7030000|CW|W1ABC|3A MA|2B CT*11";

static void feed(struct stn_log *l, int log, const char *t, int part_n)
{
    int n = (int)strlen(t);

    stn_log_file(l, log);
    for (int k = 0; k < n; k += part_n)
        stn_log_feed(l, t + k, n - k < part_n ? n - k : part_n);
    stn_log_end(l);
}

static void test_logs(void)
{
    static struct stn_log l;
    struct stn_past p;

    for (int cut = 1; cut < 90; cut++) {
        stn_log_start(&l, "K1ABC", &p);
        feed(&l, STN_L_APPS, adif, cut);
        CHECK_EQ(p.n, 3);
        CHECK_EQ(p.last.date, 20261215);        /* the newest, not the last in the file */
        CHECK_EQ(p.last.time, 183000);
        CHECK_STR(p.last.call, "K1ABC/P");
        CHECK_STR(p.last.band, "40m");
        CHECK_STR(p.last.mode, "FT4");
        CHECK_EQ(p.last.log, STN_L_APPS);
        /* the same contacts in another file: once */
        feed(&l, STN_L_EMG, adif, cut);
        CHECK_EQ(p.n, 3);
        feed(&l, STN_L_CONTEST, contest, cut);
        CHECK_EQ(p.n, 4);                       /* one of two taken out again */
        CHECK_EQ(p.last.date, 20261215);
    }
    stn_log_start(&l, "K1ABC", &p);
    feed(&l, STN_L_CONTEST, contest, 512);
    CHECK_EQ(p.n, 1);
    stn_log_start(&l, "W1ABC", &p);
    feed(&l, STN_L_CONTEST, contest, 512);
    CHECK_EQ(p.n, 1);
    CHECK_STR(p.last.band, "40m");
    CHECK_STR(p.last.mode, "CW");
    /* a band from the frequency alone, and garbage read without a fault */
    stn_log_start(&l, "K1ABC", &p);
    feed(&l, STN_L_APPS, "<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:4>1200<FREQ:3>7.1<MODE:3>SSB<EOR>", 3);
    CHECK_STR(p.last.band, "40m");
    CHECK_EQ(p.last.time, 120000);
    stn_log_start(&l, "K1ABC", &p);
    feed(&l, STN_L_APPS, "<<<<<CALL:999999999>K1ABC", 2);
    feed(&l, STN_L_APPS, "<CALL:x>K1ABC<CALL><:5><EOR><EOR>", 1);
    feed(&l, STN_L_CONTEST, "Q|||||||||*\nX|*\n||||\n\n\n", 1);
    CHECK_EQ(p.n, 0);
    CHECK_EQ(p.last.date, 0);
}

int main(void)
{
    test_calls();
    test_order();
    test_portable();
    test_places();
    test_logs();
    return check_done("test_stn_look");
}
