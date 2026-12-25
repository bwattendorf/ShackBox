/* navtex_msg.c: the list and its arena, the filter (A, B, D, L and 00
 * never hidden), the file's name and text */
#include "host.h"
#include "../apps/navtex/navtex_msg.c"

static struct navtex_list l;

static char body[NAVTEX_TEXT + 100];

static void fill(char c, int n)
{
    for (int i = 0; i < n; i++)
        body[i] = c;
}

/* added and read back; the oldest dropped when the list or the arena is full */
static void test_list(void)
{
    int i;

    navtex_list_clear(&l);
    i = navtex_list_add(&l, 'O', 'A', 1, 1, 0, "HELLO\nWORLD", 11, 518000, 0, 0);
    CHECK_EQ(i, 0);
    CHECK_EQ(l.n, 1);
    CHECK_EQ(l.e[0].len, 11);
    CHECK(!memcmp(navtex_list_text(&l, 0), "HELLO\nWORLD", 11));
    CHECK_EQ(navtex_list_find(&l, l.e[0].id), 0);
    CHECK_EQ(navtex_list_find(&l, 999), -1);

    /* NAVTEX_LIST + 5 short ones: the first 6 gone, the rest in order */
    for (int k = 0; k < NAVTEX_LIST + 5; k++) {
        char t[8];

        format(t, sizeof t, "M%02d", k);
        navtex_list_add(&l, 'O', 'E', k % 100, 1, 0, t, 3, 518000, 0, 0);
    }
    CHECK_EQ(l.n, NAVTEX_LIST);
    CHECK_EQ(l.e[0].serial, 5);
    CHECK(!memcmp(navtex_list_text(&l, 0), "M05", 3));
    CHECK(!memcmp(navtex_list_text(&l, NAVTEX_LIST - 1), "M36", 3));
    CHECK_EQ(l.used, NAVTEX_LIST * 3);

    /* big ones: the arena never overflows, the texts stay whole */
    navtex_list_clear(&l);
    for (int k = 0; k < 10; k++) {
        fill((char)('a' + k), 3000);
        navtex_list_add(&l, 'O', 'A', k, 1, 0, body, 3000, 518000, 0, 0);
        CHECK(l.used <= NAVTEX_ARENA);
        for (int j = 0; j < l.n; j++) {
            const char *t = navtex_list_text(&l, j);
            char want = (char)('a' + l.e[j].serial);

            CHECK(t[0] == want && t[2999] == want);
        }
    }
    CHECK_EQ(l.n, NAVTEX_ARENA / 3000);
    CHECK_EQ(l.e[l.n - 1].serial, 9);

    /* too long: cut to NAVTEX_TEXT and said so */
    fill('x', NAVTEX_TEXT + 50);
    i = navtex_list_add(&l, 'O', 'A', 1, 1, 0, body, NAVTEX_TEXT + 50, 518000, 0, 0);
    CHECK_EQ(l.e[i].len, NAVTEX_TEXT);
    CHECK_EQ(l.e[i].cut, 1);
    CHECK(l.used <= NAVTEX_ARENA);
}

#define BIT(c) (1u << ((c) - 'A'))

