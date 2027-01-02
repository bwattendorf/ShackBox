/* IDS.BIN made on the radio from the list of DMR IDs (app/ids_make.c,
 * app/ids_csv.c) and read by the radio's own reader (app/ids.c), on a FAT
 * card image in RAM. Every person in it is made up here, by number: a list
 * of 300,000 in order and one shuffled, read back all through; the
 * same with the library's reader (shackbox_ids.h) and with the PC's tool
 * (tools/ids_make.py); columns in another order, missing or strange, quotes,
 * UTF-8, IDs that come twice, a list cut short, more places, states and
 * countries than there is room for; no card, a full card, a card that fails,
 * the list changed while it is read; and the power gone after each write:
 * one whole IDS.BIN every time. */
#include <stdio.h>
#include <stdlib.h>
#include "host/rtos.h"
#include "host.h"
#include "errors.h"
#include "fat.h"
#include "ids.h"
#include "ids_csv.h"
#include "ids_make.h"
#include "lib.h"
#include "sd_paths.h"
#include "../app/ids_make.c"
#ifdef HAVE_SBX
#include "shackbox_ids.h"
#endif

uint32_t ic705_dir;
int card_open(void) { return E_NOCARD; }

#define CARD  (176u << 20)
#define SMALL (12u << 20)
static uint8_t image[CARD], kept[SMALL];
static uint8_t *csv;                    /* the list as written to the card */
static uint32_t csv_n;
static uint32_t config;                 /* \SHACKBOX\CONFIG */
#define DATE 0x5E21                     /* 2027-01-01 */

/* ---- made-up people */

static uint32_t mix(uint32_t x)
{
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    return x ^ x >> 16;
}

/* a word of 2 to 4 made-up syllables, number @n of its kind */
static void made_word(char *out, int size, uint32_t n)
{
    static const char *const syl[] = { "ba", "den", "lo", "mir", "ta", "vel", "ko", "ran", "si", "tun", "wex", "po",
                                       "li", "gar", "nu", "fes", "jo", "hal", "qui", "zan", "dor", "pel", "ri", "osk" };
    int k = 0, parts = 2 + (int)(n % 3);

    n = mix(n + 77);
    for (int i = 0; i < parts; i++, n /= 24)
        k += format(out + k, size - k, "%s", syl[n % 24]);
    out[0] = (char)(out[0] - 32);
}

static const char *const states[] = { "Alabama", "Ohio", "Texas", "Ontario", "Bayern", "Kanagawa", "Noord-Holland", "",
                                      "New York", "Queensland", "Nordrhein-Westfalen", "Castilla-La Mancha" };
static const char *const places[] = { "United States", "Canada", "Germany", "Japan", "Netherlands", "Spain", "Australia",
                                      "Korea Republic of", "Brazil", "Bosnia and Hercegovina" };

/* person @i, in the order of the IDs; people near each other live near */
static void person(uint32_t i, struct ids_rec *r)
{
    uint32_t a = mix(i), area = i / 400;

    memset(r, 0, sizeof *r);
    r->id = 1023000 + i * 27 + a % 20;
    if (a % 10)
        r->id = 1023000 + i * 27;
    format(r->call, sizeof r->call, "N%u%c%c%c", (unsigned)(a % 10), 'A' + (int)(a / 10 % 26), 'A' + (int)(a / 260 % 26),
           'A' + (int)(a / 6760 % 26));
    made_word(r->name, sizeof r->name, a % 7 ? mix(a) % 400 : mix(a) % 30000);      /* most names are common ones */
    if (a % 97 == 0)
        format(r->name, sizeof r->name, "J\xC3\xBCrgen \"Jo\", %u", (unsigned)(a % 50));
    if (a % 211 == 0)
        r->name[0] = 0;
    made_word(r->city, sizeof r->city, area * 100 + (a >> 8) % (a >> 20 & 1 ? 12 : 90));
    format(r->state, sizeof r->state, "%s", states[area % 12]);
    format(r->country, sizeof r->country, "%s", places[a % 150 == 0 ? a % 10 : r->id / 10000 % 10]);
}

