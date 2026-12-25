/* acars_rx.c on a FAT16 card image in RAM, and its task on the host:
 *
 * - a message heard is queued and appended (the remote task's poll) to
 *   \SHACKBOX\ACARS\ACARS.TXT; past ACARS_FILE_MAX the file becomes
 *   ACARS1.TXT (an older ACARS1.TXT replaced), so the card holds two at
 *   most; SAVE off writes nothing; a full queue and no card are counted
 *   as lost, never kept waiting;
 * - the page's block from the heap: taken when the page starts the
 *   decoder, given back with the task's stack when it stops, the feed let
 *   go; not the room: refused, nothing taken;
 * - the whole receive path with shackbox-modes' decoder (the host build of
 *   libshackbox_modes.a, src/Makefile's SBX_MODES_HOST_LIB): ACARS blocks
 *   made here as 2400 bit/s MSK at the feed's 16 kHz (from the format: 1200
 *   and 2400 Hz tones, a bit equal to the one before at 2400, 7-bit ASCII
 *   with odd parity LSB first, CRC-16 0x8408 reflected from 0 as the BCS),
 *   through the ring, the 16 to 12 kHz filter, the decoder and the list:
 *   registration, flight, label, text and the position read back; a wrong
 *   BCS marked failed. And the decoder's time per second of audio, here.
 *
 * Registrations N0.. (no aircraft can have one) and flights XX.. are made
 * up. Without the host library the path's checks do not run and the test
 * says so. */
double sin(double x);                   /* libm (-lm); math.h would bring the C library's string.h */
#define M_PI 3.14159265358979323846
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
/* app/sstv_pic.c (the 16 to 12 kHz filter): built beside it (src/Makefile) */
#include "../app/page_mem.c"
#include "../apps/acars/acars_msg.c"
#include "../apps/acars/acars_rx.c"

struct gps_state gps;
static struct kit_rx radio = { .up = 1 };
static void (*taker)(int16_t);

int kit_rx_get(int rx, struct kit_rx *out) { *out = radio; return rx ? -1 : 0; }
int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    taker = take;
    return 0;
}

#ifdef ACARS_NO_LIB
int sbx_acars_init(int rate_hz) { return rate_hz == 12000 ? 0 : -1; }
void sbx_acars_push(const int16_t *x, int n) {}
int sbx_acars_state(void) { return 0; }
void sbx_acars_flush(void) {}
void sbx_acars_counts(struct sbx_acars_counts *out) { memset(out, 0, sizeof *out); }
int sbx_acars_take(struct sbx_acars_msg *m, char *text, int cap) { return 0; }
#endif

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t got[ACARS_FILE_MAX + 4096] __attribute__((aligned(4)));
static uint32_t acars_dir;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f ac.img; mkfs.vfat -C -F 16 ac.img 16384 >/dev/null") || !(fp = fopen("ac.img", "rb"))) {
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
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_ACARS, &acars_dir), 0);
}

