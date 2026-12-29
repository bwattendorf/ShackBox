/* pota_card.c: the POTA page's lists from the heap only while it is open
 * (taken, given back, nothing kept over many rounds), refused without a
 * crash when the heap has not the room, the contacts still reaching the
 * card with the page closed, and read back when it opens again; POTA's
 * count and dupe check through the activator library (its PC build when
 * there, else sim/fake_pota.c): two-fers, park to park, our own call,
 * read back the same from the card; park names from PARKS.CSV. The card
 * is a few files in RAM here (the fat_* calls pota_card.c makes). */
#include "rtos.h"
#include "lib.h"
#define vTaskSuspendAll()
static inline long xTaskResumeAll(void) { return 0; }
#include "../app/pota.c"
#include "../app/pota_spot.c"
#include "../app/civil.c"
#include "../fs/sd_paths.c"
#include "../app/rpt.c"
#include "../app/park_near.c"
#include "../app/pota_card.c"
#include "../app/page_mem.c"

/* ------------------------------------------------------------ the card */

#define FILES 16
#define DIR_IC705 5
#define DIR_POTA 9
#define DIR_HOME 11                     /* \SHACKBOX, \SHACKBOX\LOGS, its POTA: with have_new */
#define DIR_LOGS 12
#define DIR_NEWPOTA 13
static struct {
    char name[16];
    uint32_t dir;
    char data[8192];
    uint32_t n;
} files[FILES];
static int nfiles, have_pota_dir, have_new, card_in = 1, appends;
uint32_t ic705_dir = DIR_IC705;

int card_open(void)
{
    ic705_dir = card_in ? DIR_IC705 : 0;
    return card_in ? 0 : E_NOCARD;
}

static int find(uint32_t dir, const char *name)
{
    for (int i = 0; i < nfiles; i++)
        if (files[i].dir == dir && !strcmp(files[i].name, name))
            return i;
    return -1;
}

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    int i;

    if (want_dir && have_new) {
        *size = 0;
        *cluster = !dir && !strcmp(name, SDP_NEW_HOME) ? DIR_HOME
                 : dir == DIR_HOME && !strcmp(name, SDP_D_LOGS) ? DIR_LOGS
                 : dir == DIR_LOGS && !strcmp(name, SDP_D_POTA) ? DIR_NEWPOTA : 0;
        if (*cluster)
            return 0;
    }
    if (want_dir) {
        if (dir != DIR_IC705 || strcmp(name, POTA_DIR) || !have_pota_dir)
            return E_NOFILE;
        *cluster = DIR_POTA;
        *size = 0;
        return 0;
    }
    if ((i = find(dir, name)) < 0)
        return E_NOFILE;
    *cluster = 100 + i;
    *size = files[i].n;
    return 0;
}

int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    int i = (int)cluster - 100;

    if (i < 0 || i >= nfiles || size > room)
        return E_UNUSABLE;
    memcpy(dest, files[i].data, size);
    return 0;
}

int fat_mkdir(uint32_t dir, const char *name, uint16_t date, uint16_t time, uint32_t *cluster)
{
    have_pota_dir = 1;
    *cluster = DIR_POTA;
    return 0;
}

/* sd_paths.c makes \SHACKBOX with it: the stand-in's folder as above */
int fat_mkdir_n(uint32_t dir, const char *name, uint32_t entries, uint16_t date, uint16_t time,
                uint32_t *cluster)
{
    (void)entries;
    return fat_mkdir(dir, name, date, time, cluster);
}

int fat_append(uint32_t dir, const char *name, const uint8_t *data, uint32_t n, uint16_t date, uint16_t time)
{
    int i = find(dir, name);

    if (!card_in)
        return E_NOCARD;
    if (i < 0) {
        if (nfiles == FILES)
            return E_DIRFULL;
        i = nfiles++;
        strcpy(files[i].name, name);
        files[i].dir = dir;
        files[i].n = 0;
    }
    if (files[i].n + n > sizeof files[i].data)
        return E_FULL;
    memcpy(files[i].data + files[i].n, data, n);
    files[i].n += n;
    appends++;
    return 0;
}

