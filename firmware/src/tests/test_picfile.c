/* picfile.c: PICTURE's names, the D-STAR slow and fast data blocks as
 * JARL STD 6.0 lays them out (picfile.h), the records' ring, the sidecar
 * and the viewer's fit. The frames here are made by this test from the
 * standard's tables, independently of picfile.c's reading of them. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../app/picfile.c"

static char t[600];

/* @s inside @in */
static int has(const char *in, const char *s)
{
    int n = (int)strlen(s);

    for (; (int)strlen(in) >= n; in++)
        if (!memcmp(in, s, (unsigned)n))
            return 1;
    return 0;
}

static void test_names(void)
{
    pic_raw_name(t, 1);
    CHECK_STR(t, "RAW00001.BIN");
    pic_side_name(t, 42);
    CHECK_STR(t, "RAW00042.TXT");
    pic_raw_name(t, 123456);            /* clamped */
    CHECK_STR(t, "RAW99999.BIN");
    pic_raw_name(t, -3);
    CHECK_STR(t, "RAW00000.BIN");
    CHECK_EQ(pic_raw_number("RAW00001.BIN"), 1);
    CHECK_EQ(pic_raw_number("raw00077.bin"), 77);
    CHECK_EQ(pic_raw_number("RAW99999.BIN"), 99999);
    CHECK_EQ(pic_raw_number("RAW00000.BIN"), -1);
    CHECK_EQ(pic_raw_number("RAW00001.TXT"), -1);
    CHECK_EQ(pic_raw_number("RAW0001.BIN"), -1);
    CHECK_EQ(pic_raw_number("RAW00001.BINX"), -1);
    CHECK_EQ(pic_raw_number("REC00001.WAV"), -1);
    CHECK_EQ(pic_raw_number(""), -1);
    CHECK_EQ(pic_raw_number("RAW"), -1);
    CHECK(pic_is_jpg("PIC00001.JPG"));
    CHECK(pic_is_jpg("a.jpg"));
    CHECK(pic_is_jpg("CAT.JpG"));
    CHECK(!pic_is_jpg(".JPG"));
    CHECK(!pic_is_jpg("A.JPEG"));
    CHECK(!pic_is_jpg("PIC.PNG"));
    CHECK(!pic_is_jpg(""));
    CHECK(!pic_is_jpg("ABCDEFGHI.JPG"));        /* not 8.3 */
}

/* ------------------------------------------------------------ frames */

/* x^7 + x^4 + 1 from all ones, a bit at a time (STD 6.0 Ap1) */
static int pn_bit(int i)
{
    int s[7] = { 1, 1, 1, 1, 1, 1, 1 }, b = 0;  /* s[0] the newest */

    for (int k = 0; k <= i; k++) {
        b = s[3] ^ s[6];
        for (int j = 6; j > 0; j--)
            s[j] = s[j - 1];
        s[0] = b;
    }
    return b;
}

static void scramble(uint8_t *bytes, int n)
{
    for (int i = 0; i < 8 * n; i++)
        bytes[i / 8] ^= (uint8_t)(pn_bit(i) << (i % 8));
}

static uint8_t frames[21][12];          /* a superframe as sent */

/* a voice frame's 9 bytes from 8 of data (the mitigation byte 0x02 5th) */
static void voice_of(uint8_t *v, const uint8_t *data)
{
    memcpy(v, data, 4);
    v[4] = 0x02;
    memcpy(v + 5, data + 4, 4);
}

/* fast data block @k (1..10) with @len bytes of @p (as STD 6.0 7.3) */
static void put_fast(int k, const uint8_t *p, int len)
{
    uint8_t d[28], s1[3], s2[3];
    int a = k == 1 ? 1 : 2 * k - 1;

    memset(d, 0xEE, sizeof d);
    memcpy(d, p, (unsigned)len);
    s1[0] = (uint8_t)(len < 16 ? 0x80 | len : 0x90 | (len - 16));
    s1[1] = d[0];
    s1[2] = d[1];
    s2[0] = 0x5A;                       /* the guard: any value */
    s2[1] = d[2];
    s2[2] = d[3];
    voice_of(frames[a], d + 4);
    voice_of(frames[a + 1], d + 12);
    if (k == 1)
        voice_of(frames[0], d + 20);
    memcpy(frames[a] + 9, s1, 3);
    memcpy(frames[a + 1] + 9, s2, 3);
    for (int f = a; f <= a + 1; f++) {
        scramble(frames[f], 9);
        scramble(frames[f] + 9, 3);
    }
    if (k == 1)
        scramble(frames[0], 9);
}