/* M.540-2 § 2.1.2 and the IMO NAVTEX Manual: A, B, D, L, and 00, always */
static void test_filter(void)
{
    int out[NAVTEX_LIST];

    CHECK(navtex_mandatory('A') && navtex_mandatory('B') && navtex_mandatory('D') && navtex_mandatory('L'));
    CHECK(!navtex_mandatory('E') && !navtex_mandatory('Z'));
    CHECK(navtex_shows('O', 'E', 12, NAVTEX_ALL, NAVTEX_ALL));
    CHECK(!navtex_shows('O', 'E', 12, NAVTEX_ALL, NAVTEX_ALL & ~BIT('E')));
    CHECK(!navtex_shows('O', 'E', 12, NAVTEX_ALL & ~BIT('O'), NAVTEX_ALL));
    CHECK(navtex_shows('O', 'E', 0, 0, 0));                 /* 00 */
    CHECK(navtex_shows('O', 'A', 12, 0, 0));
    CHECK(navtex_shows('O', 'B', 12, 0, 0));
    CHECK(navtex_shows('O', 'D', 12, 0, 0));
    CHECK(navtex_shows('O', 'L', 12, 0, 0));
    CHECK(!navtex_shows('O', 'C', 12, 0, 0));
    CHECK(!navtex_shows('?', 'E', 12, NAVTEX_ALL, NAVTEX_ALL));
    CHECK_EQ(navtex_hidden_kinds(NAVTEX_ALL), 0);
    CHECK_EQ(navtex_hidden_kinds(0), 22);                   /* 26 less the four */
    CHECK_EQ(navtex_hidden_kinds(NAVTEX_ALL & ~BIT('A')), 0);
    CHECK_EQ(navtex_hidden_kinds(NAVTEX_ALL & ~BIT('E') & ~BIT('F')), 2);
    CHECK_EQ(navtex_hidden_stations(NAVTEX_ALL & ~BIT('O')), 1);

    navtex_list_clear(&l);
    navtex_list_add(&l, 'O', 'E', 1, 1, 0, "a", 1, 0, 0, 0);
    navtex_list_add(&l, 'S', 'E', 2, 1, 0, "b", 1, 0, 0, 0);
    navtex_list_add(&l, 'S', 'A', 3, 1, 0, "c", 1, 0, 0, 0);
    navtex_list_add(&l, 'S', 'E', 0, 1, 0, "d", 1, 0, 0, 0);
    CHECK_EQ(navtex_list_shown(&l, NAVTEX_ALL, NAVTEX_ALL, out), 4);
    CHECK_EQ(out[0], 3);                                    /* newest first */
    CHECK_EQ(out[3], 0);
    CHECK_EQ(navtex_list_shown(&l, BIT('O'), NAVTEX_ALL, out), 3);  /* S's E 02 hidden */
    CHECK_EQ(out[0], 3);
    CHECK_EQ(out[1], 2);
    CHECK_EQ(out[2], 0);
    CHECK_EQ(navtex_list_shown(&l, 0, 0, out), 2);          /* the A and the 00 */
}

static void test_file(void)
{
    char name[13], out[NAVTEX_TEXT * 2];
    struct navtex_entry e;
    int n;

    CHECK_EQ(navtex_file_name(name, 'O', 'A', 1, 0), 0);
    CHECK_STR(name, "OA01.TXT");
    CHECK_EQ(navtex_file_name(name, 'O', 'A', 1, 1), 0);
    CHECK_STR(name, "OA01A.TXT");
    CHECK_EQ(navtex_file_name(name, 'K', 'E', 99, 26), 0);
    CHECK_STR(name, "KE99Z.TXT");
    CHECK_EQ(navtex_file_name(name, 'O', 'A', 1, 27), -1);
    CHECK_STR(name, "");

    memset(&e, 0, sizeof e);
    e.station = 'O';
    e.subject = 'A';
    e.serial = 7;
    e.complete = 1;
    e.errors = 2;
    e.len = 9;
    e.hz = 518000;
    e.date = (uint16_t)((2026 - 1980) << 9 | 12 << 5 | 16);
    e.time = (uint16_t)(13 << 11 | 5 << 5);
    n = navtex_file_text(out, sizeof out, &e, "AB*\nC*DEF");
    out[n] = 0;
    CHECK_STR(out, "ZCZC OA07\r\nAB*\r\nC*DEF\r\nNNNN\r\n"
                   "Received 2026-12-16 13:05 UTC on 518.0 kHz; 2 characters lost\r\n");
    e.date = 0;
    e.complete = 0;
    e.hz = 4209500;
    n = navtex_file_text(out, sizeof out, &e, "AB*\nC*DEF");
    out[n] = 0;
    CHECK_STR(out, "ZCZC OA07\r\nAB*\r\nC*DEF\r\nNNNN\r\n"
                   "Received (no GPS time) on 4209.5 kHz; 2 characters lost; cut short\r\n");

    /* a text bigger than the room: cut, the tail still whole */
    fill('Q', 1000);
    e.len = 1000;
    n = navtex_file_text(out, 400, &e, body);
    CHECK(n <= 400);
    out[n] = 0;
    CHECK(!memcmp(out, "ZCZC OA07\r\nQQQ", 14));
    {
        int nnnn = 0;

        for (int i = 0; i + 8 <= n; i++)
            nnnn |= !memcmp(out + i, "\r\nNNNN\r\n", 8);
        CHECK(nnnn);
    }
    CHECK(!memcmp(out + n - 2, "\r\n", 2));
    CHECK_EQ(navtex_file_text(out, 20, &e, body), 0);      /* no room at all: nothing */

    CHECK_STR(navtex_kind_name('A'), "Navigational warning");
    CHECK_STR(navtex_kind_name('D'), "Search and rescue, piracy");
    CHECK_STR(navtex_kind_name('Q'), "Not in use");
    CHECK_STR(navtex_kind_name('?'), "");
}

int main(void)
{
    test_list();
    test_filter();
    test_file();
    return check_done("navtex_msg");
}