static int sector_reads;

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = cluster;
    r->size = size;
    r->cluster = cluster;
    r->index = 0;
}

int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    int i = (int)r->first - 100;

    if (offset % 512 || offset > r->size || n > r->size - offset)   /* as fat.c's */
        return E_TOOBIG;
    n = (n + 511) / 512 * 512;
    if (i < 0 || i >= nfiles || offset + n > sizeof files[i].data)
        return E_UNUSABLE;
    memcpy(dest, files[i].data + offset, n);
    sector_reads += (int)(n / 512);
    return 0;
}

int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx), void *ctx)
{
    return E_NOFILE;                    /* (sd_paths.c's sdp_each: not used by pota_card.c) */
}

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)level, (void)tag, (void)fmt;
}

/* ------------------------------------------------------------ helpers */

static struct pota_qso qso(const char *call, uint32_t hz, const char *ref)
{
    struct pota_qso q;

    memset(&q, 0, sizeof q);
    strcpy(q.call, call);
    q.date = 20261217;
    q.time = 141500;
    q.hz = hz;
    strcpy(q.mode, "CW");
    q.my_prog = POTA_PROG_POTA;
    strcpy(q.my_ref, ref);
    return q;
}

static void put_file(const char *name, const char *text)
{
    int i = find(DIR_POTA, name);

    if (i < 0) {
        i = nfiles++;
        strcpy(files[i].name, name);
        files[i].dir = DIR_POTA;
    }
    files[i].n = (uint32_t)strlen(text);
    memcpy(files[i].data, text, files[i].n);
}

/* ------------------------------------------------------------ the tests */

static void open_close(void)
{
    size_t base = host_heap_used;
    int blocks = host_heap_blocks;

    CHECK_EQ(pota_card_is_open(), 0);
    CHECK_EQ(pota_card_open(), 0);
    CHECK_EQ(pota_card_is_open(), 1);
    CHECK_EQ(host_heap_used, base + mem_size());     /* the lists and the library's work */
    CHECK(mem->lib_ok);
    CHECK_EQ(pota_card_open(), 0);              /* again: the same block */
    CHECK_EQ(host_heap_blocks, blocks + 1);
    pota_card_close();
    CHECK_EQ(pota_card_is_open(), 0);
    CHECK_EQ(host_heap_used, base);
    pota_card_close();                          /* closed twice: nothing */
    for (int i = 0; i < 200; i++) {             /* nothing kept over many rounds */
        CHECK_EQ(pota_card_open(), 0);
        pota_card_poll();
        pota_card_close();
    }
    CHECK_EQ(host_heap_used, base);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_full, 0);
}

static void no_room(void)
{
    struct pota_qso q = qso("N0CALL", 14062000, "XX-0001"), r;
    struct pota_spot s;
    int n = -1, bad = -1;
    size_t base = host_heap_used;

    host_heap_largest = mem_size() - 1;         /* a heap cut up */
    CHECK_EQ(pota_card_open(), -1);
    CHECK_EQ(host_heap_full, 0);                /* refused before pvPortMalloc would fail */
    CHECK_EQ(pota_card_is_open(), 0);
    /* every call answers "none", nothing crashes, nothing is taken */
    CHECK_EQ(pota_card_log(&q, "N9CALL"), -1);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 0);
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &q), 0);
    CHECK_EQ(pota_card_recent(0, &r), 0);
    pota_card_spots_ask(POTA_PROG_POTA);
    CHECK_EQ(pota_card_spots(&n, &bad), POTA_SPOTS_NONE);
    CHECK_EQ(n, 0);
    CHECK_EQ(pota_card_spot(0, &s), 0);
    pota_card_load(20261217);
    pota_card_poll();
    pota_card_close();
    CHECK_EQ(host_heap_used, base);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(pota_card_open(), 0);              /* room again: opens */
    pota_card_close();
}

