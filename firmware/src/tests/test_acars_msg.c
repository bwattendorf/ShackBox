/* acars_msg.c: the list of messages heard (the oldest dropped for room,
 * by count and by text), a message as the page's row and as the card's
 * record (CR LF, the BCS's answer, the position marked unconfirmed), and
 * when ACARS.TXT is full. Registrations N0.. and flights XX.. are made up
 * (no aircraft is N0..). */
#include "host.h"
#include "../apps/acars/acars_msg.c"

static struct acars_list l;

static struct acars_entry entry(const char *reg, const char *flight, const char *label, int bcs_ok)
{
    struct acars_entry e;

    memset(&e, 0, sizeof e);
    strcpy(e.reg, reg);
    strcpy(e.flight, flight);
    e.label[0] = label[0];
    e.label[1] = label[1];
    e.mode = '2';
    e.block_id = '3';
    e.bcs_ok = (uint8_t)bcs_ok;
    e.complete = 1;
    e.hz = 131550000;
    return e;
}

static void test_list(void)
{
    static char big[ACARS_TEXT + 100];
    struct acars_entry e = entry("N0SBX1", "XX1234", "H1", 1);
    int ids_ok = 1;

    acars_list_clear(&l);
    CHECK_EQ(acars_list_add(&l, &e, "M01AXX1234HELLO", 15), 0);
    CHECK_EQ(l.n, 1);
    CHECK_EQ(l.e[0].id, 1);
    CHECK_EQ(l.e[0].len, 15);
    CHECK(!memcmp(acars_list_text(&l, 0), "M01AXX1234HELLO", 15));
    CHECK_STR(l.e[0].reg, "N0SBX1");

    /* the count: the oldest goes, the ids go on */
    for (int i = 0; i < ACARS_LIST + 5; i++)
        acars_list_add(&l, &e, "ABC", 3);
    CHECK_EQ(l.n, ACARS_LIST);
    CHECK_EQ(l.e[ACARS_LIST - 1].id, ACARS_LIST + 6);
    CHECK_EQ(acars_list_find(&l, 1), -1);
    CHECK_EQ(acars_list_find(&l, ACARS_LIST + 6), ACARS_LIST - 1);
    for (int i = 1; i < l.n; i++)
        ids_ok &= l.e[i].id == l.e[i - 1].id + 1;
    CHECK(ids_ok);

    /* the text: a long one cut to ACARS_TEXT and marked; the arena never
     * passed, and what is kept still reads back */
    memset(big, 'Q', sizeof big);
    for (int i = 0; i < 20; i++)
        acars_list_add(&l, &e, big, (int)sizeof big);
    CHECK(l.used <= ACARS_ARENA);
    CHECK_EQ(l.e[l.n - 1].len, ACARS_TEXT);
    CHECK_EQ(l.e[l.n - 1].cut, 1);
    CHECK(l.n * ACARS_TEXT <= ACARS_ARENA);
    CHECK_EQ(acars_list_text(&l, l.n - 1)[ACARS_TEXT - 1], 'Q');
    {
        int sum = 0;

        for (int i = 0; i < l.n; i++)
            sum += l.e[i].len;
        CHECK_EQ(sum, l.used);
        CHECK_EQ(l.e[0].off, 0);
    }

    /* a position whose raw text is not kept with it: not shown */
    acars_list_clear(&l);
    e.has_pos = 1;
    e.pos_at = 10;
    e.lat_mdeg = 43312;
    acars_list_add(&l, &e, "M01AXX1234POSN433", 17);
    CHECK_EQ(l.e[0].has_pos, 0);
    acars_list_add(&l, &e, "M01AXX1234N43312W123174,350", 27);
    CHECK_EQ(l.e[1].has_pos, 1);
}