static void put_slow(int k, const uint8_t blk[6])
{
    int a = 2 * k - 1;

    memset(frames[a], 0, 9);
    memset(frames[a + 1], 0, 9);
    memcpy(frames[a] + 9, blk, 3);
    memcpy(frames[a + 1] + 9, blk + 3, 3);
    scramble(frames[a] + 9, 3);
    scramble(frames[a + 1] + 9, 3);
}

static void test_pn(void)
{
    uint8_t pn[9];

    pic_pn(pn, 24);                     /* dstar_core.c's SLOW_PN */
    CHECK_EQ(pn[0], 0x70);
    CHECK_EQ(pn[1], 0x4F);
    CHECK_EQ(pn[2], 0x93);
    pic_pn(pn, 72);
    for (int i = 0; i < 72; i++)
        CHECK_EQ((pn[i / 8] >> (i % 8)) & 1, pn_bit(i));
}

static void test_fast(void)
{
    struct pic_data d;
    uint8_t p[28], got[300];
    int n = 0, r, blocks = 0;

    for (int i = 0; i < 28; i++)
        p[i] = (uint8_t)(0x10 + i);
    memset(frames, 0, sizeof frames);
    frames[0][9] = 0x55, frames[0][10] = 0x2D, frames[0][11] = 0x16;    /* the data sync */
    put_fast(1, p, 28);
    for (int k = 2; k <= 10; k++)
        put_fast(k, p + k, 20);
    pic_data_reset(&d);
    for (int f = 0; f <= 20; f++) {
        r = pic_data_frame(&d, f, frames[f]);
        if (f == 0 || (f & 1)) {
            CHECK_EQ(r, PIC_D_NONE);
            continue;
        }
        CHECK_EQ(r, PIC_D_FAST);
        CHECK_EQ(d.out_block, f / 2);
        CHECK_EQ(d.out_n, f == 2 ? 28 : 20);
        if (r == PIC_D_FAST && n + d.out_n <= (int)sizeof got) {
            memcpy(got + n, d.out, (unsigned)d.out_n);
            n += d.out_n;
            blocks++;
        }
    }
    CHECK_EQ(blocks, 10);
    CHECK_EQ(n, 28 + 9 * 20);
    CHECK(!memcmp(got, p, 28));
    for (int k = 2; k <= 10; k++)
        CHECK(!memcmp(got + 28 + (k - 2) * 20, p + k, 20));
    CHECK_EQ(d.fast_blocks, 10);
    CHECK_EQ(d.fast_bytes, 208);
    CHECK_EQ(d.frames, 21);
    CHECK_EQ(d.bad_blocks, 0);

    /* short blocks: 0x81 (1 byte), 0x8F (15), 0x90 (16) */
    pic_data_reset(&d);
    memset(frames, 0, sizeof frames);
    put_fast(2, p, 1);
    put_fast(3, p, 15);
    put_fast(4, p, 16);
    for (int f = 0; f <= 8; f++) {
        r = pic_data_frame(&d, f, frames[f]);
        if (f == 4)
            CHECK(r == PIC_D_FAST && d.out_n == 1 && d.out[0] == p[0]);
        if (f == 6)
            CHECK(r == PIC_D_FAST && d.out_n == 15 && !memcmp(d.out, p, 15));
        if (f == 8)
            CHECK(r == PIC_D_FAST && d.out_n == 16 && !memcmp(d.out, p, 16));
    }
}

