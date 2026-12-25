/* pocsag_rx.c on a FAT16 card image in RAM, and its task on the host:
 *
 * - the listener: set (and so every keying refused, voc_cmd.c) only once
 *   the block and the task are there, let go at once when the page closes;
 *   its samples go to the ring, none without a block;
 * - a page heard is kept, queued and appended (the remote task's poll) to
 *   \SHACKBOX\POCSAG\POCSAG.TXT; past POCSAG_FILE_MAX the file becomes
 *   POCSAG1.TXT (an older POCSAG1.TXT replaced); SAVE off writes nothing;
 *   the address filter keeps and saves only its pages, counting the rest;
 *   a full queue and no card are counted as lost, never kept waiting;
 * - the page's block from the heap: taken when the page starts the
 *   decoder, given back with the task's stack when it stops, after the
 *   card has had the pages still queued; not the room: refused, nothing
 *   taken, no listener;
 * - the whole receive path with shackbox-modes' decoder (the host build of
 *   libshackbox_modes.a, src/Makefile's SBX_MODES_HOST_LIB): pages made
 *   here from ITU-R M.584 (preamble, sync and idle codewords, BCH(31,21)
 *   with even parity, address and message codewords, 7-bit and BCD text
 *   least significant bit first) as FSK of +-4.5 kHz on the discriminator
 *   at 24 kHz (5 units a Hz), through the listener, the ring, the task, the
 *   decoder and the list: address, function, kind, bit rate and text read
 *   back; the filter; and the decoder's time per second, here.
 *
 * Addresses are made up (no network gave them out); calls N0CALL, K1ABC.
 * Without the host library the path's checks do not run and the test says
 * so. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/page_mem.c"
#include "../apps/pocsag/pocsag_msg.c"
#include "../apps/pocsag/pocsag_rx.c"

struct gps_state gps;
static uint32_t radio_hz;
int kit_rx_get(int rx, struct kit_rx *r)
{
    memset(r, 0, sizeof *r);
    r->hz = radio_hz;
    return rx == KIT_RX_MAIN ? 0 : -1;
}
static const struct dv_listen *listening;
static int listen_calls;

void voc_link_listen(const struct dv_listen *l)
{
    listening = l;
    listen_calls++;
}

#ifdef POCSAG_NO_LIB
int sbx_pocsag_init(int rate_hz, int baud) { return rate_hz == 24000 ? 0 : -1; }
void sbx_pocsag_push(const int16_t *x, int n) {}
void sbx_pocsag_flush(void) {}
int sbx_pocsag_read(struct sbx_pocsag_msg *out) { return 0; }
void sbx_pocsag_counts(struct sbx_pocsag_counts *out) { memset(out, 0, sizeof *out); }
#endif

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t got[POCSAG_FILE_MAX + 4096] __attribute__((aligned(4)));
static uint32_t pocsag_dir;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f pg.img; mkfs.vfat -C -F 16 pg.img 16384 >/dev/null") || !(fp = fopen("pg.img", "rb"))) {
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
    CHECK_EQ(sdp_new_dir(SDP_POCSAG, &pocsag_dir), 0);
}

/* file @name in \SHACKBOX\POCSAG into got[], NUL-ended; its size, -1 none */
static int file(const char *name)
{
    uint32_t cl, size;

    if (fat_find_in(pocsag_dir, name, 0, &cl, &size))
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

static void heard(uint32_t ric, int kind, const char *text)
{
    struct sbx_pocsag_msg m;

    memset(&m, 0, sizeof m);
    m.ric = ric;
    m.function = kind == 1 ? 0 : 3;
    m.kind = kind;
    m.baud = 1200;
    m.len = (int32_t)strlen(text);
    memcpy(m.text, text, (size_t)m.len);
    pocsag_rx_heard(&m, POCSAG_DAPNET_HZ);
}

static void test_card(void)
{
    struct pocsag_rx_status s;
    static char text[POCSAG_TEXT + 1];
    struct pocsag_entry e;
    uint32_t d, sz;
    int n;

    make_card();
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 17;
    gps.hh = 15;
    gps.mm = 4;
    gps.ss = 9;

    /* no page open: nothing kept, nothing queued */
    heard(1234565, 2, "N0CALL NOT OPEN");
    pocsag_rx_poll();
    CHECK_EQ(file(POCSAG_FILE), -1);

    CHECK_EQ(pocsag_rx_want(1), 0);
    host_tasks_run(1);
    heard(1234565, 2, "N0CALL FIRST");
    heard(208, 1, "555 0100");
    CHECK_EQ(file(POCSAG_FILE), -1);    /* nothing before the poll */
    pocsag_rx_poll();
    CHECK(file(POCSAG_FILE) > 0);
    CHECK(has("2026-12-17 15:04:09 UTC 439.987500 MHz RIC 1234565 function 3 ALPHA 1200 bit/s\r\nN0CALL FIRST\r\n\r\n"));
    CHECK(has("RIC 208 function 0 NUM 1200 bit/s\r\n555 0100\r\n\r\n"));
    CHECK(!has("NOT OPEN"));
    pocsag_rx_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.written, 2);
    CHECK_EQ(s.card_lost, 0);
    CHECK_EQ(s.error, 0);
    CHECK_EQ(pocsag_rx_get(0, &e, text, sizeof text), 0);       /* the newest first */
    CHECK_EQ(e.ric, 208);
    CHECK_STR(text, "555 0100");
    CHECK_EQ(pocsag_rx_get(1, &e, text, 5), 0);                 /* cut to the buffer */
    CHECK_STR(text, "N0CA");
    CHECK_EQ(pocsag_rx_get(2, &e, text, sizeof text), -1);
    CHECK_EQ(fat_find_in(ic705_dir, POCSAG_DIR, 1, &d, &sz), E_NOFILE);   /* the old place not made */

    /* the filter: only its address kept and saved, the rest counted */
    pocsag_rx_filter(208);
    heard(1234565, 2, "K1ABC FILTERED OUT");
    heard(208, 1, "555 0199");
    pocsag_rx_filter(POCSAG_RIC_MAX + 1);       /* not an address: ignored */
    pocsag_rx_status(&s);
    CHECK_EQ(s.ric, 208);
    CHECK_EQ(s.filtered, 1);
    CHECK_EQ(s.n, 3);
    pocsag_rx_filter(0);
    pocsag_rx_poll();
    file(POCSAG_FILE);
    CHECK(has("555 0199") && !has("FILTERED OUT"));

    /* full: POCSAG.TXT becomes POCSAG1.TXT, the new record a new POCSAG.TXT */
    memset(got, 'x', POCSAG_FILE_MAX - 50);
    CHECK_EQ(fat_write(pocsag_dir, POCSAG_FILE, got, POCSAG_FILE_MAX - 50, 0x5D91, 0), 0);
    heard(1234565, 2, "N0CALL FOURTH");
    pocsag_rx_poll();
    CHECK_EQ(file(POCSAG_FILE_OLD), (int)(POCSAG_FILE_MAX - 50));
    n = file(POCSAG_FILE);
    CHECK(n > 0 && n < 200);
    CHECK(has("FOURTH") && !has("xxxx"));
    /* and again: the older POCSAG1.TXT replaced, two files at most */
    memset(got, 'y', POCSAG_FILE_MAX);
    CHECK_EQ(fat_write(pocsag_dir, POCSAG_FILE, got, POCSAG_FILE_MAX, 0x5D91, 0), 0);
    heard(1234565, 2, "N0CALL FIFTH");
    pocsag_rx_poll();
    CHECK_EQ(file(POCSAG_FILE_OLD), (int)POCSAG_FILE_MAX);
    CHECK(got[0] == 'y');
    file(POCSAG_FILE);
    CHECK(has("FIFTH") && !has("FOURTH"));

    /* SAVE off: kept, not queued or written */
    pocsag_rx_save(0);
    heard(1234565, 2, "N0CALL NOTSAVED");
    pocsag_rx_poll();
    file(POCSAG_FILE);
    CHECK(!has("NOTSAVED"));
    pocsag_rx_save(1);

    /* the queue full (the card not polled): the rest counted lost */
    memset(text, 'Z', POCSAG_TEXT);
    text[POCSAG_TEXT] = 0;
    pocsag_rx_status(&s);
    n = (int)s.card_lost;
    for (int i = 0; i < 9; i++)
        heard(99001, 2, text);
    pocsag_rx_status(&s);
    CHECK(s.card_lost >= (uint32_t)n + 2);
    pocsag_rx_poll();
    file(POCSAG_FILE);
    CHECK_EQ(count("RIC 99001"), 9 - (int)(s.card_lost - (uint32_t)n));

    /* no card: counted lost, the error said, not kept for later */
    ic705_dir = 0;
    heard(1234565, 2, "N0CALL NOCARD");
    pocsag_rx_poll();
    pocsag_rx_status(&s);
    CHECK_EQ(s.error, E_NOCARD);
    CHECK_EQ(cur->queued, 0);
    CHECK_EQ(writing, 0);
    pocsag_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
}