static void logged_then_closed_then_read_back(void)
{
    struct pota_qso a = qso("N0CALL", 14062000, "XX-0001"), b = qso("N1CALL", 7030000, "XX-0001"), r;
    size_t base = host_heap_used;

    CHECK_EQ(pota_card_open(), 0);
    pota_card_load(20261217);
    pota_card_poll();
    CHECK_EQ(pota_card_log(&a, "N9CALL"), 0);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 1);
    CHECK_EQ(pota_card_recent(0, &r), 1);
    CHECK_STR(r.call, "N0CALL");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &a), 1);
    /* logged, then the page closed before the card's turn: still written */
    CHECK_EQ(pota_card_log(&b, "N9CALL"), 0);
    pota_card_close();
    CHECK_EQ(host_heap_used, base);
    pota_card_poll();
    CHECK(find(DIR_POTA, "A261217A.ADI") >= 0);
    CHECK_EQ(pend_n, 0);
    /* opened again: the day's contacts read back from the card */
    CHECK_EQ(pota_card_open(), 0);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 0);   /* not read yet */
    pota_card_load(20261217);
    pota_card_poll();
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 2);
    pota_card_close();
}

static void no_card(void)
{
    struct pota_qso a = qso("N2CALL", 14062000, "XX-0002");
    int before = appends;

    card_in = 0;
    ic705_dir = 0;
    dir = 0;
    CHECK_EQ(pota_card_open(), 0);
    CHECK_EQ(pota_card_log(&a, ""), 0);
    pota_card_poll();                           /* not written: kept, tried again later */
    CHECK_EQ(pend_n, 1);
    CHECK_EQ(appends, before);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0002", 20261217), 1);
    pota_card_close();
    /* opened again, still no card: the contact waiting is in the count */
    CHECK_EQ(pota_card_open(), 0);
    pota_card_load(20261217);
    host_rtos_ticks += RETRY;
    pota_card_poll();
    CHECK_EQ(pend_n, 1);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0002", 20261217), 1);
    pota_card_close();
    card_in = 1;
    host_rtos_ticks += RETRY;
    pota_card_poll();
    CHECK_EQ(pend_n, 0);
    CHECK_EQ(appends, before + 2);              /* the new file's header, the record */
}

static void spots(void)
{
    struct pota_spot s;
    int n, bad;

    put_file("POTASPOT.JSN", "[{\"activator\":\"N0CALL\",\"reference\":\"XX-0001\",\"frequency\":\"14062\","
                             "\"mode\":\"CW\",\"spotTime\":\"2026-12-17T14:00:00\"}]");
    CHECK_EQ(pota_card_open(), 0);
    pota_card_spots_ask(POTA_PROG_POTA);
    CHECK_EQ(pota_card_spots(&n, &bad), POTA_SPOTS_READING);
    pota_card_poll();
    CHECK_EQ(pota_card_spots(&n, &bad), POTA_SPOTS_OK);
    CHECK_EQ(n, 1);
    CHECK_EQ(bad, 0);
    CHECK_EQ(pota_card_spot(0, &s), 1);
    CHECK_STR(s.call, "N0CALL");
    CHECK_EQ(pota_card_spot(1, &s), 0);
    /* the SOTA list is not there */
    pota_card_spots_ask(POTA_PROG_SOTA);
    pota_card_poll();
    CHECK_EQ(pota_card_spots(&n, &bad), POTA_SPOTS_NOFILE);
    CHECK_EQ(n, 0);
    /* asked, then closed before the card's turn: dropped, nothing kept */
    pota_card_spots_ask(POTA_PROG_POTA);
    pota_card_close();
    pota_card_poll();
    CHECK_EQ(pota_card_spots(&n, &bad), POTA_SPOTS_NONE);
    CHECK_EQ(host_heap_blocks, 0);
}

/* \SHACKBOX\LOGS\POTA there (sd_paths.h): the day's log already in
 * \IC-705\POTA (the day of the update) is added to where it is, not
 * split; a new file goes to the new folder; both are read back */