static void test_slow_and_bad(void)
{
    struct pic_data d;
    static const uint8_t simple[6] = { 0x35, 'H', 'E', 'L', 'L', 'O' };
    static const uint8_t msg[6] = { 0x40, 'N', '0', 'C', 'A', 'L' };
    static const uint8_t none[6] = { 0x66, 0x66, 0x66, 0x66, 0x66, 0x66 };
    static const uint8_t long_fast[6] = { 0x95, 0, 0, 0, 0, 0 };        /* 21 bytes: block 2 holds 20 */
    static const uint8_t zero_fast[6] = { 0x80, 0, 0, 0, 0, 0 };
    static const uint8_t bad_simple[6] = { 0x36, 0, 0, 0, 0, 0 };
    uint8_t p[28] = { 0 };
    int r;

    memset(frames, 0, sizeof frames);
    put_slow(1, simple);
    put_slow(2, msg);
    put_slow(3, none);
    put_slow(4, long_fast);
    put_slow(5, zero_fast);
    put_slow(6, bad_simple);
    pic_data_reset(&d);
    for (int f = 0; f <= 12; f++) {
        r = pic_data_frame(&d, f, frames[f]);
        if (f == 2) {
            CHECK_EQ(r, PIC_D_SIMPLE);
            CHECK_EQ(d.out_n, 5);
            CHECK(!memcmp(d.out, "HELLO", 5));
        }
        if (f == 4 || f == 6)
            CHECK_EQ(r, PIC_D_OTHER);
        if (f == 8 || f == 10 || f == 12)
            CHECK_EQ(r, PIC_D_BAD);
    }
    CHECK_EQ(d.simple_bytes, 5);
    CHECK_EQ(d.bad_blocks, 3);
    CHECK_EQ(d.other_blocks, 2);

    /* block 1 needs voice 0 of its superframe: without it, bad */
    memset(frames, 0, sizeof frames);
    put_fast(1, p, 28);
    pic_data_reset(&d);
    CHECK_EQ(pic_data_frame(&d, 1, frames[1]), PIC_D_NONE);
    CHECK_EQ(pic_data_frame(&d, 2, frames[2]), PIC_D_BAD);

    /* a block's first half missed: nothing, then on again */
    memset(frames, 0, sizeof frames);
    put_slow(1, simple);
    put_slow(2, simple);
    pic_data_reset(&d);
    CHECK_EQ(pic_data_frame(&d, 2, frames[2]), PIC_D_NONE);
    CHECK_EQ(pic_data_frame(&d, 3, frames[3]), PIC_D_NONE);
    CHECK_EQ(pic_data_frame(&d, 4, frames[4]), PIC_D_SIMPLE);
    /* frames out of order: the halves of different blocks not joined */
    CHECK_EQ(pic_data_frame(&d, 1, frames[1]), PIC_D_NONE);
    CHECK_EQ(pic_data_frame(&d, 4, frames[4]), PIC_D_NONE);

    /* anything at all: no crash, numbers out of range ignored */
    pic_data_reset(&d);
    srand(5);
    for (int i = 0; i < 20000; i++) {
        uint8_t raw[12];
        int n = rand() % 25 - 2;

        for (int j = 0; j < 12; j++)
            raw[j] = (uint8_t)rand();
        r = pic_data_frame(&d, n, raw);
        CHECK(r >= PIC_D_NONE && r <= PIC_D_BAD);
        CHECK(d.out_n >= 0 && d.out_n <= 28);
    }
    CHECK(d.frames <= 20000);
}

/* ------------------------------------------------------------ the ring */

static void test_ring(void)
{
    static uint8_t buf[64];
    struct pic_ring r = { buf, sizeof buf, 0, 0, 0 };
    uint8_t rec[PIC_REC_MAX], p[41];
    int n;

    for (int i = 0; i < 41; i++)
        p[i] = (uint8_t)i;
    CHECK_EQ(pic_ring_take(&r, rec, sizeof rec), 0);
    CHECK_EQ(pic_ring_put(&r, 'E', 0, 0), 0);
    for (int k = 0; k < 3; k++)
        CHECK_EQ(pic_ring_put(&r, 'F', p, 13), 0);
    CHECK_EQ(pic_ring_put(&r, 'H', p, 41), -1);         /* 2 + 3 x 15 + 43 > 64: dropped whole */
    CHECK_EQ(r.lost, 1);
    CHECK_EQ(pic_ring_take(&r, rec, sizeof rec), 2);
    CHECK(rec[0] == 'E' && rec[1] == 0);
    for (int k = 0; k < 3; k++) {
        CHECK_EQ(pic_ring_take(&r, rec, sizeof rec), 15);
        CHECK(rec[0] == 'F' && rec[1] == 13 && !memcmp(rec + 2, p, 13));
    }
    /* round and round the end of the buffer */
    for (int k = 0; k < 50; k++) {
        p[0] = (uint8_t)k;
        CHECK_EQ(pic_ring_put(&r, 'F', p, 13), 0);
        CHECK_EQ(pic_ring_put(&r, 'H', p, 41), 0);
        n = pic_ring_take(&r, rec, sizeof rec);
        CHECK(n == 15 && rec[2] == k);
        n = pic_ring_take(&r, rec, sizeof rec);
        CHECK(n == 43 && rec[0] == 'H' && rec[2] == k && rec[42] == 40);
    }
    CHECK_EQ(pic_ring_put(&r, 'X', p, 256), -1);
    CHECK_EQ(pic_ring_put(&r, 'X', p, -1), -1);
    /* too long for the reader's buffer: dropped, not cut */
    CHECK_EQ(pic_ring_put(&r, 'H', p, 41), 0);
    CHECK_EQ(pic_ring_take(&r, rec, 10), 0);
    CHECK_EQ(pic_ring_take(&r, rec, sizeof rec), 0);
    CHECK_EQ(pic_ring_put(&r, 'F', p, 13), 0);
    pic_ring_skip(&r);
    CHECK_EQ(pic_ring_take(&r, rec, sizeof rec), 0);
}