/* ---- the page's block, the task and the listener ---- */

static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

static void test_block(void)
{
    struct pocsag_rx_status s;
    size_t used = host_heap_used;
    int blocks = host_heap_blocks, made = host_tasks_made;
    int16_t x[600];
    void *f;

    for (int i = 0; i < 600; i++)
        x[i] = (int16_t)(i * 37);
    listen_calls = 0;
    CHECK_EQ(pocsag_rx_want(1), 0);
    CHECK(host_heap_used > used + sizeof(struct pocsag_blk));
    CHECK(ring != 0);
    CHECK(listening != 0 && listening->rx_samples == pocsag_rx_samples);
    CHECK_STR(listening->name, "POCSAG");
    CHECK_EQ(host_tasks_run(2), 1);
    pocsag_rx_status(&s);
    CHECK(s.run && !s.bad && !s.no_mem);
    CHECK_EQ(s.n, 0);
    /* the listener's samples: to the ring, taken by the task */
    listening->rx_samples(x, 600);
    CHECK_EQ(ring_w, 600);
    CHECK_EQ(ring[599 % POCSAG_RING], x[599]);
    host_tasks_run(1);
    pocsag_rx_status(&s);
    CHECK_EQ(s.samples, 600);
    CHECK_EQ(s.lost, 0);
    /* too many at once (the task behind): the oldest dropped, counted */
    for (int i = 0; i < 16; i++)
        listening->rx_samples(x, 600);
    host_tasks_run(1);
    pocsag_rx_status(&s);
    CHECK(s.lost > 0);
    CHECK_EQ(s.lost + KEEP_N, 16 * 600);

    /* closed: the listener let go at once (keying allowed again), the task ends, all back */
    pocsag_rx_want(0);
    CHECK(listening == 0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(ring, 0);
    CHECK_EQ(cur, 0);
    CHECK_EQ(host_heap_used, used);     /* the block and the stack given back */
    CHECK_EQ(host_heap_blocks, blocks);
    pocsag_rx_samples(x, 10);           /* no block: the samples go nowhere */
    CHECK_EQ(ring, 0);

    /* off and on again before the task saw it: the same task goes on, listening again */
    pocsag_rx_want(1);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    pocsag_rx_want(0);
    CHECK(listening == 0);
    pocsag_rx_want(1);
    CHECK(listening != 0);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);

    /* closed with pages still queued: the card has them before the block goes */
    heard(1234565, 2, "N0CALL LAST");
    pocsag_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 1);     /* waiting for the card */
    CHECK(cur != 0 && cur->queued > 0);
    ic705_dir = 0;
    pocsag_rx_poll();                   /* taken (and here lost: no card) */
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(host_heap_used, used);
    /* and with no poll at all: a second at most, then counted lost */
    pocsag_rx_want(1);
    host_tasks_run(1);
    heard(1234565, 2, "N0CALL NEVER POLLED");
    pocsag_rx_status(&s);
    {
        uint32_t lost = s.card_lost;

        pocsag_rx_want(0);
        CHECK_EQ(host_tasks_run(DRAIN_PASSES + 3), 0);
        pocsag_rx_status(&s);
        CHECK_EQ(s.card_lost, lost + 1);
        CHECK_EQ(host_heap_used, used);
    }

    /* not the room: refused, said, nothing taken, no listener, the hook never reached */
    f = fill_to(sizeof(struct pocsag_blk) + HEAP_MARGIN - 1);
    made = host_tasks_made;
    listen_calls = 0;
    CHECK_EQ(pocsag_rx_want(1), -1);
    pocsag_rx_status(&s);
    CHECK(s.no_mem);
    CHECK(listening == 0);
    CHECK_EQ(listen_calls, 0);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(host_tasks_run(2), 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(pocsag_rx_want(1), 0);
    pocsag_rx_status(&s);
    CHECK(!s.no_mem);
    pocsag_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(host_heap_used, used);

    /* the bit rates offered, and only those */
    pocsag_rx_baud(512);
    pocsag_rx_baud(300);
    pocsag_rx_status(&s);
    CHECK_EQ(s.baud, 512);
    pocsag_rx_baud(0);
}