/* file @name in \SHACKBOX\ACARS into got[], NUL-ended; its size, -1 none */
static int file(const char *name)
{
    uint32_t cl, size;

    if (fat_find_in(acars_dir, name, 0, &cl, &size))
        return -1;
    if (size >= sizeof got)
        return -2;
    CHECK_EQ(fat_load(cl, size, got, sizeof got - 1), 0);
    got[size] = 0;
    return (int)size;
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

static int has(const char *s)
{
    return find((const char *)got, s) != 0;
}

static int count(const char *s)
{
    int k = 0;

    for (const char *p = (const char *)got; (p = find(p, s)) != 0; p++)
        k++;
    return k;
}

static void heard(const char *reg, const char *flight, const char *text, int bcs_ok)
{
    struct sbx_acars_msg m;

    memset(&m, 0, sizeof m);
    strcpy(m.reg, reg);
    strcpy(m.flight, flight);
    m.mode = '2';
    m.label[0] = 'H';
    m.label[1] = '1';
    m.block_id = '3';
    m.bcs_ok = (uint8_t)bcs_ok;
    m.complete = 1;
    m.text_len = (uint16_t)strlen(text);
    acars_rx_heard(&m, text, 131550000);
}

static void test_card(void)
{
    struct acars_rx_status s;
    static char text[ACARS_TEXT + 1];
    uint32_t d, sz;
    int n;

    make_card();
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 17;
    gps.hh = 15;
    gps.mm = 4;

    /* heard (no page open: no list), appended by the poll */
    heard("N0SBX1", "XX1234", "M01AXX1234FIRST", 1);
    heard("N0SBX2", "XX0077", "M02AXX0077SECOND", 0);
    CHECK_EQ(file(ACARS_FILE), -1);     /* nothing before the poll */
    acars_rx_poll();
    CHECK(file(ACARS_FILE) > 0);
    CHECK(has("2026-12-17 15:04:00 UTC 131.550 MHz N0SBX1 XX1234 H1 block 3 mode 2 BCS ok\r\nM01AXX1234FIRST\r\n\r\n"));
    CHECK(has("N0SBX2 XX0077 H1 block 3 mode 2 BCS FAILED\r\nM02AXX0077SECOND\r\n\r\n"));
    acars_rx_status(&s);
    CHECK_EQ(s.written, 2);
    CHECK_EQ(s.card_lost, 0);
    CHECK_EQ(s.error, 0);
    CHECK_EQ(fat_find_in(ic705_dir, ACARS_DIR, 1, &d, &sz), E_NOFILE);    /* the old place not made */

    /* appended, not replaced */
    heard("N0SBX3", "XX0510", "M03AXX0510THIRD", 1);
    acars_rx_poll();
    file(ACARS_FILE);
    CHECK(has("FIRST") && has("SECOND") && has("THIRD"));
    acars_rx_poll();                    /* nothing waiting: nothing written */
    acars_rx_status(&s);
    CHECK_EQ(s.written, 3);

    /* full: ACARS.TXT becomes ACARS1.TXT, the new record a new ACARS.TXT */
    memset(got, 'x', ACARS_FILE_MAX - 50);
    CHECK_EQ(fat_write(acars_dir, ACARS_FILE, got, ACARS_FILE_MAX - 50, 0x5D91, 0), 0);
    heard("N0SBX4", "XX2001", "M04AXX2001FOURTH", 1);
    acars_rx_poll();
    CHECK_EQ(file(ACARS_FILE_OLD), (int)(ACARS_FILE_MAX - 50));
    n = file(ACARS_FILE);
    CHECK(n > 0 && n < 400);
    CHECK(has("FOURTH") && !has("xxxx"));
    /* and again: the older ACARS1.TXT replaced, two files at most */
    memset(got, 'y', ACARS_FILE_MAX);
    CHECK_EQ(fat_write(acars_dir, ACARS_FILE, got, ACARS_FILE_MAX, 0x5D91, 0), 0);
    heard("N0SBX5", "XX0042", "M05AXX0042FIFTH", 1);
    acars_rx_poll();
    CHECK_EQ(file(ACARS_FILE_OLD), (int)ACARS_FILE_MAX);
    CHECK(got[0] == 'y');
    file(ACARS_FILE);
    CHECK(has("FIFTH") && !has("FOURTH"));

    /* SAVE off: nothing queued or written */
    acars_rx_save(0);
    heard("N0SBX6", "XX0001", "M06AXX0001NOTSAVED", 1);
    acars_rx_poll();
    file(ACARS_FILE);
    CHECK(!has("NOTSAVED"));
    acars_rx_save(1);

    /* the queue full (the card not polled): the rest counted lost */
    memset(text, 'Z', ACARS_TEXT);
    text[ACARS_TEXT] = 0;
    acars_rx_status(&s);
    n = (int)s.card_lost;
    for (int i = 0; i < 4; i++)
        heard("N0SBX7", "XX0002", text, 1);
    acars_rx_status(&s);
    CHECK(s.card_lost >= (uint32_t)n + 2);
    acars_rx_poll();
    file(ACARS_FILE);
    CHECK(count("N0SBX7") == 4 - (int)(s.card_lost - (uint32_t)n));

    /* no card: counted lost, the error said, not kept for later */
    ic705_dir = 0;
    heard("N0SBX8", "XX0003", "M08AXX0003NOCARD", 1);
    acars_rx_poll();
    acars_rx_status(&s);
    CHECK_EQ(s.error, E_NOCARD);
    CHECK_EQ(queued, 0);
    CHECK_EQ(cur, 0);
}

/* ---- the page's block and the task ---- */

static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

static void test_block(void)
{
    struct acars_rx_status s;
    size_t used = host_heap_used;
    int blocks = host_heap_blocks, made = host_tasks_made;
    void *f;

    CHECK_EQ(acars_rx_want(1), 0);
    CHECK(host_heap_used > used + sizeof(struct acars_blk));
    CHECK(ring != 0);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK(taker == acars_rx_sample);
    acars_rx_status(&s);
    CHECK(s.run && !s.bad && !s.no_mem);
    CHECK_EQ(s.n, 0);
    acars_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK(taker == 0);
    CHECK_EQ(ring, 0);
    CHECK_EQ(cur, 0);
    CHECK_EQ(host_heap_used, used);     /* the block and the stack given back */
    CHECK_EQ(host_heap_blocks, blocks);
    acars_rx_sample(1000);              /* no block: the sample goes nowhere */

    /* off and on again before the task saw it: the same task goes on */
    acars_rx_want(1);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    acars_rx_want(0);
    acars_rx_want(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    CHECK(taker == acars_rx_sample);
    acars_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(host_heap_used, used);

    /* not the room: refused, said, nothing taken, the hook never reached */
    f = fill_to(sizeof(struct acars_blk) + HEAP_MARGIN - 1);
    made = host_tasks_made;
    CHECK_EQ(acars_rx_want(1), -1);
    acars_rx_status(&s);
    CHECK(s.no_mem);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK(taker == 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(acars_rx_want(1), 0);
    acars_rx_status(&s);
    CHECK(!s.no_mem);
    acars_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(host_heap_used, used);
}

#ifndef ACARS_NO_LIB
/* ---- ACARS audio at @rate, made here from the format ---- */

static int16_t *audio;
static int alen, acap, last_bit = 1, rate;
static double ph;
static uint32_t bit_no, sample_no;      /* the bit clock: bits sent, samples made */

static void put_sample(double v)
{
    if (alen < acap)
        audio[alen++] = (int16_t)v;
    sample_no++;
}

static void silence(int n)
{
    for (int i = 0; i < n; i++)
        put_sample(0);
    sample_no = bit_no = 0;             /* the bit clock starts again after it */
}

/* a bit at 2400 bit/s: its samples, phase going on */
static void send_bit(int b)
{
    double f = b == last_bit ? 2400.0 : 1200.0;

    last_bit = b;
    bit_no++;
    while ((uint64_t)sample_no * 2400 < (uint64_t)bit_no * (uint64_t)rate) {
        put_sample(7000.0 * sin(ph));
        ph += 2.0 * M_PI * f / rate;
    }
}

static void send_char(uint8_t c)
{
    for (int k = 0; k < 8; k++)
        send_bit(c >> k & 1);
}

static uint8_t par(uint8_t c)
{
    int ones = 0;

    for (int k = 0; k < 7; k++)
        ones += c >> k & 1;
    return (uint8_t)((c & 0x7f) | (ones % 2 == 0 ? 0x80 : 0));
}

static uint16_t bcs(const uint8_t *d, int n)
{
    uint16_t c = 0;

    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return c;
}

/* a block: mode, address, ack, label, block id, STX, @text, ETX */
static void block(const char *head, const char *text, int bad)
{
    static const uint8_t sync[5] = { '+', '*', 0x16, 0x16, 0x01 };
    uint8_t raw[300];
    int n = 0;
    uint16_t c;

    for (const char *p = head; *p; p++)
        raw[n++] = par((uint8_t)*p);
    raw[n++] = par(0x02);
    for (const char *p = text; *p; p++)
        raw[n++] = par((uint8_t)*p);
    raw[n++] = par(0x03);
    c = bcs(raw, n) ^ (bad ? 0x4000 : 0);
    silence(rate / 20);
    for (int i = 0; i < 16; i++)
        send_char(0xff);
    for (int i = 0; i < 5; i++)
        send_char(par(sync[i]));
    for (int i = 0; i < n; i++)
        send_char(raw[i]);
    send_char((uint8_t)(c & 0xff));
    send_char((uint8_t)(c >> 8));
    send_char(par(0x7f));
    send_char(0xff);
    silence(rate / 20);
}

static void make_audio(int r, int16_t *to, int cap)
{
    audio = to;
    acap = cap;
    alen = 0;
    rate = r;
    ph = 0;
    last_bit = 1;
    bit_no = sample_no = 0;
}

static int16_t feed[16000 * 4];

/* the path: the feed at 16 kHz, 20 ms and a turn of the task at a time */
static void test_path(void)
{
    struct acars_rx_status s;
    struct acars_entry e;
    static char text[ACARS_TEXT + 1];
    size_t used = host_heap_used;
    int i;

    make_audio(16000, feed, (int)(sizeof feed / sizeof feed[0]));
    block("2.N0SBX1\x15H13", "M01AXX1234POSN43312W123174,350", 0);
    block("2.N0SBX2\x15H14", "M02AXX0077WRONG CHECK", 1);
    silence(16000 / 2);
    CHECK(alen < (int)(sizeof feed / sizeof feed[0]));

    ic705_dir = 0;
    CHECK_EQ(acars_rx_want(1), 0);
    CHECK_EQ(host_tasks_run(2), 1);
    for (i = 0; i + 320 <= alen; i += 320) {
        for (int k = 0; k < 320; k++)
            acars_rx_sample(feed[i + k]);
        host_tasks_run(1);
    }
    host_tasks_run(2);
    acars_rx_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.lost, 0);
    CHECK_EQ(s.counts.good, 1);
    CHECK_EQ(s.counts.failed, 1);
    CHECK_EQ(acars_rx_get(1, &e, text, sizeof text), 0);   /* the older */
    CHECK_STR(e.reg, "N0SBX1");
    CHECK_STR(e.flight, "XX1234");
    CHECK_STR(e.label, "H1");
    CHECK_EQ(e.block_id, '3');
    CHECK(e.bcs_ok && e.complete);
    CHECK_STR(text, "M01AXX1234POSN43312W123174,350");
    CHECK(e.has_pos);
    CHECK_EQ(e.lat_mdeg, 43312);
    CHECK_EQ(e.lon_mdeg, -123174);
    CHECK(!strncmp(text + e.pos_at, "N43312W123174", 13));
    CHECK_EQ(e.hz, radio.hz);
    CHECK_EQ(acars_rx_get(0, &e, text, sizeof text), 0);   /* the newest */
    CHECK_STR(e.reg, "N0SBX2");
    CHECK(!e.bcs_ok);                   /* a wrong BCS: kept, marked failed, never as good */
    CHECK_STR(text, "M02AXX0077WRONG CHECK");
    CHECK_EQ(acars_rx_get(2, &e, 0, 0), -1);
    acars_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(acars_rx_get(0, &e, 0, 0), -1);   /* the list went with the block */
    CHECK_EQ(host_heap_used, used);
}

/* the decoder's time for a second of 12 kHz audio, here (not the ARM's) */
static void test_time(void)
{
    static int16_t a[12000 * 10];
    struct sbx_acars_msg m;
    static char text[ACARS_TEXT + 1];
    struct timespec t0, t1;
    char t[80];
    int k = 0, sent = 0;
    double us = 0;

    make_audio(12000, a, (int)(sizeof a / sizeof a[0]));
    while (alen < acap - 12000) {       /* each its own number: the same block again is a repeat */
        format(t, sizeof t, "M%02dAXX1234POSN43312W123174,350 A LONGER TEXT FOR THE TIMING", sent++ % 100);
        block("2.N0SBX1\x15H13", t, 0);
    }
    for (int i = alen; i < acap; i++)
        a[i] = (int16_t)((rand() & 1023) - 512);    /* noise to the end */
    CHECK_EQ(sbx_acars_init(12000), 0);
    for (int i = 0; i + 240 <= acap; i += 240) {
        clock_gettime(CLOCK_MONOTONIC, &t0);
        sbx_acars_push(a + i, 240);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        us += ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / 1e3;
        while (sbx_acars_take(&m, text, sizeof text) == 1)
            k += m.bcs_ok;
    }
    CHECK_EQ(k, sent);
    us /= 10;
    printf("acars_rx: the decoder took %.0f us per second of 12 kHz audio on this host (%d blocks decoded)\n", us, k);
}
#endif

int main(void)
{
    radio.hz = 131550000;
    radio.mode = KIT_AM;
    test_card();
    test_block();
#ifdef ACARS_NO_LIB
    printf("acars_rx: no host libshackbox_modes.a (SBX_MODES_HOST_LIB): the decoder's path NOT tested\n");
#else
    test_path();
    test_time();
#endif
    return check_done("acars_rx");
}
