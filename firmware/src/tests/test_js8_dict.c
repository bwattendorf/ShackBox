/* js8_dict: JS8's dictionary file taken into RAM (app/js8_dict.c) and used
 * by the receiver (app/js8_rx.c), on the PC: the memory shared out (the
 * receiver's biggest need left whole, no room: no dictionary), the file
 * read a part a turn across the pieces of RAM, never while a transmission
 * waits or is on, not used before its size and CRC are right; a card with
 * no file, a wrong or damaged one, one that fails or is pulled out while it
 * loads: said, nothing used, nothing read again; pulled out after: nothing
 * changes. With the host build of shackbox-modes a slot of Fast JSC text is
 * heard through js8_rx.c: "[JSC text: dictionary not loaded]" without the
 * file, the words with it, also when it is loaded in the middle of
 * listening. The small dictionary is our own (js8_mini.h); with JS8_JSC in
 * the environment (the real JS8JSC.BIN) js8_dict.h's size and CRC are
 * checked against it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "errors.h"
#include "fat.h"
#include "js8_mini.h"
#include "js8_rx.h"
#include "lang.h"
#include "shackbox_js8.h"

/* ---- the card: one file, or what is wrong with it */
uint32_t ic705_dir = 5;
static uint8_t file[400000];
static uint32_t file_n;
static uint32_t want_crc;
static int find_r, read_r;              /* what the card answers */
static uint32_t fail_at = ~0u;          /* reads from here on fail with read_r */
static int finds, reads;
static uint32_t biggest;

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    CHECK_EQ(dir, 5);
    CHECK_EQ(want_dir, 0);
    CHECK(strcmp(name, "JS8JSC.BIN") == 0);
    finds++;
    *cluster = 77;
    *size = file_n;
    return find_r;
}

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = r->cluster = cluster;
    r->size = size;
    r->index = 0;
}

/* as fat.c's: whole sectors into @dest, the last one's tail not the file's */
int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    uint32_t whole = (n + 511) & ~511u;

    reads++;
    CHECK_EQ(r->first, 77);
    CHECK_EQ(offset & 511, 0);
    CHECK_EQ((uint32_t)(uintptr_t)dest & 3, 0);
    CHECK(offset + n <= r->size);
    if (n > biggest)
        biggest = n;
    if (offset >= fail_at)
        return read_r;
    memset(dest, 0xEE, whole);
    memcpy(dest, file + offset, n);
    return 0;
}

#define DICT_BYTES file_n
#define DICT_CRC   want_crc
#include "../app/js8_dict.c"

static uint8_t ram[900000];

static void fresh(void)
{
    state = JS8_DICT_WAIT;
    lent = parts = 0;
    pos = crc = 0;
    find_r = read_r = 0;
    fail_at = ~0u;
    finds = reads = 0;
    biggest = 0;
    ic705_dir = 5;
    memset(ram, 0xA5, sizeof ram);
}

/* a file of @n bytes, any contents */
static void make(uint32_t n)
{
    file_n = n;
    for (uint32_t i = 0; i < n; i++)
        file[i] = (uint8_t)(i * 7 + (i >> 9));
    want_crc = crc32(file, n);
}

/* three pieces of RAM: 600,001 bytes at an odd address, and two small ones,
 * walls of 0xA5 between */
static const struct js8_dict_mem spans[3] = {
    { ram + 1000, 40961 }, { ram + 50001, 600001 }, { ram + 700002, 90000 },
};

static int turns(int most)
{
    int n = 0;

    while (n < most && (state == JS8_DICT_WAIT || state == JS8_DICT_LOADING)) {
        js8_dict_poll(0);
        n++;
    }
    return n;
}

static void sharing(void)
{
    uint32_t rx;
    uint32_t sum = 0;

    fresh();
    make(300055);
    js8_dict_poll(0);
    CHECK_EQ(finds, 0);                 /* no memory lent yet: the card not asked */
    rx = js8_dict_lend(spans, 3, 1, 400000);
    CHECK(rx >= 400000 && rx <= 600001);
    CHECK_EQ(js8_dict_state(), JS8_DICT_WAIT);
    for (int i = 0; i < parts; i++) {
        int in = 0;

        CHECK_EQ(part[i].len % 512, 0);
        CHECK_EQ((uint32_t)(uintptr_t)part[i].at & 3, 0);
        for (int k = 0; k < 3; k++)
            in += part[i].at >= spans[k].at && part[i].at + part[i].len <= spans[k].at + spans[k].len;
        CHECK_EQ(in, 1);                /* inside one span */
        CHECK(part[i].at + part[i].len <= spans[1].at || part[i].at >= spans[1].at + rx);  /* not the receiver's */
        sum += part[i].len;
    }
    CHECK(sum >= 300055 && sum < 300055 + 512);
    CHECK_EQ(js8_dict_lend(spans, 3, 1, 400000), 600001);       /* once */

    /* the receiver's need first: a byte more than there is room for beside it */
    fresh();
    rx = js8_dict_lend(spans, 3, 1, 600001);
    CHECK_EQ(rx, 600001);               /* all of it the receiver's */
    CHECK_EQ(js8_dict_state(), JS8_DICT_ROOM);
    js8_dict_poll(0);
    CHECK_EQ(finds, 0);
    CHECK_EQ(js8_dict_read(0, 0, ram, 4), -1);
    /* all in the other spans: the receiver's untouched */
    fresh();
    make(1000);
    CHECK_EQ(js8_dict_lend(spans, 3, 1, 600001), 600001);
    CHECK_EQ(js8_dict_state(), JS8_DICT_WAIT);
}