static void new_folder(void)
{
    struct pota_qso a = qso("N3CALL", 14062000, "XX-0001"), b = qso("N4CALL", 7030000, "XX-0003");
    char t[64];

    have_new = 1;
    dir = 0;                                    /* looked up again, as after a start */
    CHECK_EQ(pota_card_open(), 0);
    pota_card_load(20261217);
    pota_card_poll();
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 2);   /* \IC-705\POTA's */
    CHECK_EQ(pota_card_log(&a, "N9CALL"), 0);
    pota_card_poll();
    CHECK(find(DIR_POTA, "A261217A.ADI") >= 0);
    CHECK_EQ(find(DIR_NEWPOTA, "A261217A.ADI"), -1);
    pota_card_note(t, sizeof t);
    CHECK_STR(t, "N3CALL logged to \\IC-705\\POTA\\A261217A.ADI");
    CHECK_EQ(pota_card_log(&b, "N9CALL"), 0);           /* a third reference: a new file */
    pota_card_poll();
    CHECK(find(DIR_NEWPOTA, "A261217C.ADI") >= 0);
    CHECK_EQ(find(DIR_POTA, "A261217C.ADI"), -1);
    pota_card_note(t, sizeof t);
    CHECK_STR(t, "N4CALL logged to \\SHACKBOX\\LOGS\\POTA\\A261217C.ADI");
    pota_card_close();
    CHECK_EQ(pota_card_open(), 0);
    pota_card_load(20261217);
    pota_card_poll();
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0001", 20261217), 3);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0003", 20261217), 1);
    pota_card_close();
    have_new = 0;
    dir = 0;
}

/* the file @name of the POTA folder, @text in it */
static int file_has(const char *name, const char *text)
{
    int i = find(DIR_POTA, name);
    size_t n = strlen(text);

    for (uint32_t k = 0; i >= 0 && k + n <= files[i].n; k++)
        if (!memcmp(files[i].data + k, text, n))
            return 1;
    return 0;
}

/* POTA through the library: a two-fer counts for both parks and goes to
 * both parks' files; park to park with their two-fer is one contact (two
 * rows in our park's file, one count); a dupe by POTA's key; our own call
 * refused; the same counts and dupes after reading the files back */
