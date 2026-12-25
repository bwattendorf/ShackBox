/* pocsag_msg.c: the list of pages heard (the oldest dropped for room, by
 * count and by text), the address filter and what may be typed for it, a
 * page as the page's row and as the card's record (CR LF, the codewords
 * put right or not), the reader's text, and when POCSAG.TXT is full.
 * Addresses are made up (no network gave them out); calls N0CALL, K1ABC. */
#include "host.h"
#include "../apps/pocsag/pocsag_msg.c"

static struct pocsag_list l;

static struct pocsag_entry entry(uint32_t ric, int function, int kind, int baud)
{
    struct pocsag_entry e;

    memset(&e, 0, sizeof e);
    e.ric = ric;
    e.function = (uint8_t)function;
    e.kind = (uint8_t)kind;
    e.baud = (uint16_t)baud;
    e.hz = POCSAG_DAPNET_HZ;
    return e;
}

static void test_list(void)
{
    static char big[POCSAG_TEXT + 100];
    struct pocsag_entry e = entry(1234565, 3, POCSAG_ALPHA, 1200);
    int ids_ok = 1, offs_ok = 1;

    pocsag_list_clear(&l);
    CHECK_EQ(pocsag_list_add(&l, &e, "N0CALL TEST", 11), 0);
    CHECK_EQ(l.n, 1);
    CHECK_EQ(l.e[0].id, 1);
    CHECK_EQ(l.e[0].len, 11);
    CHECK(!memcmp(pocsag_list_text(&l, 0), "N0CALL TEST", 11));
    CHECK_EQ(l.e[0].ric, 1234565);
    CHECK_EQ(l.e[0].cut, 0);

    /* a text longer than POCSAG_TEXT: cut, marked */
    memset(big, 'A', sizeof big);
    CHECK_EQ(pocsag_list_add(&l, &e, big, (int)sizeof big), 1);
    CHECK_EQ(l.e[1].len, POCSAG_TEXT);
    CHECK_EQ(l.e[1].cut, 1);
    /* a negative length: an empty text (a tone-only page) */
    CHECK_EQ(pocsag_list_add(&l, &e, "", -5), 2);
    CHECK_EQ(l.e[2].len, 0);

    /* by count: never more than POCSAG_LIST, the oldest dropped first */
    pocsag_list_clear(&l);
    for (int i = 0; i < POCSAG_LIST + 7; i++) {
        char t[8] = "PAGE00";

        t[4] = (char)('0' + i / 10);
        t[5] = (char)('0' + i % 10);
        e.ric = (uint32_t)(100 + i);
        pocsag_list_add(&l, &e, t, 6);
    }
    CHECK_EQ(l.n, POCSAG_LIST);
    CHECK_EQ(l.e[0].ric, 107);         /* the seven oldest gone */
    CHECK_EQ(l.e[POCSAG_LIST - 1].ric, 100 + POCSAG_LIST + 6);
    for (int i = 0; i < l.n; i++) {
        ids_ok &= l.e[i].id == l.e[0].id + (uint32_t)i;
        offs_ok &= !memcmp(pocsag_list_text(&l, i), "PAGE", 4)
                   && pocsag_list_text(&l, i)[4] == (char)('0' + (7 + i) / 10)
                   && pocsag_list_text(&l, i)[5] == (char)('0' + (7 + i) % 10);
    }
    CHECK(ids_ok);
    CHECK(offs_ok);
    CHECK_EQ(l.used, POCSAG_LIST * 6);

    /* by text: the arena never overflows; what is left is intact */
    pocsag_list_clear(&l);
    for (int i = 0; i < 3 * POCSAG_ARENA / POCSAG_TEXT; i++) {
        memset(big, 'a' + i % 26, POCSAG_TEXT);
        pocsag_list_add(&l, &e, big, POCSAG_TEXT);
        CHECK(l.used <= POCSAG_ARENA);
    }
    CHECK_EQ(l.n, POCSAG_ARENA / POCSAG_TEXT);
    for (int i = 0; i < l.n; i++) {
        const char *t = pocsag_list_text(&l, i);
        int same = 1;

        for (int j = 1; j < l.e[i].len; j++)
            same &= t[j] == t[0];
        CHECK(same);
        if (i)
            CHECK_EQ(t[0], (char)('a' + ((pocsag_list_text(&l, i - 1)[0] - 'a' + 1) % 26)));
    }
}

