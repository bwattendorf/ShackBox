/* fox_card.c on a FAT16 card image in RAM: the track's lines written to
 * \IC-705\FOX\FOXnnnn.CSV (the folder made, the head line first, the next
 * free number), every FOX_FLUSH_MS or when a half fills; read back and
 * parsed; CLEAR starts a new file with the lines after it; the page's
 * block taken from the heap when it opens (none before), refused with no
 * room (no crash, nothing kept), written out and given back after it
 * closes, a new page waiting meanwhile; no card: the lines counted lost;
 * a half full: the line counted lost. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/maiden.c"
#include "../apps/fox/fox_log.c"
#include "../app/page_mem.c"
#include "../apps/fox/fox_card.c"

struct gps_state gps;

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t got[65536];

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f fox.img; mkfs.vfat -C -F 16 fox.img 16384 >/dev/null") || !(fp = fopen("fox.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
}

/* \IC-705\FOX\@name into got[], NUL-ended: its size, -1 none */
static int file(const char *name)
{
    uint32_t d, cl, size;

    if (fat_find_in(ic705_dir, FOX_DIR, 1, &d, &size) || fat_find_in(d, name, 0, &cl, &size))
        return -1;
    if (size >= sizeof got)
        return -1;
    CHECK_EQ(fat_load(cl, size, got, sizeof got - 1), 0);
    got[size] = 0;
    return (int)size;
}

static int has(const char *s)
{
    int n = (int)strlen(s);

    for (int i = 0; got[i]; i++)
        if (!memcmp(got + i, s, n))
            return 1;
    return 0;
}

/* the lines of got[]: the head first, then readings and marks; how many
 * of each parse (-1 a line that does not) */
static int lines_in(int *readings, int *marks, int *first_db)
{
    char *s = (char *)got, *e;
    struct fox_pt p;
    struct fox_mark m;
    int head = 0;

    *readings = *marks = 0;
    *first_db = 999;
    for (; *s; s = e + 1) {
        e = strchr(s, '\n');
        if (!e)
            return -1;
        *e = 0;
        if (!head) {
            if (strcmp(s, "kind,utc,t_s,lat,lon,s_db,scope_db,att,rf,bearing_deg\r"))
                return -1;
            head = 1;
            continue;
        }
        switch (fox_csv_parse(s, &p, &m)) {
        case 'S':
            if (*first_db == 999)
                *first_db = p.db;
            ++*readings;
            break;
        case 'B':
            ++*marks;
            break;
        default:
            return -1;
        }
    }
    return head;
}

/* a reading of @db at UTC 14:46:@ss, by the page's own path */
static void reading(struct fox_mem *m, int db, int fix, uint32_t now)
{
    struct fox_pt p = { 0 };
    char t[FOX_LINE];

    p.date = rec_fat_date(2026, 12, 16);
    p.sod = 14 * 3600 + 46 * 60 + now / 1000 % 60;
    p.fix = (uint8_t)fix;
    p.lat = 41714000 + (int32_t)now / 100;
    p.lon = -72727000;
    p.db = (int8_t)db;
    p.scope = FOX_NO_LEVEL;
    p.rf = 255;
    fox_card_line(&m->out, t, fox_csv_pt(t, fox_log_add(&m->log, &p, now)));
}