/* what src/Makefile asks of the app's room (app_room.py --need) is enough:
 * that many bytes in the spans an app surely gets, badly aligned, hold the
 * real dictionary beside the receiver's biggest need */
static void the_apps_room(void)
{
    const uint32_t stage = 786432, high = 94208;
    struct js8_dict_mem m[3] = {
        { (uint8_t *)0x20206001, JS8_RX_MOST + JS8_DICT_BYTES + JS8_DICT_EDGES - stage - high },
        { (uint8_t *)0x20900001, stage }, { (uint8_t *)0x209D1001, high },
    };

    fresh();
    file_n = JS8_DICT_BYTES;            /* only shared out, never read here */
    CHECK(js8_dict_lend(m, 3, 0, JS8_RX_MOST) >= JS8_RX_MOST);
    CHECK_EQ(js8_dict_state(), JS8_DICT_WAIT);
    fresh();
    m[0].len -= 2 * JS8_DICT_EDGES;     /* and not much less is */
    CHECK_EQ(js8_dict_lend(m, 3, 0, JS8_RX_MOST), m[0].len);
    CHECK_EQ(js8_dict_state(), JS8_DICT_ROOM);
#ifndef JS8_FAKE_LIB
    {
        uint32_t need = 0;

        for (int i = 0; i < JS8_SUBS; i++) {
            uint32_t n = sbx_js8_size(js8_subs[i].lib, 100, 3100, 1);

            need = n > need ? n : need;
        }
        printf("the receiver's biggest need: %u bytes (JS8_RX_MOST %u)\n", need, JS8_RX_MOST);
        CHECK(need > 0 && need <= JS8_RX_MOST && JS8_RX_MOST - need < 32768);
    }
#endif
}

static void loading(void)
{
    uint8_t got[2000];
    char text[40];
    uint32_t rx;
    int n;

    fresh();
    make(300055);
    rx = js8_dict_lend(spans, 3, 1, 400000);
    js8_dict_poll(1);
    CHECK_EQ(finds, 0);                 /* a transmission waits: the card left alone */
    js8_dict_poll(0);
    CHECK_EQ(finds, 1);
    CHECK_EQ(js8_dict_state(), JS8_DICT_LOADING);
    js8_dict_poll(0);
    js8_dict_poll(0);
    CHECK_EQ(reads, 2);
    for (int i = 0; i < 50; i++)
        js8_dict_poll(1);
    CHECK_EQ(reads, 2);                 /* in the middle of it too */
    CHECK_EQ(js8_dict_ready(), 0);
    CHECK_EQ(js8_dict_read(0, 0, got, 4), -1);          /* not used before it is checked */
    js8_dict_text(text, sizeof text);
    CHECK(strcmp(text, "dictionary loading 10%") == 0);
    n = turns(1000);
    CHECK(n < 1000);
    CHECK_EQ(js8_dict_state(), JS8_DICT_OK);
    CHECK(biggest <= JS8_DICT_CHUNK);   /* a turn of the remote task stays short */
    js8_dict_text(text, sizeof text);
    CHECK(strcmp(text, "dictionary loaded") == 0);
    /* every byte, across the pieces, in lengths of all kinds */
    for (uint32_t at = 0, len = 1; at < file_n; at += len, len = len % 1999 + 1) {
        uint32_t k = len < file_n - at ? len : file_n - at;

        memset(got, 0, sizeof got);
        CHECK_EQ(js8_dict_read(0, at, got, k), 0);
        CHECK(memcmp(got, file + at, k) == 0);
    }
    CHECK_EQ(js8_dict_read(0, file_n - 4, got, 5), -1);         /* past the end */
    CHECK_EQ(js8_dict_read(0, file_n + 1, got, 0), -1);
    CHECK_EQ(js8_dict_read(0, 0xFFFFFFFCu, got, 8), -1);        /* nor round it */
    /* nothing written into the receiver's RAM, or outside the spans */
    for (uint32_t i = 0; i < rx; i++)
        if (spans[1].at[i] != 0xA5) {
            CHECK_EQ(i, rx);
            break;
        }
    CHECK_EQ(ram[999], 0xA5);
    CHECK_EQ(ram[1000 + 40961], 0xA5);
    CHECK_EQ(ram[50001 + 600001], 0xA5);
    CHECK_EQ(ram[700002 + 90000], 0xA5);
    /* the card pulled out now: nothing asked of it, the words still there */
    ic705_dir = 0;
    find_r = read_r = E_NOCARD;
    fail_at = 0;
    n = finds + reads;
    for (int i = 0; i < 20; i++)
        js8_dict_poll(0);
    CHECK_EQ(finds + reads, n);
    CHECK_EQ(js8_dict_read(0, 100, got, 9), 0);
    CHECK(memcmp(got, file + 100, 9) == 0);
}