static void test_filter(void)
{
    CHECK(pocsag_ric_ok(0, 1234565));  /* no filter: every page */
    CHECK(pocsag_ric_ok(0, 8));
    CHECK(pocsag_ric_ok(1234565, 1234565));
    CHECK(!pocsag_ric_ok(1234565, 1234566));
    CHECK(!pocsag_ric_ok(8, 1234565));

    CHECK_EQ(pocsag_ric_parse(""), 0); /* empty: every page */
    CHECK_EQ(pocsag_ric_parse("8"), 8);
    CHECK_EQ(pocsag_ric_parse("1234565"), 1234565);
    CHECK_EQ(pocsag_ric_parse("2097151"), (int32_t)POCSAG_RIC_MAX);
    CHECK_EQ(pocsag_ric_parse("0000208"), 208);
    CHECK_EQ(pocsag_ric_parse("2097152"), -1);     /* past 21 bits */
    CHECK_EQ(pocsag_ric_parse("9999999"), -1);
    CHECK_EQ(pocsag_ric_parse("12345678"), -1);    /* eight digits */
    CHECK_EQ(pocsag_ric_parse("0"), -1);           /* not an address */
    CHECK_EQ(pocsag_ric_parse("12a4"), -1);
    CHECK_EQ(pocsag_ric_parse("-5"), -1);
}

static void test_rows(void)
{
    struct pocsag_entry e = entry(1234565, 3, POCSAG_ALPHA, 1200);
    char t[120];

    pocsag_flat(t, sizeof t, "  A\r\nB\x01\x02  C \n", 13);
    CHECK_STR(t, "A B C");
    pocsag_flat(t, 4, "ABCDEFG", 7);
    CHECK_STR(t, "ABC");

    /* no clock */
    e.len = 11;
    pocsag_row(t, sizeof t, &e, "N0CALL TEST");
    CHECK_STR(t, "--:--:-- 1234565 3 1200 N0CALL TEST");
    /* with the GPS's time; a short address padded */
    e.date = 0x5D91;
    e.hh = 15;
    e.mm = 4;
    e.ss = 9;
    e.ric = 208;
    e.function = 0;
    e.kind = POCSAG_NUMERIC;
    e.baud = 512;
    e.len = 8;
    pocsag_row(t, sizeof t, &e, "555 0100");
    CHECK_STR(t, "15:04:09     208 0  512 555 0100");
    /* codewords not put right: marked */
    e.bad = 2;
    pocsag_row(t, sizeof t, &e, "555 0100");
    CHECK_STR(t, "15:04:09     208 0  512 ERR! 555 0100");
    /* a tone-only page */
    e.bad = 0;
    e.kind = POCSAG_TONE;
    e.len = 0;
    pocsag_row(t, sizeof t, &e, "");
    CHECK_STR(t, "15:04:09     208 0  512 TONE");
    /* a small buffer: cut, NUL-ended */
    pocsag_row(t, 12, &e, "");
    CHECK_EQ(strlen(t), 11);

    CHECK_STR(pocsag_kind_name(POCSAG_TONE), "TONE");
    CHECK_STR(pocsag_kind_name(POCSAG_NUMERIC), "NUM");
    CHECK_STR(pocsag_kind_name(POCSAG_ALPHA), "ALPHA");
}

static void test_reader(void)
{
    char s[64] = "LINE 1\r\nLINE 2\rLINE 3\nX\x7F\x02Y";

    pocsag_reader_text(s);
    CHECK_STR(s, "LINE 1\nLINE 2\nLINE 3\nX..Y");
}