/* ------------------------------------------------------------ the sidecar */

static void test_side(void)
{
    struct pic_side s;
    uint8_t h[41];
    char small[12];
    int n;

    memset(&s, 0, sizeof s);
    memset(h, ' ', sizeof h);
    h[0] = h[1] = h[2] = 0;
    memcpy(h + 3, "DIRECT", 6);
    memcpy(h + 11, "DIRECT", 6);
    memcpy(h + 19, "CQCQCQ", 6);
    memcpy(h + 27, "N0CALL", 6);
    memcpy(h + 35, "705\x01", 4);
    pic_side_header(&s, h);
    CHECK_STR(s.my, "N0CALL");
    CHECK_STR(s.sfx, "705?");
    CHECK_STR(s.your, "CQCQCQ");
    CHECK_STR(s.rpt1, "DIRECT");
    pic_raw_name(s.file, 3);
    format(s.when, sizeof s.when, "2026-12-15 12:34:56 UTC");
    s.fast_blocks = 10;
    s.fast_bytes = 208;
    n = pic_side_text(t, sizeof t, &s);
    CHECK_EQ(n, (int)strlen(t));
    CHECK(has(t, "capture RAW00003.BIN\r\n"));
    CHECK(has(t, "From: N0CALL /705?\r\nTo: CQCQCQ\r\n"));
    CHECK(has(t, "Time: 2026-12-15 12:34:56 UTC\r\n"));
    CHECK(has(t, "Fast data: 10 blocks, 208 bytes\r\n"));
    CHECK(has(t, "DVPnnnnn.JPG"));
    memset(&s, 0, sizeof s);
    n = pic_side_text(t, sizeof t, &s);
    CHECK(has(t, "From: unknown"));
    CHECK(has(t, "Time: unknown"));
    n = pic_side_text(small, sizeof small, &s);         /* cut, ended */
    CHECK_EQ(n, (int)sizeof small - 1);
    CHECK_EQ((int)strlen(small), (int)sizeof small - 1);
}

static void test_fit(void)
{
    int w, h;

    CHECK_EQ(pic_fit(640, 480, 400, 224, &w, &h), 0);
    CHECK(w == 298 && h == 224);
    CHECK_EQ(pic_fit(320, 240, 400, 224, &w, &h), 0);
    CHECK(w == 298 && h == 224);
    CHECK_EQ(pic_fit(160, 120, 400, 224, &w, &h), 0);  /* never enlarged */
    CHECK(w == 160 && h == 120);
    CHECK_EQ(pic_fit(4000, 10, 400, 224, &w, &h), 0);
    CHECK(w == 400 && h == 1);
    CHECK_EQ(pic_fit(1, 4000, 400, 224, &w, &h), 0);
    CHECK(w == 1 && h == 224);
    CHECK_EQ(pic_fit(0, 480, 400, 224, &w, &h), -1);
    CHECK_EQ(pic_fit(640, 5000, 400, 224, &w, &h), -1);
    CHECK_EQ(pic_fit(640, 480, 0, 224, &w, &h), -1);
    CHECK_EQ(pic_565(0xFF, 0xFF, 0xFF), 0xFFFF);
    CHECK_EQ(pic_565(0xF8, 0, 0), 0xF800);
    CHECK_EQ(pic_565(0, 0xFC, 0), 0x07E0);
    CHECK_EQ(pic_565(0, 0, 0xF8), 0x001F);
}

int main(void)
{
    test_names();
    test_pn();
    test_fast();
    test_slow_and_bad();
    test_ring();
    test_side();
    test_fit();
    return check_done("test_picfile");
}