/* the file (or the card) not good: @want, no reads after, nothing given */
static void refused(int want, int most_reads)
{
    uint8_t b[4];
    int n;

    js8_dict_lend(spans, 3, 1, 400000);
    CHECK(turns(1000) < 1000);
    CHECK_EQ(js8_dict_state(), want);
    CHECK(reads <= most_reads);
    CHECK_EQ(js8_dict_ready(), 0);
    CHECK_EQ(js8_dict_read(0, 0, b, 4), -1);
    n = finds + reads;
    for (int i = 0; i < 20; i++)
        js8_dict_poll(0);
    CHECK_EQ(finds + reads, n);         /* a failed card costs one time-out, not one a turn */
}

static void bad_cards(void)
{
    uint32_t n;

    make(300055);
    n = file_n;
    fresh();
    find_r = E_NOFILE;
    refused(JS8_DICT_NONE, 0);
    fresh();
    ic705_dir = 0;                      /* no card */
    refused(JS8_DICT_NONE, 0);
    CHECK_EQ(finds, 0);
    fresh();
    find_r = E_TIMEOUT;
    refused(JS8_DICT_CARD, 0);
    fresh();                            /* the card fails, or is pulled out, at the third read */
    fail_at = 2 * JS8_DICT_CHUNK;
    read_r = E_TIMEOUT;
    refused(JS8_DICT_CARD, 3);
    fresh();
    fail_at = 0;
    read_r = E_CHAIN;
    refused(JS8_DICT_CARD, 1);
    for (uint32_t at = 0; at < n; at = at * 3 + 8) {            /* one bit wrong, anywhere */
        fresh();
        file[at] ^= 0x10;
        refused(JS8_DICT_BAD, 1000);
        file[at] ^= 0x10;
    }
    fresh();
    file[n - 1] ^= 1;                   /* the last byte is looked at too */
    refused(JS8_DICT_BAD, 1000);
}

static void words(void)
{
    char t[40];

    for (int s = JS8_DICT_WAIT; s <= JS8_DICT_ROOM; s++) {
        state = s;
        js8_dict_text(t, sizeof t);
        CHECK(t[0] != 0);
        CHECK_EQ(strcmp(t, "dictionary loaded") == 0, s == JS8_DICT_OK);
    }
    state = JS8_DICT_WAIT;
}

/* the real file's size and CRC (js8_dict.h), when it is here */
static void the_real_file(void)
{
    const char *p = getenv("JS8_JSC");
    FILE *f = p ? fopen(p, "rb") : 0;
    uint8_t b[4096];
    uint32_t n = 0, c = 0, k;

    if (!f) {
        printf("js8_dict.h's size and CRC against the real JS8JSC.BIN: not checked (JS8_JSC not set)\n");
        return;
    }
    while ((k = (uint32_t)fread(b, 1, sizeof b, f)) > 0) {
        c = crc32_more(c, b, k);
        n += k;
    }
    fclose(f);
    CHECK_EQ(n, JS8_DICT_BYTES);
    CHECK_EQ(c, JS8_DICT_CRC);
    printf("js8_dict.h's size and CRC: the real JS8JSC.BIN's\n");
}

#ifndef JS8_FAKE_LIB
#include "shackbox_audio.h"
#include "../app/js8_rx.c"

static uint8_t rxmem[2000000];
static int16_t ring[16000 * 16];
static uint32_t ring_w, ring_r;
static int32_t now;                     /* UTC ms */

static int mini_read(void *ctx, uint32_t offset, uint8_t *buf, uint32_t len)
{
    (void)ctx;
    if (offset > file_n || len > file_n - offset)
        return -1;
    memcpy(buf, file + offset, len);
    return 0;
}

/* one Fast slot (10 s from @now) of @frame at 1500 Hz through the ring and
 * js8_rx_step, 10 ms a turn, as js8_app.c's task */