#ifndef POCSAG_NO_LIB
/* ---- pages made here from ITU-R M.584, on the discriminator at 24 kHz ---- */

#define SYNC 0x7CD215D8u
#define IDLE 0x7A89C197u

static int16_t *air;
static int alen, acap;
static uint32_t bit_no, sample_no;
static int air_baud;

/* 21 bits in, the codeword out: BCH(31,21) with x^10+x^9+x^8+x^6+x^5+x^3+1, then even parity */
static uint32_t codeword(uint32_t info21)
{
    uint32_t r = info21 << 10;

    for (int i = 30; i >= 10; i--)
        if (r & (1u << i))
            r ^= 0x769u << (i - 10);
    r = (info21 << 10 | r) << 1;
    return r | (uint32_t)__builtin_parity(r);
}

static void put_bit(int b)
{
    int16_t v = (int16_t)(b ? -4500 * 5 : 4500 * 5);  /* a 1 the lower frequency */

    bit_no++;
    while ((uint64_t)sample_no * (uint64_t)air_baud < (uint64_t)bit_no * 24000u) {
        if (alen < acap)
            air[alen++] = v;
        sample_no++;
    }
}

static void put_word(uint32_t w)
{
    for (int i = 31; i >= 0; i--)
        put_bit((int)(w >> i & 1));
}