static void test_rows(void)
{
    struct acars_entry e = entry("N0SBX1", "XX1234", "H1", 1);
    char t[120];

    acars_flat(t, sizeof t, "  A\r\nB\x03  C ", 12);
    CHECK_STR(t, "A B C");
    acars_flat(t, 4, "ABCDEFG", 7);
    CHECK_STR(t, "ABC");

    e.len = 15;
    acars_row(t, sizeof t, &e, "M01AXX1234HELLO");
    CHECK_STR(t, "--:-- N0SBX1  XX1234 H1 M01AXX1234HELLO");
    e.date = (uint16_t)((2026 - 1980) << 9 | 12 << 5 | 17);
    e.time = (uint16_t)(15 << 11 | 4 << 5);
    e.bcs_ok = 0;
    acars_row(t, sizeof t, &e, "M01AXX1234HELLO");
    CHECK_STR(t, "15:04 N0SBX1  XX1234 H1 BCS! M01AXX1234HELLO");
    e.reg[0] = e.flight[0] = 0;
    acars_row(t, 12, &e, "M01AXX1234HELLO");
    CHECK_EQ((int)strlen(t), 11);       /* cut to the room */

    e.has_pos = 1;
    e.lat_mdeg = 43312;
    e.lon_mdeg = -123174;
    acars_pos_text(t, sizeof t, &e);
    CHECK_STR(t, "43.312N 123.174W");
    e.lat_mdeg = -5;
    e.lon_mdeg = 2050;
    acars_pos_text(t, sizeof t, &e);
    CHECK_STR(t, "0.005S 2.050E");
    e.has_pos = 0;
    acars_pos_text(t, sizeof t, &e);
    CHECK_STR(t, "");
}

/* @w in @s, or 0 (no C library here: lib.c) */
static const char *find(const char *s, const char *w)
{
    int n = (int)strlen(w);

    for (; *s; s++)
        if (!memcmp(s, w, n))
            return s;
    return 0;
}

static int has(const char *s, const char *what)
{
    return find(s, what) != 0;
}

static void test_file(void)
{
    static char out[ACARS_RECORD + 1], big[ACARS_TEXT];
    struct acars_entry e = entry("N0SBX1", "XX1234", "H1", 1);
    const char *text = "M01AXX1234POSN43312W123174,350\r\nSECOND\x01LINE";
    int n;

    acars_list_clear(&l);
    e.has_pos = 1;
    e.pos_at = 13;
    e.lat_mdeg = 43312;
    e.lon_mdeg = -123174;
    e.date = (uint16_t)((2026 - 1980) << 9 | 12 << 5 | 17);
    e.time = (uint16_t)(15 << 11 | 4 << 5 | 3);
    acars_list_add(&l, &e, text, (int)strlen(text));
    n = acars_file_text(out, sizeof out - 1, &l.e[0], acars_list_text(&l, 0));
    out[n] = 0;
    CHECK(has(out, "2026-12-17 15:04:06 UTC 131.550 MHz N0SBX1 XX1234 H1 block 3 mode 2 BCS ok\r\n"));
    CHECK(has(out, "\r\nM01AXX1234POSN43312W123174,350\r\nSECOND.LINE\r\n"));
    CHECK(has(out, "Position (UNCONFIRMED scaling): 43.312N 123.174W, sent as N43312W123174\r\n"));
    CHECK(!memcmp(out + n - 4, "\r\n\r\n", 4));     /* a record ends with an empty line */
    for (int i = 0; i < n; i++)
        CHECK(out[i] == '\r' ? out[i + 1] == '\n' : out[i] == '\n' ? out[i - 1] == '\r' : out[i] >= 0x20);

    /* failed, with no clock, no flight: said so */
    e = entry("N0SBX2", "", "_d", 0);
    e.complete = 0;
    e.len = 0;
    n = acars_file_text(out, sizeof out - 1, &e, "");
    out[n] = 0;
    CHECK(has(out, "(no GPS time) 131.550 MHz N0SBX2 - _d block 3 mode 2 BCS FAILED, incomplete\r\n"));
    CHECK(!has(out, "Position"));

    /* the longest text, all line ends: still fits ACARS_RECORD, cut marked */
    memset(big, '\n', sizeof big);
    e = entry("N0SBX3", "XX0001", "H1", 1);
    e.len = ACARS_TEXT;
    e.cut = 1;
    n = acars_file_text(out, sizeof out - 1, &e, big);
    CHECK(n > ACARS_RECORD - 2 * HEAD);     /* the text cut to the room, the tail kept */
    CHECK(n <= ACARS_RECORD);
    out[n] = 0;
    CHECK(has(out, " [cut]\r\n"));
    CHECK_EQ(acars_file_text(out, 100, &e, big), 0);    /* no room for the head: nothing */
}