static void slot(const char *frame, int kind)
{
    uint8_t tones[SBX_JS8_SYMBOLS];
    double ph = 0;
    long start = js8_subs[1].start_ms * 16L, sym = js8_subs[1].sym * 16L / 12;

    CHECK_EQ(sbx_js8_tones(SBX_JS8_FAST, frame, kind, tones), 0);
    for (long i = 0; i < 160000; i++) {
        long s = (i - start) / sym;
        int16_t v = 0;

        if (i >= start && s < SBX_JS8_SYMBOLS) {
            ph += 2 * M_PI * (1500.0 + 10.0 * tones[s]) / 16000;
            v = (int16_t)(8000 * sin(ph));
        }
        ring[ring_w++ % (16000 * 16)] = v;
        if (i % 160 == 159) {
            now += 10;
            js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
        }
    }
    for (int i = 0; i < 200 && ring_r != ring_w; i++)   /* a turn feeds FEED_MAX at most */
        js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
}

/* Twenty transmissions of ours, 150 ms of receive audio lost in each: the
 * slots stay on the clock, so the frame after each is heard where it is */
static void after_our_own(const char *frame, int kind)
{
    struct js8_line l;
    int first_dt = 0;

    for (int i = 0; i < 20; i++) {
        uint32_t at = (uint32_t)now / 1000u;

        js8_rx_clear();
        slot(frame, kind);
        CHECK_EQ(js8_rx_line(0, &l), 0);
        CHECK(strcmp(l.text, "HELLO WORLD") == 0);
        CHECK_EQ(l.slot_s, at);
        if (!i)
            first_dt = l.dt_cs;
        CHECK(l.dt_cs - first_dt <= 7 && first_dt - l.dt_cs <= 7);      /* 60 ms: within SLIP_N */
        now += 150;                     /* ours: the audio stops, the clock does not */
        for (int t = 150; t < 10000; t += 10) {
            for (int k = 0; k < 160; k++)
                ring[ring_w++ % (16000 * 16)] = 0;
            now += 10;
            js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
        }
        CHECK_EQ(now % 10000, 0);
    }
}

static void heard_with_and_without(void)
{
    char frames[4][13];
    uint8_t types[4];
    struct js8_line l;
    int n;

    fresh();
    file_n = js8_mini(file);
    want_crc = crc32(file, file_n);
    n = sbx_js8_frames("W1BAW", "JJ00", "", "HELLO WORLD", SBX_JS8_FAST, 0, mini_read, 0, frames[0], types, 4);
    CHECK_EQ(n, 1);
    if (n != 1)
        return;
    sbx_audio_set_rate(16000);
    CHECK(sbx_audio_add(12000, js8_rx_push) >= 0);
    js8_rx_lend(rxmem, sizeof rxmem);
    js8_rx_on(1, 1);
    now = 12 * 3600000 - 1000;          /* a second before the slot */
    for (int i = 0; i < 100; i++) {
        for (int k = 0; k < 160; k++)
            ring[ring_w++ % (16000 * 16)] = 0;
        now += 10;
        js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
    }
    slot(frames[0], types[0]);
    CHECK_EQ(js8_rx_line(0, &l), 0);
    CHECK_EQ(l.message, 4);
    CHECK(strcmp(l.text, "[JSC text: dictionary not loaded]") == 0);
    js8_rx_clear();
    /* the file read while it listens: the next slot's text */
    CHECK_EQ(js8_dict_lend(spans, 3, 1, 400000), 600001);
    CHECK(turns(1000) < 1000);
    CHECK_EQ(js8_dict_ready(), 1);
    slot(frames[0], types[0]);
    CHECK_EQ(js8_rx_line(0, &l), 0);
    CHECK_EQ(l.message, 3);
    CHECK_EQ(l.complete, 1);
    printf("Fast JSC text heard: \"%s\"\n", l.text);
    CHECK(strcmp(l.text, "HELLO WORLD") == 0);
    js8_rx_clear();
    /* another speed: a new receiver, which has it too */
    js8_rx_on(1, 0);
    js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
    js8_rx_on(1, 1);
    js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
    do {                                /* listening from inside a slot: from the next one on */
        for (int k = 0; k < 160; k++)
            ring[ring_w++ % (16000 * 16)] = 0;
        now += 10;
        js8_rx_step(ring, 16000 * 16, ring_w, &ring_r, now);
    } while (now % 10000);
    slot(frames[0], types[0]);
    CHECK_EQ(js8_rx_line(0, &l), 0);
    CHECK(strcmp(l.text, "HELLO WORLD") == 0);
    after_our_own(frames[0], types[0]);
}
#endif

int main(void)
{
    the_real_file();
    sharing();
    the_apps_room();
    loading();
    bad_cards();
    words();
#ifndef JS8_FAKE_LIB
    heard_with_and_without();
#else
    printf("the receiver with the dictionary: not checked (no host build of shackbox-modes)\n");
#endif
    return check_done("test_js8_dict");
}
