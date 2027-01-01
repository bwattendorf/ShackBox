/* A line of a list on the card changed or added (app/csv_edit.c), on a
 * FAT16 card image in RAM: added at the end with and without a line end
 * there, in a file made for it, in the place of a line, in a file longer
 * than every buffer; the list before it kept as .OLD; and the power gone
 * after each of the writes in turn: the list read after the next start is
 * the old one or the new one, whole, every time. Made-up data. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "../fs/fat.c"
#include "../app/csv_edit.c"

static uint8_t image[16 << 20], kept[16 << 20];
char *strstr(const char *h, const char *n);     /* the host's own */
static struct csv_edit e;
static uint8_t back[128 * 1024] __attribute__((aligned(4)));
static uint8_t big[64 * 1024] __attribute__((aligned(4)));

static void make_card(void)
{
    FILE *fp;

    if (system("rm -f csv_edit.img; mkfs.vfat -C -F 16 csv_edit.img 16384 >/dev/null") ||
        !(fp = fopen("csv_edit.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
}

static void put_file(const char *name, const void *t, int n)
{
    CHECK_EQ(fat_done(fat_write(0, name, t, (uint32_t)n, DATE, 0)), 0);
}

/* @name whole into back[], a 0 after it: its length, -1 none */
static int read_back(const char *name)
{
    uint32_t cluster, size;

    if (fat_find_in(0, name, 0, &cluster, &size))
        return -1;
    CHECK(size < sizeof back - 512);
    if (size)
        CHECK_EQ(fat_load(cluster, size, back, sizeof back), 0);
    back[size] = 0;
    return (int)size;
}

static int edit(uint32_t target, const char *head, const char *text)
{
    int r = csv_edit_begin(&e, 0, "LIST.CSV", "LIST.TMP", "LIST.OLD", target, head, text);

    while (!r && (r = csv_edit_step(&e, 3)) == 1)
        r = 0;
    return r;
}

static void test_edits(void)
{
    static const char three[] __attribute__((aligned(4))) = "A,B\r\n1,one\r\n2,two\r\n3,three";

    make_card();
    CHECK_EQ(edit(0, "A,B", "1,one"), 0);               /* no list yet: made, with its header */
    CHECK_EQ(read_back("LIST.CSV"), 12);
    CHECK_STR((char *)back, "A,B\r\n1,one\r\n");
    CHECK_EQ(read_back("LIST.OLD"), -1);

    put_file("LIST.CSV", three, sizeof three - 1);
    CHECK_EQ(edit(0, "A,B", "4,four"), 0);              /* the last line had no end: given one */
    read_back("LIST.CSV");
    CHECK_STR((char *)back, "A,B\r\n1,one\r\n2,two\r\n3,three\r\n4,four\r\n");
    read_back("LIST.OLD");                              /* the one before, as it was */
    CHECK_STR((char *)back, three);
    CHECK_EQ(read_back("LIST.TMP"), -1);

    CHECK_EQ(edit(3, 0, "2,deux"), 0);                  /* a line in the middle */
    read_back("LIST.CSV");
    CHECK_STR((char *)back, "A,B\r\n1,one\r\n2,deux\r\n3,three\r\n4,four\r\n");

    put_file("LIST.CSV", three, sizeof three - 1);
    CHECK_EQ(edit(4, 0, "3,trois"), 0);                 /* the last, which has no end */
    read_back("LIST.CSV");
    CHECK_STR((char *)back, "A,B\r\n1,one\r\n2,two\r\n3,trois\r\n");

    CHECK(edit(9, 0, "9,none") < 0);                    /* no such line: the list as it was */
    read_back("LIST.CSV");
    CHECK_STR((char *)back, "A,B\r\n1,one\r\n2,two\r\n3,trois\r\n");
    CHECK_EQ(read_back("LIST.TMP"), -1);
}

static int long_list(void)
{
    int n = format((char *)big, sizeof big, "A,B\n");

    for (int i = 1; i < 900; i++)
        n += format((char *)big + n, (int)sizeof big - n, "%d,a line of some length, number %d\n", i, i);
    return n;
}

static void test_long(void)
{
    int n = long_list(), at;
    char *p;

    make_card();
    put_file("LIST.CSV", big, n);
    CHECK_EQ(edit(500, 0, "here"), 0);
    at = read_back("LIST.CSV");
    p = strstr((char *)big, "499,a line");
    CHECK(p != 0);
    if (!p)
        return;
    CHECK(!memcmp(back, big, (size_t)(p - (char *)big)));       /* before it, byte for byte */
    CHECK(!memcmp(back + (p - (char *)big), "here\r\n", 6));
    p = strchr(p, '\n') + 1;
    CHECK_EQ(strlen(p), strlen(strstr((char *)back, "here") + 6));
    CHECK(!strcmp(p, strstr((char *)back, "here") + 6));        /* and after it */
    CHECK(at > 0);
}

/* the power gone after each write in turn, then the next start */
static void test_cut(void)
{
    static char was[64 * 1024], will[64 * 1024];
    int n = 4096, cuts = 0, news = 0, adopted = 0;
    long writes;

    long_list();
    make_card();
    put_file("LIST.CSV", big, n);
    put_file("LIST.OLD", "older\n\0", 6);
    memcpy(kept, image, sizeof image);
    read_back("LIST.CSV");
    strcpy(was, (char *)back);
    host_card_writes();
    CHECK_EQ(edit(7, 0, "the new line"), 0);
    writes = host_card_writes();
    read_back("LIST.CSV");
    strcpy(will, (char *)back);
    CHECK(strcmp(was, will) != 0);
    CHECK(writes > 8);
    for (long w = 0; w <= writes; w++) {
        memcpy(image, kept, sizeof image);
        host_card(image, sizeof image);
        CHECK_EQ(fat_mount(), 0);
        host_card_cut_after(w);
        edit(7, 0, "the new line");
        host_card(image, sizeof image);                 /* on again */
        CHECK_EQ(fat_mount(), 0);
        adopted += read_back("LIST.CSV") < 0;
        csv_edit_recover(0, "LIST.CSV", "LIST.TMP");
        CHECK(read_back("LIST.CSV") > 0);
        news += !strcmp((char *)back, will);
        CHECK(!strcmp((char *)back, was) || !strcmp((char *)back, will));
        CHECK_EQ(read_back("LIST.TMP"), -1);            /* nothing half written left to be taken later */
        cuts++;
    }
    CHECK_EQ(cuts, writes + 1);
    CHECK(news >= 1 && news < cuts);
    CHECK(adopted >= 1);                                /* the cut between the two renames was met */
}

/* a card that will not write: said, the list as it was */
static void test_refused(void)
{
    make_card();
    put_file("LIST.CSV", "A\n1\n\0\0\0", 4);
    host_card_all_write_fail(1);
    CHECK(edit(0, 0, "2") < 0);
    host_card_all_write_fail(0);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(read_back("LIST.CSV"), 4);
    CHECK_STR((char *)back, "A\n1\n");
}

int main(void)
{
    test_edits();
    test_long();
    test_cut();
    test_refused();
    return check_done("test_csv_edit");
}