/* a page to @ric (function @fn) at @baud: @text alphanumeric (7 bits) or,
 * @numeric, BCD; preamble, batches, idle to the end */
static void send_page(uint32_t ric, int fn, const char *text, int numeric, int baud)
{
    uint32_t words[64];
    int nw = 0, frame = (int)(ric & 7), pos = 0, bits = 0;
    uint32_t chunk = 0;

    air_baud = baud;
    bit_no = sample_no = 0;
    words[nw++] = codeword((ric >> 3) << 2 | (uint32_t)fn);     /* address: flag 0 */
    for (const char *c = text; *c; c++) {
        int n = numeric ? 4 : 7;
        uint32_t v = numeric ? (uint32_t)(*c == ' ' ? 0xC : *c == '-' ? 0xD : *c - '0') : (uint32_t)*c;

        for (int i = 0; i < n; i++) {   /* least significant bit first */
            chunk = chunk << 1 | (v >> i & 1);
            if (++bits == 20) {
                words[nw++] = codeword(1u << 20 | chunk);
                chunk = 0;
                bits = 0;
            }
        }
    }
    if (bits) {                         /* the last: padded (numeric with spaces, alphanumeric with 0) */
        while (bits < 20) {
            chunk = chunk << 1 | (numeric ? (uint32_t)((0xC >> (bits % 4)) & 1) : 0);
            bits++;
        }
        words[nw++] = codeword(1u << 20 | chunk);
    }
    for (int i = 0; i < 576; i++)
        put_bit(!(i & 1));              /* 1010... */
    while (pos < nw) {
        put_word(SYNC);
        for (int slot = 0; slot < 16; slot++) {
            if (pos == 0 && slot < frame * 2)
                put_word(IDLE);         /* before the address's frame */
            else
                put_word(pos < nw ? words[pos++] : IDLE);
        }
    }
    put_word(SYNC);                     /* a batch of idle to close */
    for (int slot = 0; slot < 16; slot++)
        put_word(IDLE);
}