static uint32_t put_rec(uint8_t *to, const struct ids_rec *r)
{
    char q[120];
    int k = 0;

    for (const char *s = r->name; *s; s++) {
        if (*s == '"')
            q[k++] = '"';
        q[k++] = *s;
    }
    q[k] = 0;
    return (uint32_t)format((char *)to, 400, strchr(r->name, ',') ? "%u,%s,\"%s\",Madeup,%s,%s,%s\r\n" : "%u,%s,%s,Madeup,%s,%s,%s\r\n",
                            (unsigned)r->id, r->call, q, r->city, r->state, r->country);
}

static const char HEADER[] = "RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY\r\n";

/* @n people into csv[]; @step: in order (1), else every @step'th, round and
 * round (@n and @step have no common part) */
static void make_list(uint32_t n, uint32_t step)
{
    struct ids_rec r;

    csv = realloc(csv, 200 + (size_t)n * 130);
    strcpy((char *)csv, HEADER);
    csv_n = sizeof HEADER - 1;
    for (uint32_t i = 0; i < n; i++) {
        person((uint32_t)((uint64_t)i * step % n), &r);
        csv_n += put_rec(csv + csv_n, &r);
    }
}

/* ---- the card */

static void make_card(uint32_t size, const char *args)
{
    char cmd[200];
    FILE *fp;

    format(cmd, sizeof cmd, "rm -f ids_make.img; mkfs.vfat -C %s ids_make.img %u >/dev/null", args, (unsigned)(size >> 10));
    if (system(cmd) || !(fp = fopen("ids_make.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, size, fp), size);
    fclose(fp);
    remove("ids_make.img");
    host_card(image, size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", DATE, 0, &ic705_dir), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_CONFIG, &config), 0);
}

static void put_list(const void *t, uint32_t n, uint16_t time)
{
    static uint8_t none[4] __attribute__((aligned(4)));
    uint8_t *a = malloc(n + 4);

    memcpy(a, t, n);
    CHECK_EQ(fat_done(fat_write(config, "USER.CSV", n ? a : none, n, DATE, time)), 0);
    free(a);
}

static int there(uint32_t dir, const char *name)
{
    uint32_t c, s;

    return !fat_find_in(dir, name, 0, &c, &s);
}

static uint32_t free_clusters(void)
{
    uint32_t at = 2, n = 0, all, bytes;

    fat_size(&all, &bytes);
    while (at <= all + 1)
        CHECK_EQ(fat_count_free(&at, 65536, &n), 0);
    return n;
}

/* ---- the job */

static struct ids_make_status s;
static uint32_t longest;                /* the longest turn, in reads of the clock */
static size_t heap_peak;

static int make(void)
{
    int pct = 0, back = 0;

    ids_make_start();
    longest = 0;
    heap_peak = 0;
    for (long i = 0; i < 20000000; i++) {
        uint32_t t = host_ticks;

        ids_make_poll();
        if (host_ticks - t > longest)
            longest = host_ticks - t;
        if (host_heap_used > heap_peak)
            heap_peak = host_heap_used;
        ids_make_get(&s);
        back += s.pct < pct;
        pct = s.pct;
        if (s.state != IDM_BUSY)
            break;
    }
    CHECK_EQ(back, 0);
    CHECK_EQ(there(config, "IDSNEW.TMP") + there(config, "IDSOLD.TMP") + there(config, "IDSORTA.TMP") + there(config, "IDSORTB.TMP"), 0);
    return s.state;
}

static int look(uint32_t id, struct ids_info *in)
{
    ids_want(id);
    ids_poll();
    return ids_get(id, in);
}

static int same(const struct ids_info *a, const struct ids_rec *r)
{
    return !strcmp(a->callsign, r->call) && !strcmp(a->name, r->name) && !strcmp(a->city, r->city) &&
           !strcmp(a->state, r->state) && !strcmp(a->country, r->country);
}

/* people 0 to @n - 1, each @step'th, and the ID after each: how many are not right */
static int wrong(uint32_t n, uint32_t step)
{
    struct ids_info in;
    struct ids_rec r, next;
    int bad = 0;

    for (uint32_t i = 0; i < n; i += step) {
        person(i, &r);
        person(i + 1, &next);
        if (look(r.id, &in) != 1 || !same(&in, &r)) {
            if (bad++ < 3)
                printf("%u: %s|%s|%s|%s|%s, not %s|%s|%s|%s|%s\n", (unsigned)r.id, in.callsign, in.name, in.city, in.state,
                       in.country, r.call, r.name, r.city, r.state, r.country);
        }
        if (next.id != r.id + 1 && look(r.id + 1, &in) != 0)
            bad++;
    }
    return bad;
}

#ifdef HAVE_SBX
/* the library's reader on the same file */
static uint32_t lib_size(void *ctx) { return ((struct fat_reader *)ctx)->size; }
static uint32_t lib_read(void *ctx, uint32_t at, uint8_t *to, uint32_t n)
{
    struct fat_reader *r = ctx;
    uint8_t b[1024] __attribute__((aligned(4)));
    uint32_t from = at & ~511u;

    if (at >= r->size)
        return 0;
    if (n > r->size - at)
        n = r->size - at;
    if (n > 512)
        n = 512;
    if (fat_read_at(r, from, b, at - from + n))
        return 0;
    memcpy(to, b + (at - from), n);
    return n;
}

static void library(uint32_t n)
{
    static struct sbx_ids_page page;
    struct fat_reader f;
    struct sbx_ids_src src = { lib_size, lib_read, &f };
    uint32_t c, size;
    struct ids_rec r;
    int bad = 0;

    CHECK_EQ(fat_find_in(config, "IDS.BIN", 0, &c, &size), 0);
    fat_reader_open(&f, c, size);
    CHECK_EQ(sbx_ids_open(&src), 0);
    for (uint32_t i = 0; i < n; i += n / 200 + 1) {
        char t[12];

        person(i, &r);
        format(t, sizeof t, "%u", (unsigned)r.id);
        if (sbx_ids_search(&src, SBX_IDS_BY_ID, t, (uint32_t)strlen(t), 0, &page) != 1 || page.items[0].id != r.id ||
            strcmp(page.items[0].callsign, r.call) || strcmp(page.items[0].name, r.name) ||
            strcmp(page.items[0].city, r.city) || strcmp(page.items[0].state, r.state) ||
            strcmp(page.items[0].country, r.country))
            bad++;
    }
    CHECK_EQ(bad, 0);
}
#else
static void library(uint32_t n) { (void)n; }
#endif

static uint32_t file_size(void)
{
    uint32_t c, size;

    return fat_find_in(config, "IDS.BIN", 0, &c, &size) ? 0 : size;
}

static void test_big(void)
{
    uint32_t records, stamp, before;

    make_card(CARD, "-F 16 -s 64");
    make_list(300000, 1);
    put_list(csv, csv_n, 0x6000);
    before = free_clusters();
    CHECK_EQ(make(), IDM_DONE);
    CHECK_EQ(s.records, 300000);
    CHECK_EQ(s.skipped + s.unplaced, 0);
    CHECK_EQ(s.sorted, 0);
    CHECK_EQ(s.pct, 100);
    printf("300,000 records: list %u bytes, IDS.BIN %u bytes, heap at most %u\n", (unsigned)csv_n, (unsigned)file_size(),
           (unsigned)heap_peak);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(before - free_clusters(), (file_size() + 32767) / 32768);  /* nothing else left on the card */
    CHECK(longest < 60 * 6000);                         /* (the clock stands still while the card writes) */
    CHECK_EQ(ids_stored(&records, &stamp), 1);          /* the pages: how many, and the list's date */
    CHECK_EQ(records, 300000);
    CHECK_EQ(stamp, (uint32_t)DATE << 16 | 0x6000);
    CHECK_EQ(wrong(300000, 11), 0);                     /* (every 11th: some in each block) */
    library(300000);
    /* the same list shuffled: sorted on the card, every record the same */
    make_list(300000, 104729);
    put_list(csv, csv_n, 0x6001);
    CHECK_EQ(make(), IDM_DONE);
    CHECK_EQ(s.sorted, 1);
    CHECK_EQ(s.records, 300000);
    CHECK_EQ(s.skipped + s.unplaced, 0);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(before - free_clusters(), (file_size() + 32767) / 32768);
    CHECK_EQ(wrong(300000, 37), 0);
}

static int make_text(const char *t)
{
    put_list(t, (uint32_t)strlen(t), 0);
    return make();
}

static void test_columns(void)
{
    struct ids_info in;
    static char t[40000];
    int n;

    make_card(SMALL, "-F 16");
    /* another order, other names of columns, ';', a mark at the start, no end at the last line */
    CHECK_EQ(make_text("\xEF\xBB\xBF\"Country\";City;Call Sign;Radio ID;State;First Name;Remarks\n"
                       "Nowhere;Madeup;n0call;3999001;None;Ann;x\n"
                       ";;K1ABC/P;3999007;;;"), IDM_DONE);
    CHECK_EQ(s.records, 2);
    CHECK_EQ(look(3999001, &in), 1);
    CHECK_STR(in.callsign, "N0CALL");
    CHECK_STR(in.name, "Ann");
    CHECK_STR(in.city, "Madeup");
    CHECK_STR(in.state, "None");
    CHECK_STR(in.country, "Nowhere");
    CHECK_EQ(look(3999007, &in), 1);
    CHECK_STR(in.callsign, "K1ABC/P");
    CHECK_STR(in.name, "");
    CHECK_STR(in.city, "");
    CHECK_EQ(look(3999002, &in), 0);

    /* only the two that must be there */
    CHECK_EQ(make_text("id,callsign\n7,N0CALL\n"), IDM_DONE);
    CHECK_EQ(look(7, &in), 1);
    CHECK_STR(in.callsign, "N0CALL");
    CHECK_EQ(look(3999001, &in), 0);    /* the answer from the file before is not given again */

    /* quotes, letters of other languages, what is no UTF-8, control characters, long fields */
    n = format(t, sizeof t, "%s%s", HEADER,
               "1,N0AAA,\"Anna \"\"Ann\"\", Mrs\",X,\"A, B\",S,C\n"
               "2,N0BBB,\xC5\x81ukasz \xE5\xB1\xB1\xE7\x94\xB0,X,K\xC3\xB6ln,S,C\n"
               "3,N0CCC,\xFF" "Bad\xC3,X,\xED\xA0\x80,S,C\n"
               "4,N0DDD,\" two \t  words \",X,Y,S,C\n"
               "5,N0EEE,a \"quote\" inside,X,Y,S,C\n"
               "6,N0FFF,\"never closed,X,Y,S,C\n"
               "7,N0GGG,after it,X,Y,S,C\n"
               "8,N0HHH,");
    for (int i = 0; i < 60; i++)
        n += format(t + n, (int)sizeof t - n, "\xC3\xA9");
    for (int i = 0; i < 3; i++) {
        n += format(t + n, (int)sizeof t - n, ",");
        for (int k = 0; k < 300; k++)
            t[n++] = (char)('a' + i);
    }
    t[n++] = '\n', t[n] = 0;
    CHECK_EQ(make_text(t), IDM_DONE);
    CHECK_EQ(s.records, 8);
    look(1, &in);
    CHECK_STR(in.name, "Anna \"Ann\", Mrs");
    CHECK_STR(in.city, "A, B");
    look(2, &in);
    CHECK_STR(in.name, "\xC5\x81ukasz \xE5\xB1\xB1\xE7\x94\xB0");
    CHECK_STR(in.city, "K\xC3\xB6ln");
    look(3, &in);
    CHECK_STR(in.name, "?Bad?");
    CHECK_STR(in.city, "???");
    look(4, &in);
    CHECK_STR(in.name, "two words");
    look(5, &in);
    CHECK_STR(in.name, "a \"quote\" inside");
    look(6, &in);
    CHECK_STR(in.name, "never closed,X,Y,S,C");         /* that line only */
    look(7, &in);
    CHECK_STR(in.name, "after it");
    look(8, &in);
    CHECK_EQ(strlen(in.name), 46);                      /* 23 whole letters, not half a one */
    CHECK_EQ(strlen(in.city), 39);                      /* (LAST_NAME, the a's, is not kept) */
    CHECK_EQ(in.city[0], 'b');

    /* IDs that come again, lines that are none; an ID too long, none, a call with a '*' */
    CHECK_EQ(make_text("RADIO_ID,CALLSIGN,FIRST_NAME\n\n5,N0AAA,first\n5,N0AAB,second\n\r\n9,N0BBB,x\n10000000,N0CCC,x\n"
                       "0,N0CCC,x\n,N0CCC,x\n12,,x\n13,N0EEE,x\n9999999,N0DDD,last\n"), IDM_DONE);
    CHECK_EQ(s.records, 4);
    CHECK_EQ(s.skipped, 5);
    look(5, &in);
    CHECK_STR(in.name, "first");
    look(9999999, &in);
    CHECK_STR(in.name, "last");
    /* not in order, and one again: the first of it in the file */
    CHECK_EQ(make_text("RADIO_ID,CALLSIGN,FIRST_NAME\n50,N0AAA,\"a \"\"b\"\", c\"\n5,N0AAB,x\n7,bad call*,x\n50,N0CCC,late\n6,N0BBB,y\n"), IDM_DONE);
    CHECK_EQ(s.sorted, 1);
    CHECK_EQ(s.records, 3);
    CHECK_EQ(s.skipped, 2);
    look(50, &in);
    CHECK_STR(in.name, "a \"b\", c");
}

/* what is not such a list, or none, or cut: said, and the IDS.BIN there stays */
static void test_refused(void)
{
    struct ids_info in;
    uint32_t records, stamp, n;

    make_card(SMALL, "-F 16");
    CHECK_EQ(make(), IDM_FAILED);
    CHECK_EQ(s.why, IDW_NOFILE);
    ids_look();                         /* as the page does when it opens: this card has none */
    ids_poll();
    CHECK_EQ(ids_stored(&records, &stamp), 0);
    CHECK_EQ(make_text("ID,CALL,NAME\n42,N0CALL,Old\n"), IDM_DONE);
    n = free_clusters();
    CHECK_EQ(make_text(""), IDM_FAILED);
    CHECK_EQ(s.why, IDW_COLUMNS);
    CHECK_EQ(make_text("RADIO_ID,NAME\n1,x\n"), IDM_FAILED);
    CHECK_EQ(s.why, IDW_COLUMNS);
    CHECK_EQ(make_text("<html><body>Checking your browser</body></html>\n"), IDM_FAILED);   /* a page saved as the file */
    CHECK_EQ(s.why, IDW_COLUMNS);
    CHECK_EQ(make_text("RADIO_ID,CALLSIGN\n"), IDM_FAILED);
    CHECK_EQ(s.why, IDW_EMPTY);
    CHECK_EQ(make_text("RADIO_ID,CALLSIGN\n1,N0AAA\nx,y\nz\n"), IDM_FAILED);
    CHECK_EQ(s.why, IDW_EMPTY);
    fat_delete(config, "USER.CSV");
    CHECK_EQ(free_clusters(), n + 1);   /* (the good list's own cluster) */
    CHECK_EQ(look(42, &in), 1);
    CHECK_STR(in.name, "Old");

    /* a download cut short: what came is used, and the line cut is not a wrong person */
    make_list(2000, 1);
    put_list(csv, csv_n / 2, 0);
    CHECK_EQ(make(), IDM_DONE);
    CHECK(s.records > 950 && s.records < 1050);
    if (s.records)
        CHECK_EQ(wrong(s.records - 1, 1), 0);
}

/* more of everything than there is room for: no wrong answer, and it ends */
static void test_strange(void)
{
    struct ids_info in;
    int bad = 0, gone = 0;

    make_card(CARD, "-F 16 -s 64");
    csv = realloc(csv, 24u << 20);
    csv_n = (uint32_t)format((char *)csv, 100, "ID,CALL,NAME,CITY,STATE,COUNTRY\n");
    for (unsigned i = 1; i <= 210000; i++)
        csv_n += (uint32_t)format((char *)csv + csv_n, 200, "%u,N%u,Name%u,City%u,State%u,Country%u\n", i * 40, i, i, i, i % 5000,
                                  i % 300);
    put_list(csv, csv_n, 0);
    CHECK_EQ(make(), IDM_DONE);
    CHECK_EQ(s.records, 210000);
    CHECK(s.unplaced > 0);
    for (unsigned i = 1; i <= 210000; i += 11) {
        char t[5][40];

        format(t[0], 40, "N%u", i), format(t[1], 40, "Name%u", i), format(t[2], 40, "City%u", i);
        format(t[3], 40, "State%u", i % 5000), format(t[4], 40, "Country%u", i % 300);
        if (look(i * 40, &in) != 1 || strcmp(in.callsign, t[0]) || strcmp(in.name, t[1]))
            bad++;
        if (!in.country[0]) {
            gone++;
            bad += in.city[0] || in.state[0];
        } else {
            if (!in.state[0])           /* the state after the city */
                format(t[2] + strlen(t[2]), 20, ", %s", t[3]), t[3][0] = 0;
            if ((strcmp(in.city, t[2]) || strcmp(in.state, t[3]) || strcmp(in.country, t[4])) && bad++ < 3)
                printf("%u: %s|%s|%s, not %s|%s|%s\n", i, in.city, in.state, in.country, t[2], t[3], t[4]);
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(gone > 0);
    /* every name as long as can be, no two alike: the blocks' ends */
    csv_n = (uint32_t)format((char *)csv, 100, "ID,CALL,NAME,CITY,STATE,COUNTRY\n");
    for (unsigned i = 1; i <= 90000; i++)
        csv_n += (uint32_t)format((char *)csv + csv_n, 200, "%u,N0CALLN0CALL%03u,%05u Name as long as it can be in the record%sx,C,S,L\n",
                                  i * 100, i % 1000, i, i % 3 ? " " : "   ");
    put_list(csv, csv_n, 0);
    CHECK_EQ(make(), IDM_DONE);
    for (unsigned i = 1; i <= 90000; i += 3) {
        char t[80];

        format(t, sizeof t, "%05u Name as long as it can be in the record x", i);
        if ((look(i * 100, &in) != 1 || strcmp(in.name, t)) && bad++ < 3)
            printf("%u: %s, not %s\n", i * 100, in.name, t);
    }
    CHECK_EQ(bad, 0);
}

static void test_card(void)
{
    struct ids_info in;
    uint32_t n, records, stamp, c, size;
    static uint8_t junk[64 * 1024] __attribute__((aligned(4)));
    char name[13];
    int i, k;

    /* no card */
    make_card(SMALL, "-F 16");
    c = ic705_dir;
    ic705_dir = 0;
    CHECK_EQ(make(), IDM_FAILED);
    CHECK_EQ(s.why, IDW_NOCARD);
    ic705_dir = c;

    /* full: said, the old one stays, nothing of the new left */
    CHECK_EQ(make_text("ID,CALL,NAME\n42,N0CALL,Old\n"), IDM_DONE);
    make_list(3000, 1);
    put_list(csv, csv_n, 0);
    for (i = 0; fat_write(0, (format(name, sizeof name, "J%u.BIN", (unsigned)i), name), junk, sizeof junk, DATE, 0) == 0; i++)
        ;
    for (k = 0; fat_write(0, (format(name, sizeof name, "K%u.BIN", (unsigned)k), name), junk, 512, DATE, 0) == 0; k++)
        ;
    CHECK(k > 8);
    for (int a = 1; a <= 8; a++)        /* room for a part of it */
        fat_delete(0, (format(name, sizeof name, "K%u.BIN", (unsigned)(k - a)), name));
    n = free_clusters();
    CHECK_EQ(n, 8);
    CHECK_EQ(make(), IDM_FAILED);
    CHECK_EQ(s.why, IDW_FULL);
    CHECK_EQ(free_clusters(), n);
    CHECK_EQ(look(42, &in), 1);
    while (i-- > 0)
        fat_delete(0, (format(name, sizeof name, "J%u.BIN", (unsigned)i), name));
    while (k-- > 0)
        fat_delete(0, (format(name, sizeof name, "K%u.BIN", (unsigned)k), name));

    /* CANCEL */
    n = free_clusters();
    ids_make_start();
    do {
        ids_make_poll();
        ids_make_get(&s);
    } while (s.state == IDM_BUSY && s.pct < 30);        /* (the new file begun) */
    CHECK_EQ(s.state, IDM_BUSY);
    ids_make_stop();
    ids_make_poll();
    ids_make_get(&s);
    CHECK_EQ(s.state, IDM_STOPPED);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(free_clusters(), n);
    CHECK_EQ(look(42, &in), 1);

    /* the list changed while it is read: another one in the same clusters */
    ids_make_start();
    for (i = 0; i < 1000 && !fat_find_in(config, "USER.CSV", 0, &c, &size); i++) {
        ids_make_poll();
        ids_make_get(&s);
        if (s.pct >= 20)
            break;
    }
    CHECK_EQ(s.state, IDM_BUSY);
    for (uint32_t k = 0; k < SMALL - 9; k++)
        if (!memcmp(image + k, "1023027,N", 9))         /* person 1, on the card */
            image[k + 8] = 'K';
    while (ids_make_poll(), ids_make_get(&s), s.state == IDM_BUSY)
        ;
    CHECK_EQ(s.state, IDM_FAILED);
    CHECK_EQ(s.why, IDW_CHANGED);
    CHECK_EQ(look(42, &in), 1);

    /* an older card: the IDS.BIN in \IC-705 answers; the one made later goes first */
    fat_delete(config, "IDS.BIN");
    put_list(csv, csv_n, 0);
    CHECK_EQ(make(), IDM_DONE);
    CHECK_EQ(fat_find_in(config, "IDS.BIN", 0, &c, &size), 0);
    {
        uint8_t *b = malloc(size + 512);

        CHECK_EQ(fat_load(c, size, b, size + 512), 0);
        CHECK_EQ(fat_write(ic705_dir, "IDS.BIN", b, size, DATE, 1), 0);
        free(b);
    }
    fat_delete(config, "IDS.BIN");
    ids_look();
    ids_poll();
    CHECK_EQ(ids_stored(&records, &stamp), 1);
    CHECK_EQ(records, 3000);
    CHECK_EQ(make_text("ID,CALL,NAME\n42,N0CALL,New\n"), IDM_DONE);
    ids_stored(&records, &stamp);
    CHECK_EQ(records, 1);
    CHECK_EQ(there(ic705_dir, "IDS.BIN"), 1);
}

/* each write in turn fails, or is the last before the power goes: the old
 * IDS.BIN or the new one, whole; never neither, never a half one */
static void test_cut(void)
{
    struct ids_info in;
    uint32_t records, stamp, n;
    int olds = 0, news = 0, neither = 0, left = 0, done = 0;
    long writes;

    make_card(SMALL, "-F 16");
    make_list(1500, 1);
    put_list(csv, csv_n, 1);
    CHECK_EQ(make(), IDM_DONE);
    make_list(3000, 7);                 /* (not in order: the sort's files too) */
    put_list(csv, csv_n, 2);
    memcpy(kept, image, SMALL);
    host_card_writes();
    CHECK_EQ(make(), IDM_DONE);
    writes = host_card_writes();
    CHECK(writes > 30);
    for (long w = 0; w <= writes; w++) {
        memcpy(image, kept, SMALL);
        host_card(image, SMALL);
        CHECK_EQ(fat_mount(), 0);
        ids_reload();
        host_card_cut_after(w);
        ids_make_start();
        do {
            ids_make_poll();
            ids_make_get(&s);
        } while (s.state == IDM_BUSY);
        host_card_cut_after(-1);
        host_card(image, SMALL);        /* the next start */
        CHECK_EQ(fat_mount(), 0);
        mended = 0;
        ids_make_poll();
        ids_reload();
        if (ids_stored(&records, &stamp) != 1)
            neither++;
        else if (records == 1500 && !wrong(1500, 50))
            olds++;
        else if (records == 3000 && !wrong(3000, 50))
            news++;
        else
            neither++;
        left += there(config, "IDSNEW.TMP") + there(config, "IDSOLD.TMP") + there(config, "IDSORTA.TMP") + there(config, "IDSORTB.TMP");
    }
    CHECK_EQ(neither, 0);
    CHECK_EQ(left, 0);
    CHECK(olds > 20);
    CHECK(news >= 2);

    /* one write that fails, the card going on: the old one answers, or it is done */
    for (long w = 0; w < writes; w++) {
        memcpy(image, kept, SMALL);
        host_card(image, SMALL);
        CHECK_EQ(fat_mount(), 0);
        ids_reload();
        host_card_fail_one(w);
        ids_make_start();
        do {
            ids_make_poll();
            ids_make_get(&s);
        } while (s.state == IDM_BUSY);
        done += s.state == IDM_DONE;
        n = s.state == IDM_DONE ? 3000 : 1500;
        ids_reload();
        if (ids_stored(&records, &stamp) != 1 || records != n || wrong(n, 100))
            neither++;
    }
    CHECK_EQ(neither, 0);
    (void)look(1, &in);

    /* what the card gives back is not what was written */
    memcpy(image, kept, SMALL);
    host_card(image, SMALL);
    CHECK_EQ(fat_mount(), 0);
    ids_reload();
    ids_make_start();
    ids_make_poll();
    for (int i = 0; i < 10000000 && !work(J); i++) {    /* (a step at a time: a turn reads all of it back) */
        uint32_t c, size;

        if (J->step == S_VERIFY && !fat_find_in(config, "IDSNEW.TMP", 0, &c, &size)) {
            static uint32_t lba[SMALL / 512];
            uint32_t spc, last = (size - 1) / 512;      /* its last sector: not read back yet */

            CHECK(fat_map(c, size, lba, SMALL / 512, &spc) > 0);
            image[(lba[last / spc] + last % spc) * 512 + (size - 1) % 512] ^= 4;
            break;
        }
    }
    CHECK_EQ(J->step, S_VERIFY);
    while (ids_make_poll(), ids_make_get(&s), s.state == IDM_BUSY)
        ;
    CHECK_EQ(s.state, IDM_FAILED);
    CHECK_EQ(s.why, IDW_CARD);
    ids_stored(&records, &stamp);
    CHECK_EQ(records, 1500);
}

/* no call, name or place in the log, whatever happens */
static void test_log(void)
{
    make_card(SMALL, "-F 16");
    host_text_clear();
    CHECK_EQ(make_text("ID,CALL,NAME,CITY\n42,N0CALL,Secretname,Secretcity\n41,N0CALM,Secretname,x\n"), IDM_DONE);
    CHECK_EQ(make_text("ID,CALL,NAME,CITY\nN0CALL,42,Secretname,Secretcity\n"), IDM_FAILED);
    ids_report();
    CHECK(host_text_has("2 records"));
    CHECK(!host_text_has("N0CAL"));
    CHECK(!host_text_has("Secret"));
}

/* the PC's tool (tools/ids_make.py) on the same lists: the radio reads its file the same */
static void test_tool(void)
{
    char cmd[600];
    int bad = 0, none = 0;
    uint32_t size;
    uint8_t *b;
    FILE *f;

    CHECK(getenv("TEST_IDS_TOOL") != 0);        /* (the Makefile says where it is) */
    if (!getenv("TEST_IDS_TOOL"))
        return;
    format(cmd, sizeof cmd, "python3 '%s' ids_tool.csv ids_tool.bin >/dev/null", getenv("TEST_IDS_TOOL"));
    for (int shuffled = 0; shuffled < 2; shuffled++) {
        make_card(SMALL, "-F 16");
        make_list(20000, shuffled ? 7919 : 1);
        f = fopen("ids_tool.csv", "wb");
        fwrite(csv, 1, csv_n, f);
        fclose(f);
        CHECK_EQ(system(cmd), 0);
        f = fopen("ids_tool.bin", "rb");
        CHECK(f != 0);
        if (!f)
            return;
        b = calloc(1, 4u << 20);
        size = (uint32_t)fread(b, 1, 4u << 20, f);
        fclose(f);
        CHECK_EQ(fat_write(config, "IDS.BIN", b, size, DATE, (uint16_t)shuffled), 0);
        free(b);
        ids_reload();
        CHECK_EQ(wrong(20000, 1), 0);
        library(20000);
    }
    /* more countries and places than there is room for, as the radio's: no place, not the neighbour's */
    f = fopen("ids_tool.csv", "wb");
    fprintf(f, "ID,CALL,COUNTRY,CITY\n");
    for (int i = 1; i <= 9000; i++)
        fprintf(f, "%d,N%d,Land%d,City%d\n", i * 1000, i, i % 300, i);
    fclose(f);
    CHECK_EQ(system(cmd), 0);
    f = fopen("ids_tool.bin", "rb");
    b = calloc(1, 4u << 20);
    size = (uint32_t)fread(b, 1, 4u << 20, f);
    fclose(f);
    CHECK_EQ(fat_write(config, "IDS.BIN", b, size, DATE, 9), 0);
    free(b);
    ids_reload();
    for (int i = 1; i <= 9000; i++) {
        struct ids_info in;
        char t[40];

        CHECK_EQ(look((uint32_t)i * 1000, &in), 1);
        none += !in.country[0];
        format(t, sizeof t, "Land%d", i % 300);
        bad += in.country[0] ? strcmp(in.country, t) != 0 : in.city[0] != 0;
    }
    CHECK_EQ(bad, 0);
    CHECK(none > 2000 && none < 9000);
    remove("ids_tool.csv");
    remove("ids_tool.bin");
}

int main(void)
{
    test_columns();
    test_refused();
    test_card();
    test_cut();
    test_log();
    test_strange();
    test_big();
    test_tool();
    free(csv);
    return check_done("test_ids_make");
}