static void twofer_and_p2p(void)
{
    struct pota_qso a = qso("N5CALL", 14062000, "XX-0101,XX-0102"), b = qso("N6CALL", 14062000, "XX-0101"), c, r;
    const uint32_t day = 20261217;

    CHECK_EQ(pota_card_open(), 0);
    pota_card_station("N9CALL");
    pota_card_load(day);
    pota_card_poll();
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &a), 0);
    CHECK_EQ(pota_card_log(&a, "N9CALL"), 0);
    CHECK_EQ(pend_n, 2);                        /* a row for each park */
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0101", day), 1);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0102", day), 1);
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &a), 1);        /* again at the two-fer */
    c = qso("N5CALL", 14062000, "XX-0102");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), 1);        /* at one of its parks */
    c = qso("N5CALL", 14062000, "XX-0103");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), 0);        /* another park: new */
    c = qso("N5CALL", 7030000, "XX-0101,XX-0102");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), 0);        /* another band */
    c = qso("N5CALL", 14062000, "XX-0101,XX-0102");
    strcpy(c.mode, "FT4");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), 0);        /* another mode (MFSK FT4) */
    c = qso("n9call", 14062000, "XX-0101");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), POTA_CARD_SELF);
    c = qso("N9CALL/P", 14062000, "XX-0101");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), POTA_CARD_SELF);
    c = qso("N9CAL", 14062000, "XX-0101");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &c), 0);
    CHECK_EQ(pota_card_dupe(POTA_PROG_SOTA, &c), 0);       /* SOTA: pota.c's rule */
    /* park to park: their two-fer, one contact */
    b.their_prog = POTA_PROG_POTA;
    strcpy(b.their_ref, "XX-0201,XX-0202");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 0);
    CHECK_EQ(pota_card_log(&b, "N9CALL"), 0);
    CHECK_EQ(pend_n, 4);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0101", day), 2);   /* not 3 */
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 1);
    strcpy(b.their_ref, "XX-0203");                         /* a park of theirs not logged: a new row */
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 0);
    strcpy(b.their_ref, "XX-0201");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 1);
    CHECK_EQ(pota_card_recent(0, &r), 1);
    CHECK_STR(r.their_ref, "XX-0202");
    CHECK_STR(r.my_ref, "XX-0101");
    /* our two-fer and their two-fer: four rows, one contact for each park */
    c = qso("N7CALL", 14062000, "XX-0101,XX-0102");
    c.their_prog = POTA_PROG_POTA;
    strcpy(c.their_ref, "XX-0201,XX-0202");
    CHECK_EQ(pota_card_log(&c, "N9CALL"), 0);
    CHECK_EQ(pend_n, 8);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0101", day), 3);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0102", day), 2);
    c = qso("N8CALL", 14062000, "XX-0101");
    CHECK_EQ(pota_card_log(&c, "N9CALL"), -1);              /* the card's queue full: refused */
    CHECK_EQ(pend_n, 8);
    strcpy(c.my_ref, "XX-0101,XX-0102,XX-0103");
    CHECK_EQ(pota_card_log(&c, "N9CALL"), -2);              /* three parks: not ours */
    pota_card_poll();
    CHECK_EQ(pend_n, 0);
    /* one file a park a day (\IC-705\POTA's A and B were there, C made
     * in the new folder), each with its own MY_SIG_INFO; P2P's SIG_INFO */
    CHECK(file_has("A261217C.ADI", "<MY_SIG_INFO:7>XX-0101"));
    CHECK(file_has("A261217D.ADI", "<MY_SIG_INFO:7>XX-0102"));
    CHECK(!file_has("A261217C.ADI", "<MY_SIG_INFO:7>XX-0102"));
    CHECK(file_has("A261217C.ADI", "<CALL:6>N5CALL"));
    CHECK(file_has("A261217D.ADI", "<CALL:6>N5CALL"));
    CHECK(file_has("A261217C.ADI", "<SIG_INFO:7>XX-0201"));
    CHECK(file_has("A261217C.ADI", "<SIG_INFO:7>XX-0202"));
    CHECK(!file_has("A261217D.ADI", "N6CALL"));
    pota_card_close();
    /* read back: the same */
    CHECK_EQ(pota_card_open(), 0);
    pota_card_load(day);
    pota_card_poll();
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0101", day), 3);
    CHECK_EQ(pota_card_count(POTA_PROG_POTA, "XX-0102", day), 2);
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &a), 1);
    strcpy(b.their_ref, "XX-0201,XX-0202");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 1);
    strcpy(b.their_ref, "XX-0203");
    CHECK_EQ(pota_card_dupe(POTA_PROG_POTA, &b), 0);
    CHECK_EQ(pota_card_count(POTA_PROG_SOTA, "W9/XX-001", day), 0);  /* SOTA still pota.c's */
    pota_card_close();
    CHECK_EQ(pota_card_split("XX-0001,XX-0002", (char (*)[POTA_REF_MAX + 1])r.my_ref, 1), -1);
}

/* park names from PARKS.CSV: found, not listed, no file, no card, a bad
 * file; the job's memory given back */