static void test_rotate(void)
{
    CHECK(!acars_rotate_due(0, ACARS_FILE_MAX + 5));   /* an empty file takes any record */
    CHECK(!acars_rotate_due(ACARS_FILE_MAX - 100, 100));
    CHECK(acars_rotate_due(ACARS_FILE_MAX - 100, 101));
    CHECK(acars_rotate_due(ACARS_FILE_MAX, 1));
}

static void test_channels(void)
{
    /* the page's six, on the airband's ACARS channels and in it */
    static const uint32_t want[ACARS_CHANS] = { 131550000, 131725000, 130025000, 129125000, 130450000, 131125000 };

    for (int i = 0; i < ACARS_CHANS; i++) {
        CHECK_EQ(acars_chan_hz[i], want[i]);
        CHECK(acars_chan_hz[i] >= 118000000 && acars_chan_hz[i] < 137000000);
    }
}

/* The reader's rows: a page (BODY_LINES - 1 rows on, in acars_ui.c)
 * starts where a row of the text does, never on a blank row the text has
 * not got. The decoder's lines end CR LF; one of exactly ACARS_ROW
 * characters, its CR made a space, was taken as a full row and its line
 * end as another, empty: a page starting there showed a blank first line. */
static void test_reader(void)
{
    static char s[ACARS_TEXT + 1];
    const char *b;
    int at = 0, k;

    for (int i = 0; i < 12; i++) {      /* 12 lines of ACARS_ROW characters, CR LF */
        for (k = 0; k < ACARS_ROW; k++)
            s[at++] = (char)('A' + i);
        s[at++] = '\r';
        s[at++] = '\n';
    }
    s[at] = 0;
    acars_reader_text(s);
    for (int row = 0; row < 12; row++) {
        b = acars_reader_row(s, row);
        CHECK(b && *b == 'A' + row);
    }
    for (int row = 0; row < 12; row += 5) {     /* as the page goes through it */
        b = acars_reader_row(s, row);
        CHECK(b && *b != '\n' && *b != ' ');
    }
    CHECK(acars_reader_row(s, 12) == 0);
    CHECK(acars_reader_row(s, 99) == 0);

    /* a long line: a row every ACARS_ROW characters */
    memset(s, 'x', 130);
    s[130] = 0;
    acars_reader_text(s);
    CHECK(acars_reader_row(s, 0) == s);
    CHECK(acars_reader_row(s, 1) == s + ACARS_ROW);
    CHECK(acars_reader_row(s, 2) == s + 2 * ACARS_ROW);
    CHECK(acars_reader_row(s, 3) == 0);

    /* a blank line is a row; a CR alone a space, control characters dots */
    strcpy(s, "AB\r\n\r\nC\rD\x01\x7F\n");
    acars_reader_text(s);
    CHECK_STR(acars_reader_row(s, 0), "AB\n\nC D..\n");
    CHECK_STR(acars_reader_row(s, 1), "\nC D..\n");
    CHECK_STR(acars_reader_row(s, 2), "C D..\n");
    CHECK(acars_reader_row(s, 3) == 0);
    s[0] = 0;
    CHECK(acars_reader_row(s, 0) == s);
    CHECK(acars_reader_row(s, 1) == 0);
}

int main(void)
{
    test_list();
    test_rows();
    test_file();
    test_rotate();
    test_channels();
    test_reader();
    return check_done("acars_msg");
}