static void test_file(void)
{
    static char out[POCSAG_RECORD + 64], big[POCSAG_TEXT];
    struct pocsag_entry e = entry(1234565, 3, POCSAG_ALPHA, 1200);
    int n;

    e.len = 22;
    n = pocsag_file_text(out, sizeof out, &e, "K1ABC DE N0CALL\nLINE 2");
    out[n] = 0;
    CHECK_STR(out, "(no GPS time) 439.987500 MHz RIC 1234565 function 3 ALPHA 1200 bit/s\r\n"
                   "K1ABC DE N0CALL\r\nLINE 2\r\n\r\n");

    e.date = 0x5D91;                    /* 2026-12-17 */
    e.hh = 15;
    e.mm = 4;
    e.ss = 9;
    e.fixed = 3;
    e.len = 4;
    n = pocsag_file_text(out, sizeof out, &e, "TEST");
    out[n] = 0;
    CHECK_STR(out, "2026-12-17 15:04:09 UTC 439.987500 MHz RIC 1234565 function 3 ALPHA 1200 bit/s, 3 bits put right\r\n"
                   "TEST\r\n\r\n");
    e.bad = 1;
    e.kind = POCSAG_NUMERIC;
    e.function = 0;
    e.baud = 512;
    e.hz = 152007500;
    e.len = 8;
    n = pocsag_file_text(out, sizeof out, &e, "555\x01" "0100");
    out[n] = 0;
    CHECK_STR(out, "2026-12-17 15:04:09 UTC 152.007500 MHz RIC 1234565 function 0 NUM 512 bit/s, 1 codewords NOT put right\r\n"
                   "555.0100\r\n\r\n");

    /* the longest text, cut and marked: fits POCSAG_RECORD, ends with the empty line */
    memset(big, 'Z', sizeof big);
    e.len = POCSAG_TEXT;
    e.cut = 1;
    e.bad = 255;
    n = pocsag_file_text(out, POCSAG_RECORD, &e, big);
    CHECK(n > POCSAG_TEXT && n <= POCSAG_RECORD);
    CHECK(!memcmp(out + n - 10, " [cut]\r\n\r\n", 10));
    /* a buffer too small for a head: nothing */
    CHECK_EQ(pocsag_file_text(out, 40, &e, big), 0);
}

static void test_rotate(void)
{
    CHECK(!pocsag_rotate_due(0, POCSAG_FILE_MAX + 5));    /* an empty file never */
    CHECK(!pocsag_rotate_due(100, 200));
    CHECK(!pocsag_rotate_due(POCSAG_FILE_MAX - 200, 200));
    CHECK(pocsag_rotate_due(POCSAG_FILE_MAX - 200, 201));
    CHECK(pocsag_rotate_due(POCSAG_FILE_MAX, 1));
}

static void test_choices(void)
{
    int seen[4] = { 0 };

    CHECK_EQ(pocsag_bauds[0], 0);       /* all three first */
    for (int i = 0; i < POCSAG_BAUDS; i++)
        for (int k = 0; k < 4; k++)
            seen[k] += pocsag_bauds[i] == (uint16_t[]){ 0, 512, 1200, 2400 }[k];
    CHECK(seen[0] == 1 && seen[1] == 1 && seen[2] == 1 && seen[3] == 1);
    /* DAPNET's channel: in the 70 cm band, on a 12.5 kHz raster */
    CHECK(POCSAG_DAPNET_HZ > 430000000u && POCSAG_DAPNET_HZ < 440000000u);
    CHECK_EQ(POCSAG_DAPNET_HZ % 12500u, 0);
}

int main(void)
{
    test_list();
    test_filter();
    test_rows();
    test_reader();
    test_file();
    test_rotate();
    test_choices();
    return check_done("pocsag_msg");
}