static void park_names_from_file(void)
{
    struct pota_park_name p;
    size_t base = host_heap_used;
    int err;

    CHECK_EQ(pota_card_open(), 0);
    pota_card_park_ask("XX-0101,XX-0104");
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_LOOKING);
    pota_card_poll();
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_NOFILE);
    put_file("PARKS.CSV", "reference,name,location,grid,latitude,longitude\r\n"
                          "XX-0100,Made-up Park 100,XX-AA,FN42,,\r\n"
                          "XX-0101,\"Made-up Park, East\",XX-AA,FN42ab,42.25,-71.5\r\n"
                          "XX-0102,Made-up Park 102,XX-BB,,,\r\n"
                          "XX-0105,Made-up Park 105,XX-BB,FN43,,\r\n");
    sector_reads = 0;
    pota_card_park_ask("XX-0101,XX-0104");
    pota_card_poll();
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_DONE);
    CHECK_STR(p.ref, "XX-0101");
    CHECK_EQ(p.found, 1);
    CHECK_STR(p.name, "Made-up Park, East");
    CHECK_STR(p.location, "XX-AA");
    CHECK_STR(p.grid, "FN42ab");
    CHECK_EQ(pota_card_park(1, &p, &err), POTA_PARK_DONE);
    CHECK_STR(p.ref, "XX-0104");
    CHECK_EQ(p.found, 0);
    CHECK(sector_reads > 0);
    CHECK_EQ(host_heap_used, base + mem_size());    /* the job's block given back */
    /* asked, then closed before the card's turn: nothing kept */
    pota_card_park_ask("XX-0101");
    pota_card_close();
    pota_card_poll();
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_NONE);
    CHECK_EQ(host_heap_used, base);
    /* a bad line */
    put_file("PARKS.CSV", "reference,name,location,grid\nXX-0101,One,,\nXX-0109,Three,XX-AA,FN4\n");
    CHECK_EQ(pota_card_open(), 0);
    pota_card_park_ask("XX-0109");
    pota_card_poll();
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_BAD);
    CHECK(err < 0);
    pota_card_close();
    /* no card */
    card_in = 0;
    ic705_dir = 0;
    dir = 0;
    CHECK_EQ(pota_card_open(), 0);
    pota_card_park_ask("XX-0101");
    pota_card_poll();
    CHECK_EQ(pota_card_park(0, &p, &err), POTA_PARK_NOCARD);
    pota_card_close();
    card_in = 1;
    host_rtos_ticks += RETRY;
    pota_card_poll();
    CHECK_EQ(host_heap_used, base);
}

/* NEAREST: read from the card a part at a time, the answers and why not;
 * the page closed or asked again meanwhile leaves nothing behind */
static void nearest(void)
{
    static const char list[] = "reference,name,latitude,longitude\nXX-0002,Two,43.0,-71.0\nXX-0001,One,42.0,-71.0\n";
    struct park_near_row r;
    size_t base = host_heap_used;
    int n, pct;

    CHECK_EQ(pota_card_near(&n, &pct), POTA_NEAR_NONE);
    pota_card_near_ask(POTA_PROG_POTA, 42000000, -71000000);    /* the page closed: nothing */
    pota_card_poll();
    CHECK_EQ(host_heap_used, base);
    CHECK_EQ(pota_card_open(), 0);
    pota_card_near_ask(POTA_PROG_WWFF, 42000000, -71000000);
    CHECK_EQ(pota_card_near(&n, &pct), POTA_NEAR_LOOKING);
    pota_card_poll();
    CHECK_EQ(pota_card_near(&n, &pct), POTA_NEAR_NOFILE);
    put_file("PARKS.CSV", list);
    pota_card_near_ask(POTA_PROG_POTA, 42000000, -71000000);
    pota_card_poll();
    pota_card_poll();
    CHECK_EQ(pota_card_near(&n, &pct), POTA_NEAR_OK);
    CHECK_EQ(n, 2);
    CHECK_EQ(pota_card_near_row(0, &r), 1);
    CHECK_STR(r.ref, "XX-0001");
    CHECK_EQ((int)r.m, 0);
    CHECK_EQ(pota_card_near_row(2, &r), 0);
    put_file("PARKS.CSV", "no heading here\n");
    pota_card_near_ask(POTA_PROG_POTA, 42000000, -71000000);
    pota_card_poll();
    pota_card_near_ask(POTA_PROG_POTA, 42000000, -71000000);    /* again before it was done */
    pota_card_poll();
    pota_card_poll();
    CHECK_EQ(pota_card_near(&n, &pct), POTA_NEAR_BAD);
    CHECK_EQ(n, 0);
    pota_card_near_ask(POTA_PROG_POTA, 42000000, -71000000);
    pota_card_poll();
    pota_card_close();                  /* closed in the middle: given back */
    pota_card_poll();
    pota_card_poll();
    CHECK_EQ(host_heap_used, base);
}

int main(void)
{
    open_close();
    no_room();
    logged_then_closed_then_read_back();
    no_card();
    spots();
    new_folder();
    twofer_and_p2p();
    park_names_from_file();
    CHECK_EQ(host_heap_used, 0);
    nearest();
    return check_done("test_pota_card");
}
