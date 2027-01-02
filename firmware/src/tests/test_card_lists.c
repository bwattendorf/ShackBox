/* The LISTS page's look at the card (app/card_lists.c, #304), on a made-up
 * card: what is there, its entries and date; a card pulled out, one that
 * fails, no memory, the page closed half way: the memory always given back. */
#include <stdio.h>
#include "rtos.h"
#include "../app/page_mem.c"
#include "../app/card_lists.c"

static struct { const char *text; uint32_t size, stamp; } file[SDF_FILES];
static int pulled, bad = -1, scans, polls;

int sdp_file_dir(int f, uint32_t *dir) { *dir = (uint32_t)f; return pulled ? E_NOCARD : 0; }
const char *sdp_file_name(int f) { (void)f; return "X"; }
int fat_find_stamp(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size, uint32_t *stamp)
{
    (void)name; (void)want_dir;
    if (!file[dir].text)
        return E_NOFILE;
    *cluster = dir;
    *size = file[dir].size;
    *stamp = file[dir].stamp;
    return 0;
}
void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size) { r->first = cluster; r->size = size; }
int fat_read_at(struct fat_reader *r, uint32_t o, uint8_t *dest, uint32_t n)
{
    if (pulled)
        return E_NOCARD;
    if ((int)r->first == bad)
        return E_CHAIN;
    if (o % 512 || o + n > r->size)
        return E_TOOBIG;
    memcpy(dest, file[r->first].text + o, n);
    return 0;
}
int sdp_each(int k, void (*fn)(const char *, uint32_t, int, void *), void *ctx)
{
    CHECK_EQ(k, SDP_SCAN);
    for (int i = 0; i < scans; i++)
        fn("AIR.CSV", 10, 0, ctx);
    fn("STATE.TXT", 10, 0, ctx);
    fn("OLD.CSV", 0, 1, ctx);           /* a folder */
    return 0;
}

static void put(int f, const char *t, uint32_t stamp)
{
    file[f].text = t;
    file[f].size = (uint32_t)strlen(t);
    file[f].stamp = stamp;
}

static uint32_t count(const char *t, uint32_t part)
{
    struct cl_count c = { 0 };
    uint32_t n = (uint32_t)strlen(t);

    for (uint32_t i = 0; i < n; i += part)
        cl_count_feed(&c, (const uint8_t *)t + i, n - i < part ? n - i : part);
    cl_count_end(&c);
    return c.entries;
}

static int go(void)
{
    card_lists_ask();
    for (polls = 0; card_lists_state() == CLS_BUSY && polls < 1000; polls++)
        card_lists_poll();
    return card_lists_state();
}

int main(void)
{
    static char big[40000];
    struct card_lists a;
    int n = 0;

    for (uint32_t part = 1; part < 40; part += 6) {
        CHECK_EQ(count("", part), 0);
        CHECK_EQ(count("Name,Frequency\r\nA,146.52\r\nB,147.0", part), 2);
        CHECK_EQ(count("# made 2027\n\n  \r\nA,146.52\n#B,1\nNODIGITS,x\n", part), 2);
        CHECK_EQ(count("XRF757,host.example\n", part), 1);      /* no heading */
    }

    strcpy(big, "Call,Output\n");
    for (n = 0; strlen(big) < sizeof big - 40; n++)
        sprintf(big + strlen(big), "T%d,%d.5\n", n, 440 + n % 9);
    put(SDF_REPEATER, big, 0x12345678);
    put(SDF_SCANNER, "Name,MHz\nA,146.5\n", 5);
    put(SDF_DVDIR, "1\n2\n3\n", 7);
    put(SDF_REFL, "", 9);
    scans = 3;
    CHECK_EQ(go(), CLS_DONE);
    CHECK(polls > 8);                   /* not all at one turn */
    CHECK_EQ(card_lists_take(&a), 0);
    CHECK_EQ(card_lists_take(&a), -1);
    CHECK_EQ(a.l[CL_REPEATER].state, CLF_OK);
    CHECK_EQ(a.l[CL_REPEATER].entries, n);
    CHECK_EQ(a.l[CL_REPEATER].stamp, 0x12345678);
    CHECK_EQ(a.l[CL_REPEATER].size, strlen(big));
    CHECK_EQ(a.l[CL_SCANNER].entries, 1);
    CHECK_EQ(a.l[CL_DSTAR].state, CLF_NONE);
    CHECK_EQ(a.l[CL_DVDIR].state, CLF_OK);
    CHECK_EQ(a.l[CL_DVDIR].counted, 0);
    CHECK_EQ(a.l[CL_REFLECT].state, CLF_OK);
    CHECK_EQ(a.l[CL_REFLECT].counted, 1);
    CHECK_EQ(a.l[CL_REFLECT].entries, 0);
    CHECK_EQ(a.scan_more, 3);
    CHECK_EQ(host_heap_blocks, 0);

    bad = SDF_REPEATER;                 /* one list fails: the others are read */
    CHECK_EQ(go(), CLS_DONE);
    CHECK_EQ(card_lists_take(&a), 0);
    CHECK_EQ(a.l[CL_REPEATER].state, CLF_ERROR);
    CHECK_EQ(a.l[CL_SCANNER].entries, 1);
    bad = -1;

    pulled = 1;
    CHECK_EQ(go(), CLS_NOCARD);
    CHECK_EQ(host_heap_blocks, 0);
    pulled = 0;
    card_lists_ask();                   /* pulled out while a list is read */
    card_lists_poll();
    card_lists_poll();
    pulled = 1;
    card_lists_poll();
    CHECK_EQ(card_lists_state(), CLS_NOCARD);
    CHECK_EQ(host_heap_blocks, 0);
    pulled = 0;

    card_lists_ask();                   /* closed half way */
    card_lists_poll();
    card_lists_cancel();
    card_lists_poll();
    CHECK_EQ(card_lists_state(), CLS_IDLE);
    CHECK_EQ(host_heap_blocks, 0);
    CHECK_EQ(go(), CLS_DONE);           /* and with an answer not taken */
    card_lists_cancel();
    CHECK_EQ(host_heap_blocks, 0);
    return check_done("test_card_lists");
}