static void noise(int n)
{
    for (int i = 0; i < n && alen < acap; i++)
        air[alen++] = (int16_t)((rand() % 6001) - 3000);
}

/* the air through the listener, the ring and the task, a pass at a time */
static void play(void)
{
    for (int i = 0; i < alen; i += 2400) {
        listening->rx_samples(air + i, alen - i < 2400 ? alen - i : 2400);
        host_tasks_run(1);
    }
    host_tasks_run(2);
}

static void test_path(void)
{
    struct pocsag_rx_status s;
    struct pocsag_entry e;
    static char text[POCSAG_TEXT + 1];
    struct timespec t0, t1;

    acap = 24000 * 30;
    air = malloc((size_t)acap * sizeof *air);
    alen = 0;
    noise(4800);
    send_page(1234565, 3, "K1ABC DE N0CALL: SAMPLE PAGE", 0, 1200);
    noise(4800);
    send_page(208, 0, "555-0100", 1, 512);
    noise(4800);
    send_page(99001, 3, "N0CALL 2400 TEST", 0, 2400);
    noise(9600);

    ic705_dir = 0;
    CHECK_EQ(pocsag_rx_want(1), 0);
    host_tasks_run(1);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    play();
    clock_gettime(CLOCK_MONOTONIC, &t1);
    pocsag_rx_status(&s);
    CHECK(!s.bad);
    CHECK_EQ(s.n, 3);
    CHECK_EQ(pocsag_rx_get(2, &e, text, sizeof text), 0);
    CHECK_EQ(e.ric, 1234565);
    CHECK_EQ(e.function, 3);
    CHECK_EQ(e.kind, POCSAG_ALPHA);
    CHECK_EQ(e.baud, 1200);
    CHECK_STR(text, "K1ABC DE N0CALL: SAMPLE PAGE");
    CHECK_EQ(pocsag_rx_get(1, &e, text, sizeof text), 0);
    CHECK_EQ(e.ric, 208);
    CHECK_EQ(e.kind, POCSAG_NUMERIC);
    CHECK_EQ(e.baud, 512);
    CHECK(!memcmp(text, "555-0100", 8));
    CHECK_EQ(pocsag_rx_get(0, &e, text, sizeof text), 0);
    CHECK_EQ(e.ric, 99001);
    CHECK_EQ(e.baud, 2400);
    CHECK_STR(text, "N0CALL 2400 TEST");
    printf("pocsag_rx: the whole path took %.0f us per second of the 24 kHz discriminator on this host\n",
           ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / 1e3 / ((double)alen / 24000.0));

    /* the filter, through the whole path */
    pocsag_rx_filter(208);
    play();
    pocsag_rx_status(&s);
    CHECK_EQ(s.n, 4);
    CHECK_EQ(s.filtered, 2);
    CHECK_EQ(pocsag_rx_get(0, &e, 0, 0), 0);
    CHECK_EQ(e.ric, 208);
    pocsag_rx_filter(0);

    /* 1200 only: the 512 and 2400 pages not heard */
    pocsag_rx_baud(1200);
    host_tasks_run(1);
    play();
    pocsag_rx_status(&s);
    CHECK_EQ(s.n, 5);
    CHECK_EQ(pocsag_rx_get(0, &e, 0, 0), 0);
    CHECK_EQ(e.ric, 1234565);
    pocsag_rx_baud(0);
    pocsag_rx_want(0);
    CHECK_EQ(host_tasks_run(DRAIN_PASSES + 3), 0);
    free(air);
}
#endif

int main(void)
{
    radio_hz = POCSAG_DAPNET_HZ;
    radio.mode = RADIO_DMR;
    test_card();
    test_block();
#ifdef POCSAG_NO_LIB
    printf("pocsag_rx: no host libshackbox_modes.a (SBX_MODES_HOST_LIB): the decoder's path NOT tested\n");
#else
    test_path();
#endif
    return check_done("pocsag_rx");
}