int main(void)
{
    struct fox_mem *m;
    struct fox_card_status st;
    size_t used0;
    int why, r, k, db;

    make_card();
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 16;
    gps.hh = 14;

    /* closed: nothing taken, nothing written */
    used0 = host_heap_used;
    fox_card_poll(0);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(file("FOX0001.CSV"), -1);

    /* opened: the block from the heap */
    m = fox_mem_take(&why);
    CHECK(m != 0);
    CHECK_EQ(why, FOX_MEM_OK);
    CHECK_EQ(host_heap_used, used0 + sizeof *m);
    CHECK_EQ(m->log.n, 0);
    printf("test_fox_card: the page's block is %u bytes\n", (unsigned)sizeof *m);

    /* three readings and a bearing; not written before FOX_FLUSH_MS */
    reading(m, -30, 1, 0);
    reading(m, -20, 1, 1000);
    reading(m, -10, 0, 2000);                       /* no fix: logged, no position */
    {
        char t[FOX_LINE];

        fox_card_line(&m->out, t, fox_csv_mark(t, fox_log_mark(&m->log, 41714000, -72727000, 135, 0, 0, 2500)));
    }
    fox_card_poll(3000);
    CHECK_EQ(file("FOX0001.CSV"), -1);
    fox_card_status(&m->out, &st);
    CHECK_EQ(st.waiting, 4);
    CHECK_EQ(st.name[0], 0);
    fox_card_poll(5000);
    CHECK(file("FOX0001.CSV") > 0);
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 3);
    CHECK_EQ(k, 1);
    CHECK_EQ(db, -30);
    file("FOX0001.CSV");               /* again: lines_in cut it up */
    CHECK(has("S,2026-12-16T14:46:02Z,2.0,,,-10,,0,255,\r\n"));
    fox_card_status(&m->out, &st);
    CHECK_STR(st.name, "FOX0001.CSV");
    CHECK_EQ(st.written, 4);
    CHECK_EQ(st.waiting, 0);
    CHECK_EQ(st.lost, 0);

    /* more: appended to the same file at the next flush */
    for (uint32_t t = 6000; t < 11000; t += 1000)
        reading(m, -5, 1, t);
    fox_card_poll(9000);                            /* 4 s after the last write: not yet */
    file("FOX0001.CSV");
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 3);
    fox_card_poll(10000);
    file("FOX0001.CSV");
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 8);

    /* half a buffer: written at once, not waiting for the time */
    for (uint32_t t = 11000; t < 11000 + 20 * 1000; t += 1000)
        reading(m, 1, 1, t);
    fox_card_poll(11000);
    file("FOX0001.CSV");
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 28);

    /* CLEAR between two readings: the first to the old file, the second to FOX0002 */
    reading(m, 7, 1, 40000);
    fox_card_new(&m->out);
    reading(m, 9, 1, 41000);
    fox_card_poll(50000);
    file("FOX0001.CSV");
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 29);
    CHECK(file("FOX0002.CSV") > 0);
    CHECK_EQ(lines_in(&r, &k, &db), 1);
    CHECK_EQ(r, 1);
    CHECK_EQ(db, 9);
    fox_card_status(&m->out, &st);
    CHECK_STR(st.name, "FOX0002.CSV");
    CHECK_EQ(st.lost, 0);

    /* a half full: the line counted lost, nothing written over */
    {
        char t[FOX_LINE];
        int n = 0;

        memset(t, 'x', sizeof t);
        t[FOX_LINE - 2] = '\r';
        t[FOX_LINE - 1] = '\n';
        while (n + FOX_LINE <= FOX_OUT) {
            fox_card_line(&m->out, t, FOX_LINE);
            n += FOX_LINE;
        }
        fox_card_status(&m->out, &st);
        CHECK_EQ(st.lost, 0);
        fox_card_line(&m->out, t, FOX_LINE);
        fox_card_status(&m->out, &st);
        CHECK_EQ(st.lost, 1);
        /* those lines are not ours: written as they are, emptied */
        fox_card_poll(60000);
        fox_card_status(&m->out, &st);
        CHECK_EQ(st.waiting, 0);
    }

    /* closed with lines waiting: the block kept until they are written */
    reading(m, 12, 1, 61000);
    fox_mem_give(m);
    CHECK_EQ(host_heap_used, used0 + sizeof *m);
    /* a page opened meanwhile waits, nothing taken */
    CHECK(fox_mem_take(&why) == 0);
    CHECK_EQ(why, FOX_MEM_WAIT);
    CHECK_EQ(host_heap_used, used0 + sizeof *m);
    fox_card_poll(61001);                           /* written at once, not after FOX_FLUSH_MS */
    CHECK_EQ(host_heap_used, used0);
    file("FOX0002.CSV");
    CHECK(has(",12,,0,255,\r\n"));

    /* a new page: a new file, the next number */
    m = fox_mem_take(&why);
    CHECK(m != 0);
    reading(m, 3, 1, 70000);
    fox_card_poll(80000);
    CHECK(file("FOX0003.CSV") > 0);
    /* closed with nothing waiting: given back at once */
    fox_mem_give(m);
    CHECK_EQ(host_heap_used, used0);

    /* a file of ours put there by hand: the number after the highest */
    {
        uint32_t d, size;

        CHECK_EQ(fat_find_in(ic705_dir, FOX_DIR, 1, &d, &size), 0);
        CHECK_EQ(fat_write(d, "FOX0041.CSV", zeros, 512, 0x5B87, 0), 0);
        CHECK_EQ(fat_write(d, "NOTES.TXT", zeros, 512, 0x5B87, 0), 0);
    }
    m = fox_mem_take(&why);
    reading(m, 3, 1, 90000);
    fox_card_poll(100000);
    CHECK(file("FOX0042.CSV") > 0);

    /* the card taken out: lines counted lost, said; given back on close */
    ic705_dir = 0;
    reading(m, 4, 1, 101000);
    fox_card_poll(110000);
    fox_card_status(&m->out, &st);
    CHECK_EQ(st.lost, 1);
    CHECK_EQ(st.error, E_NOCARD);
    reading(m, 4, 1, 111000);
    fox_mem_give(m);
    fox_card_poll(111001);
    CHECK_EQ(host_heap_used, used0);

    /* no room in the heap: refused, nothing taken, the hook never reached */
    {
        void *f = pvPortMalloc(xPortGetFreeHeapSize() - (sizeof(struct fox_mem) + HEAP_MARGIN - 1));

        CHECK(f != 0);
        m = fox_mem_take(&why);
        CHECK(m == 0);
        CHECK_EQ(why, FOX_MEM_NONE);
        CHECK_EQ(host_heap_full, 0);
        vPortFree(f);
        m = fox_mem_take(&why);                     /* the room back: taken */
        CHECK(m != 0);
        fox_mem_give(m);
        CHECK_EQ(host_heap_used, used0);
    }
    /* opened and closed many times: nothing kept */
    for (int i = 0; i < 50; i++) {
        m = fox_mem_take(&why);
        CHECK(m != 0);
        fox_mem_give(m);
    }
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);

    /* \SHACKBOX\LOGS\FOX made (sd_paths.h): the next track goes there, its
     * number after the highest in either folder (FOX0042 in \IC-705\FOX) */
    {
        uint32_t home, logs, fox, d, cl, size;

        CHECK_EQ(fat_find_in(0, SDP_OLD_HOME, 1, &ic705_dir, &size), 0);    /* the card back */
        CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
        CHECK_EQ(fat_mkdir(home, SDP_D_LOGS, 0x5B87, 0, &logs), 0);
        CHECK_EQ(fat_mkdir(logs, SDP_D_FOX, 0x5B87, 0, &fox), 0);
        dir = 0;                                    /* looked up again, as after a start */
        m = fox_mem_take(&why);
        CHECK(m != 0);
        reading(m, 6, 1, 200000);
        fox_card_poll(210000);
        CHECK_EQ(fat_find_in(fox, "FOX0043.CSV", 0, &cl, &size), 0);
        CHECK(size > 0);
        CHECK_EQ(fat_find_in(ic705_dir, FOX_DIR, 1, &d, &size), 0);
        CHECK_EQ(fat_find_in(d, "FOX0043.CSV", 0, &cl, &size), E_NOFILE);
        fox_card_status(&m->out, &st);
        CHECK_STR(st.name, "FOX0043.CSV");
        fox_mem_give(m);
        fox_card_poll(210001);
        CHECK_EQ(host_heap_used, used0);
    }

    return check_done("test_fox_card");
}
