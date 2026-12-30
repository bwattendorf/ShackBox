/* pic.c on a FAT16 card image in RAM: D-STAR calls through the tap as
 * dstar.c gives them, the ones with data kept as RAWnnnnn.BIN record by
 * record with their sidecars, the others not; the list; the viewer, with
 * a stand-in for TJpgDec that reads the file through pic.c's input and
 * hands back blocks of a known picture. Once \SHACKBOX\PICTURE is there:
 * captures go to it, numbered after the old folder's; both listed; an old
 * capture's sidecar shown from beside it. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"

/* what pic.c takes from FreeRTOS beyond the host's FreeRTOS.h */
#define portTICK_PERIOD_MS 1
typedef uint32_t StackType_t;
#define uxTaskGetStackHighWaterMark(t) 100u
static int heap_used, heap_fail, heap_full;
static size_t heap_free = 512 * 1024;
static void *pvPortMalloc(size_t n)
{
    if (heap_fail) {
        heap_full++;                    /* the malloc-failed hook's case: the radio stops */
        return 0;
    }
    heap_used++;
    return malloc(n);
}
static void vPortFree(void *p)
{
    heap_used--;
    free(p);
}
/* heap_room.h's view of it: none left while heap_fail */
typedef struct {
    size_t xAvailableHeapSpaceInBytes, xSizeOfLargestFreeBlockInBytes;
} HeapStats_t;
static size_t xPortGetFreeHeapSize(void)
{
    return heap_fail ? 0 : heap_free;
}
static void vPortGetHeapStats(HeapStats_t *s)
{
    s->xAvailableHeapSpaceInBytes = s->xSizeOfLargestFreeBlockInBytes = xPortGetFreeHeapSize();
}
void watchdog_feed(void) {}

#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "fat_fail.h"
#include "../app/recfile.c"
#include "../app/picfile.c"
#include "../app/dvpic.c"
#include "../app/pic.c"

/* app/dv_send.c's part, played here: what it was given to send */
static struct settings own = { .my_call = "N0CALL  " };
static const uint8_t *sent_p;           /* the last one's */
static uint8_t sent_all[SEND_ROOM];     /* the picture's, one after the other */
static uint32_t sent_n;
static int sent_times;
static int sending = -1;
void settings_get(struct settings *s) { *s = own; }
int dv_send_busy(void) { return sending; }
int dv_send_pic_s(uint32_t n) { return (int)(pic_tx_frames(n) / 50) + 2; }
int dv_send_pic_start(const uint8_t *p, uint32_t n)
{
    CHECK(n > 0 && dv_send_pic_s(n) <= DV_SEND_PIC_MAX_S && sent_n + n <= sizeof sent_all);
    CHECK(p[0] == '$' && p[n - 1] == '\r');
    sent_p = p;
    memcpy(sent_all + sent_n, p, n);
    sent_n += n;
    sent_times++;
    sending = DVS_PIC;
    return TXG_OK;
}

struct gps_state gps;
void (*dstar_tap)(int what, const uint8_t *p, int n);

static uint8_t image[66000 << 10];      /* FAT32's; FAT16's is 16 MB */
static long image_size = 16 << 20;
static uint8_t file[1 << 20] __attribute__((aligned(4)));

#define DATE 0x5B87

/* ------------------------------------------------------------ TJpgDec's stand-in */

/* "FJ", width, height (16 bits each), then byte o is o * 7 */

JRESULT jd_prepare(JDEC *jd, size_t (*in)(JDEC *, uint8_t *, size_t), void *pool, size_t sz, void *dev)
{
    uint8_t h[6], buf[333];
    size_t n, o = 6;

    jd->infunc = in;
    jd->device = dev;
    if (!pool || sz < 4096)
        return JDR_MEM1;
    if (in(jd, h, 6) != 6)
        return JDR_INP;
    if (h[0] == 'P')
        return JDR_FMT3;                /* "progressive" */
    if (h[0] == 0xFF && h[1] == 0xD8) { /* a picture received: read to its end */
        uint8_t last[2] = { 0, 0 };

        while ((n = in(jd, buf, sizeof buf)) > 0) {
            last[0] = n > 1 ? buf[n - 2] : last[1];
            last[1] = buf[n - 1];
        }
        jd->width = 160;
        jd->height = 120;
        return last[0] == 0xFF && last[1] == 0xD9 ? JDR_OK : JDR_INP;
    }
    if (h[0] != 'F' || h[1] != 'J')
        return JDR_FMT1;
    jd->width = (uint16_t)(h[2] | h[3] << 8);
    jd->height = (uint16_t)(h[4] | h[5] << 8);
    if (in(jd, 0, 1000) != 1000)        /* skipped, as TJpgDec skips segments */
        return JDR_INP;
    o += 1000;
    while ((n = in(jd, buf, sizeof buf)) > 0) {
        for (size_t i = 0; i < n; i++, o++)
            if (buf[i] != (uint8_t)(o * 7))
                return JDR_INP;
    }
    return o > 2000 ? JDR_OK : JDR_INP;
}

static int red(int x, int w) { return x * 255 / (w - 1); }
static int green(int y, int h) { return y * 255 / (h - 1); }

JRESULT jd_decomp(JDEC *jd, int (*out)(JDEC *, void *, JRECT *), uint8_t scale)
{
    static uint8_t mcu[16 * 16 * 3];

    if (scale)
        return JDR_PAR;
    for (int y = 0; y < jd->height; y += 16)
        for (int x = 0; x < jd->width; x += 16) {
            JRECT r = { (uint16_t)x, (uint16_t)(x + 15 < jd->width ? x + 15 : jd->width - 1),
                        (uint16_t)y, (uint16_t)(y + 15 < jd->height ? y + 15 : jd->height - 1) };
            uint8_t *p = mcu;

            for (int yy = r.top; yy <= r.bottom; yy++)
                for (int xx = r.left; xx <= r.right; xx++) {
                    *p++ = 0x80;        /* blue first, as LVGL's copy */
                    *p++ = (uint8_t)green(yy, jd->height);
                    *p++ = (uint8_t)red(xx, jd->width);
                }
            if (!out(jd, mcu, &r))
                return JDR_INTR;
        }
    return JDR_OK;
}

/* @px, a pixel of a @w x @h stand-in's picture made @ow x @oh, is about
 * what lies there: the red across, the green down, the blue the same */
static int near(uint16_t px, int x, int y, int ow, int oh)
{
    int r = (px >> 11) * 255 / 31, g = (px >> 5 & 63) * 255 / 63, b = (px & 31) * 255 / 31;

    return abs(r - (2 * x + 1) * 255 / (2 * ow)) < 9 && abs(g - (2 * y + 1) * 255 / (2 * oh)) < 7 && abs(b - 0x80) < 9;
}

/* ------------------------------------------------------------ frames (as test_picfile.c) */

static int pn_bit(int i)
{
    int s[7] = { 1, 1, 1, 1, 1, 1, 1 }, b = 0;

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

static uint8_t frames[21][12];

static void voice_of(uint8_t *v, const uint8_t *d)
{
    memcpy(v, d, 4);
    v[4] = 0x02;
    memcpy(v + 5, d + 4, 4);
}

static void put_fast(int k, const uint8_t *p, int len)
{
    uint8_t d[28], s1[3], s2[3];
    int a = 2 * k - 1;

    memset(d, 0xEE, sizeof d);
    memcpy(d, p, (unsigned)len);
    s1[0] = (uint8_t)(len < 16 ? 0x80 | len : 0x90 | (len - 16));
    s1[1] = d[0];
    s1[2] = d[1];
    s2[0] = 0x5A;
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

    memset(frames[a], 0x11, 9);
    memset(frames[a + 1], 0x22, 9);
    memcpy(frames[a] + 9, blk, 3);
    memcpy(frames[a + 1] + 9, blk + 3, 3);
    scramble(frames[a] + 9, 3);
    scramble(frames[a + 1] + 9, 3);
}

enum { VOICE, FAST, SIMPLE };

static void superframe(int kind)
{
    static const uint8_t none[6] = { 0x66, 0x66, 0x66, 0x66, 0x66, 0x66 };
    static const uint8_t simple[6] = { 0x35, '$', '$', 'C', 'R', 'C' };
    uint8_t p[28];

    for (int i = 0; i < 28; i++)
        p[i] = (uint8_t)(0xA0 + i);
    memset(frames, 0, sizeof frames);
    frames[0][9] = 0x55, frames[0][10] = 0x2D, frames[0][11] = 0x16;
    for (int k = 1; k <= 10; k++) {
        if (kind == FAST)
            put_fast(k, p, k == 1 ? 28 : 20);
        else
            put_slow(k, kind == SIMPLE ? simple : none);
    }
}

/* ------------------------------------------------------------ a call through the tap */

static void tap_header(const char *my)
{
    uint8_t h[42];

    memset(h, ' ', sizeof h);
    h[0] = 1;
    h[1] = h[2] = h[3] = 0;
    memcpy(h + 1 + 3, "DIRECT  DIRECT  CQCQCQ  ", 24);
    memcpy(h + 1 + 27, my, strlen(my));
    memcpy(h + 1 + 35, "705 ", 4);
    dstar_tap('H', h, sizeof h);
}

/* @n superframes of @kind, the card's turn after each frame if @poll */
static void tap_frames(int kind, int n, int poll)
{
    uint8_t f[13];

    for (int s = 0; s < n; s++) {
        superframe(kind);
        for (int i = 0; i < 21; i++) {
            f[0] = (uint8_t)i;
            memcpy(f + 1, frames[i], 12);
            dstar_tap('F', f, sizeof f);
            if (poll)
                pic_poll();
        }
    }
}

static void call(int voice, int data, int kind)
{
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    pic_poll();
    tap_frames(VOICE, voice, 1);
    tap_frames(kind, data, 1);
    dstar_tap('E', 0, 0);
    pic_poll();
}

/* ------------------------------------------------------------ the files */

static int load(const char *name, uint32_t *size)
{
    uint32_t dir, cluster, sz;

    if (fat_find_in(ic705_dir, "PICTURE", 1, &dir, &sz) || fat_find_in(dir, name, 0, &cluster, size))
        return -1;
    if (!*size)
        return 0;
    return fat_load(cluster, *size, file, sizeof file) ? -1 : 0;
}

/* RAWnnnnn.BIN's records: 1 if they are whole, B H F.. [L] F.. E, the
 * frames numbered on; *frames and *lost counted */
static int records_ok(uint32_t size, int *nframes, int *lost)
{
    uint32_t o = PIC_MAGIC_LEN;
    int n = -1, f = 0;

    *lost = 0;
    if (size < PIC_MAGIC_LEN + 2 || memcmp(file, PIC_RAW_MAGIC, PIC_MAGIC_LEN))
        return 0;
    if (file[o] != 'B' || file[o + 1] != 4)
        return 0;
    o += 6;
    if (file[o] != 'H' || file[o + 1] != 42 || file[o + 2] != 1 || memcmp(file + o + 3 + 27, "N0CALL", 6))
        return 0;
    o += 44;
    while (o + 2 <= size && file[o] != 'E') {
        if (file[o] == 'L' && file[o + 1] == 4) {
            *lost += file[o + 2] | file[o + 3] << 8;
            n = -1;
        } else if (file[o] == 'F' && file[o + 1] == 13 && file[o + 2] <= 20) {
            if (n >= 0 && file[o + 2] != (n + 1) % 21)
                return 0;
            n = file[o + 2];
            f++;
        } else {
            return 0;
        }
        o += 2u + file[o + 1];
    }
    *nframes = f;
    return o + 2 == size && file[o] == 'E' && file[o + 1] == 0;
}

static int has(const char *in, const char *s)
{
    int n = (int)strlen(s);

    for (; (int)strlen(in) >= n; in++)
        if (!memcmp(in, s, (unsigned)n))
            return 1;
    return 0;
}

static void make_card32(int fat32)
{
    FILE *fp;

    image_size = fat32 ? 66000 << 10 : 16 << 20;
    if (system(fat32 ? "rm -f pic.img; mkfs.vfat -C -F 32 -s 1 pic.img 66000 >/dev/null" :
                       "rm -f pic.img; mkfs.vfat -C -F 16 pic.img 16384 >/dev/null") ||
        !(fp = fopen("pic.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, image_size, fp), image_size);
    fclose(fp);
    host_card(image, image_size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", DATE, 0, &ic705_dir), 0);
}

static void make_card(void)
{
    make_card32(0);
}

static int fsck(void)
{
    FILE *fp = fopen("pic.img", "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    return system("fsck.fat -n pic.img >fsck.out 2>&1 || { cat fsck.out; exit 1; }") == 0;
}

/* ------------------------------------------------------------ the tests */

static void test_capture(void)
{
    struct pic_status s;
    struct pic_file f;
    uint32_t size, dir;
    int n, lost;

    make_card();
    pic_init();
    CHECK(dstar_tap == pic_tap);
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_status(&s);
    CHECK(s.open && s.looked);
    CHECK_EQ(s.n, 0);
    CHECK_EQ(s.capture, PIC_CAP_FAST);

    /* voice only, and simple data (D-PRS, say): nothing on the card */
    call(5, 0, VOICE);
    call(1, 3, SIMPLE);
    pic_status(&s);
    CHECK(!s.capturing && !s.in_call);
    CHECK_EQ(s.simple_bytes, 3 * 10 * 5);
    CHECK_STR(s.from, "N0CALL /705");
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), E_NOFILE);

    /* fast data: kept from the call's start */
    call(2, 5, FAST);
    pic_status(&s);
    CHECK(!s.capturing);
    CHECK_STR(s.name, "RAW00001.BIN");
    CHECK_EQ(s.fast_bytes, 5 * (28 + 9 * 20));
    CHECK_EQ(s.n, 1);
    CHECK_EQ(load("RAW00001.BIN", &size), 0);
    CHECK_EQ(size, PIC_MAGIC_LEN + 6 + 44 + 7 * 21 * 15 + 2);
    CHECK(records_ok(size, &n, &lost));
    CHECK_EQ(n, 7 * 21);
    CHECK_EQ(lost, 0);
    CHECK_EQ(load("RAW00001.TXT", &size), 0);
    file[size] = 0;
    CHECK(has((char *)file, "From: N0CALL /705\r\nTo: CQCQCQ\r\n"));
    CHECK(has((char *)file, "Fast data: 50 blocks, 1040 bytes\r\n"));
    CHECK(has((char *)file, "Time: unknown"));

    /* simple data kept too when asked; its time from the GPS */
    pic_set_capture(PIC_CAP_ANY);
    gps.time_ok = 1, gps.year = 2026, gps.month = 12, gps.day = 15, gps.hh = 1, gps.mm = 2, gps.ss = 3;
    call(1, 2, SIMPLE);
    pic_set_capture(PIC_CAP_FAST);
    CHECK_EQ(load("RAW00002.TXT", &size), 0);
    file[size] = 0;
    CHECK(has((char *)file, "Time: 2026-12-15 01:02:03 UTC\r\n"));
    CHECK(has((char *)file, "Simple data: 100 bytes\r\n"));
    CHECK_EQ(load("RAW00002.BIN", &size), 0);
    CHECK(records_ok(size, &n, &lost));

    /* longer than a block: 64 KB parts, then the rest */
    call(0, 220, FAST);
    CHECK_EQ(load("RAW00003.BIN", &size), 0);
    CHECK_EQ(size, PIC_MAGIC_LEN + 6 + 44 + 220 * 21 * 15 + 2);
    CHECK(size > BLOCK);
    CHECK(records_ok(size, &n, &lost));
    CHECK_EQ(n, 220 * 21);

    /* the card task too slow: records dropped whole, and said so */
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    tap_frames(FAST, 1, 1);
    tap_frames(FAST, 20, 0);            /* 420 frames, the ring holds 136 */
    tap_frames(FAST, 2, 1);
    dstar_tap('E', 0, 0);
    pic_poll();
    CHECK_EQ(load("RAW00004.BIN", &size), 0);
    CHECK(records_ok(size, &n, &lost));
    CHECK(lost > 0);
    CHECK_EQ(n + lost, 23 * 21);
    CHECK_EQ(load("RAW00004.TXT", &size), 0);
    file[size] = 0;
    CHECK(!has((char *)file, "Records lost: 0\r\n"));

    /* the list: newest first */
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.n, 4);
    CHECK(!pic_list(0, &f) && !f.jpg);
    CHECK_STR(f.name, "RAW00004.BIN");
    CHECK(!pic_list(3, &f));
    CHECK_STR(f.name, "RAW00001.BIN");
    CHECK(pic_list(4, &f));

    /* capture off: nothing */
    pic_set_capture(PIC_CAP_OFF);
    call(0, 2, FAST);
    pic_set_capture(PIC_CAP_FAST);
    CHECK_EQ(load("RAW00005.BIN", &size), -1);

    /* no memory for the block: not kept, said so */
    heap_fail = 1;
    call(0, 2, FAST);
    heap_fail = 0;
    pic_status(&s);
    CHECK(s.error);
    CHECK(has(s.note, "no memory"));
    CHECK_EQ(heap_full, 0);             /* refused before pvPortMalloc */
    CHECK_EQ(load("RAW00005.BIN", &size), -1);

    /* no card: not kept, no harm */
    dir = ic705_dir;
    ic705_dir = 0;
    call(0, 2, FAST);
    pic_status(&s);
    CHECK(!s.open && !s.capturing);
    CHECK(has(s.note, "no card"));
    /* the card gone while keeping one */
    ic705_dir = dir;
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    tap_frames(FAST, 1, 1);
    pic_status(&s);
    CHECK(s.capturing);
    CHECK_STR(s.name, "RAW00005.BIN");
    ic705_dir = 0;
    pic_poll();
    pic_status(&s);
    CHECK(!s.capturing);
    ic705_dir = dir;
    tap_frames(FAST, 1, 1);             /* the rest of that call: not again */
    dstar_tap('E', 0, 0);
    pic_poll();
    CHECK_EQ(load("RAW00005.BIN", &size), 0);  /* the name kept, empty, as RECORD's */
    CHECK_EQ(size, 0);
    CHECK_EQ(heap_used, 1);             /* only the buffers of pic_init */

    /* a call begun while one is kept: that one ended first */
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    tap_frames(FAST, 1, 1);
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    pic_poll();
    tap_frames(VOICE, 1, 1);
    dstar_tap('E', 0, 0);
    pic_poll();
    CHECK_EQ(load("RAW00006.BIN", &size), 0);
    CHECK(size > 0);
    CHECK_EQ(load("RAW00007.BIN", &size), -1);
    CHECK(fsck());
}

/* CAT.JPG, 640 x 480, bigger than fitted: the part around the point
 * asked for, kept inside the picture */
static void test_zoom(void)
{
    static const struct {
        int zoom, cx, cy, left, top;    /* of the picture made zoom times as big */
    } at[] = {
        { 1, 320, 240, 120, 128 }, { 1, 0, 0, 0, 0 }, { 1, 640, 480, 240, 256 }, { 1, -500, 9999, 0, 256 },
        { 2, 320, 240, 440, 368 }, { 2, 101, 60, 2, 8 }, { 4, 600, 470, 2160, 1696 }, { 4, 303, 111, 1012, 332 },
    };
    struct pic_status s;
    const uint16_t *px;

    for (unsigned k = 0; k < sizeof at / sizeof at[0]; k++) {
        int z = at[k].zoom, bad = 0;

        pic_ask_view("CAT.JPG", z, at[k].cx, at[k].cy);
        pic_poll();
        pic_status(&s);
        CHECK_EQ(s.view, PIC_V_IMAGE);
        CHECK(s.view_zoom == z && s.view_w == PIC_W && s.view_h == PIC_H);
        CHECK_EQ(s.view_x, at[k].left / z);
        CHECK_EQ(s.view_y, at[k].top / z);
        CHECK(s.view_sw == PIC_W / z && s.view_sh == PIC_H / z);
        px = pic_pixels();
        for (int y = 0; y < PIC_H; y++)
            for (int x = 0; x < PIC_W; x++)
                bad += !near(px[y * PIC_W + x], at[k].left + x, at[k].top + y, 640 * z, 480 * z);
        CHECK_EQ(bad, 0);
    }
    pic_ask_view("CAT.JPG", 3, 0, 0);   /* no such zoom: fitted */
    pic_poll();
    pic_status(&s);
    CHECK(s.view_zoom == 0 && s.view_w == 298);
}

static void test_view(void)
{
    struct pic_status s;
    uint32_t dir, size;
    const uint16_t *px;

    /* a RAW file: its sidecar */
    pic_ask(PIC_VIEW, "RAW00001.BIN");
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_BUSY);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_TEXT);
    CHECK(has(pic_view_text(), "From: N0CALL /705\nTo: CQCQCQ\n"));
    CHECK(!has(pic_view_text(), "\r"));
    pic_ask(PIC_VIEW, "RAW00005.BIN");  /* no sidecar */
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_TEXT);
    CHECK(has(pic_view_text(), "no RAW00005.TXT"));

    /* a JPEG: read through pic.c, shown fitted */
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
    for (int i = 0; i < 20000; i++)
        file[i] = (uint8_t)(i * 7);
    file[0] = 'F', file[1] = 'J', file[2] = 640 & 0xFF, file[3] = 640 >> 8, file[4] = 480 & 0xFF, file[5] = 480 >> 8;
    CHECK_EQ(fat_write(dir, "CAT.JPG", file, 20000, DATE, 0), 0);
    file[0] = 'P';
    CHECK_EQ(fat_write(dir, "PROG.JPG", file, 20000, DATE, 0), 0);
    pic_ask(PIC_VIEW, "CAT.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_IMAGE);
    CHECK(s.view_w == 298 && s.view_h == 224 && s.pic_w == 640 && s.pic_h == 480);
    CHECK(s.mode == PIC_VIEW && s.view_zoom == 0 && !s.no_buffer);
    CHECK(s.view_x == 0 && s.view_y == 0 && s.view_sw == 640 && s.view_sh == 480);
    CHECK_EQ(s.view_about.all, 0);      /* not ours: nothing said of it */
    px = pic_pixels();
    CHECK(px != 0);
    if (px) {                           /* amid the buffer, black beside it */
        int bad = 0;

        for (int y = 0; y < 224; y++)
            for (int x = 0; x < 298; x++)
                bad += !near(px[y * PIC_W + 51 + x], x, y, 298, 224);
        CHECK_EQ(bad, 0);
        CHECK(px[50] == 0 && px[51 + 298] == 0 && px[223 * PIC_W + 50] == 0);
    }
    CHECK_EQ(heap_used, 2);             /* pic_init's, the buffer */
    test_zoom();
    pic_ask(PIC_VIEW, "PROG.JPG");      /* one that fails: the buffer stays the page's */
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    CHECK(has(pic_view_text(), "not a baseline JPEG"));
    CHECK(pic_pixels() == px);
    CHECK_EQ(heap_used, 2);
    pic_ask(PIC_VIEW, "CAT.JPG");
    pic_poll();
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_NONE);
    CHECK_EQ(s.mode, PIC_NONE);
    CHECK(!pic_pixels());
    CHECK_EQ(heap_used, 1);
    /* no memory for the buffer: said so */
    heap_free = 100 * 1024;
    pic_ask(PIC_VIEW, "CAT.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    CHECK(s.no_buffer && has(pic_view_text(), "no memory"));
    pic_ask(PIC_LIVE, 0);
    pic_poll();
    pic_ask_thumbs(0);
    pic_poll();
    pic_status(&s);
    CHECK(s.no_buffer && s.mode == PIC_NONE);
    heap_free = 512 * 1024;
    CHECK_EQ(heap_full, 0);
    CHECK_EQ(heap_used, 1);
    /* cut short, missing, not ours */
    CHECK_EQ(fat_write(dir, "SHORT.JPG", file, 1500, DATE, 0), 0);
    pic_ask(PIC_VIEW, "SHORT.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    pic_ask(PIC_VIEW, "NONE.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    CHECK(has(pic_view_text(), "not found"));
    pic_ask(PIC_VIEW, "RAW00001.TXT");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    CHECK_EQ(heap_used, 1);
    /* listed after the RAW files */
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.n, 6 + 3);
    {
        struct pic_file f;

        CHECK(!pic_list(6, &f) && f.jpg);
        CHECK(!pic_list(5, &f) && !f.jpg);
    }
    CHECK(fsck());
}

/* FAT32: a card error after RAWnnnnn.BIN's entry is written at the
 * call's end (the FSInfo sector's: the empty file named first had no
 * clusters to give back): it is named, so kept with its sidecar, not
 * deleted as if it was not; no space is left unfreed (the free count is
 * only a hint), so no W line asks for a disk check */
static void test_not_freed(void)
{
    struct pic_status s;
    uint32_t size, dir;
    int n, lost;

    make_card32(1);
    CHECK(v.fat32);
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    tap_frames(FAST, 1, 1);
    pic_status(&s);
    CHECK(s.capturing);
    CHECK_STR(s.name, "RAW00001.BIN");
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
    CHECK(fail_freeing(dir, "RAW00001.BIN"));
    host_text_clear();
    tap_frames(FAST, 1, 1);
    dstar_tap('E', 0, 0);
    pic_poll();
    CHECK(host_card_failed());
    pic_status(&s);
    CHECK(!s.capturing);
    CHECK_EQ(s.error, 0);
    CHECK(has(s.note, "RAW00001.BIN kept"));
    CHECK(!host_text_has("disk check"));
    CHECK_EQ(load("RAW00001.BIN", &size), 0);
    CHECK(records_ok(size, &n, &lost));
    CHECK_EQ(n, 2 * 21);
    CHECK_EQ(load("RAW00001.TXT", &size), 0);
    host_card_fail_after(0, 0);
}

/* ------------------------------------------------------------ a picture */

static uint8_t strm[16384];
static int strm_n;

/* a 160 x 120 picture's grey part @x, @y of the call @my's picture @nn */
static void part(const char *my, const char *nn, int x, int y)
{
    static const uint8_t mcu[4] = { 0x28, 0xA2, 0x8A, 0x00 };
    uint8_t bin[8] = { 0x01, (uint8_t)x, (uint8_t)y, 0x28, 0xA2, 0x8A, 0x00, 0 }, sum = 0;
    char h[40];

    memcpy(bin + 3, mcu, 4);
    snprintf(h, sizeof h, "%s,,%s", my, nn);
    for (int i = 0; h[i]; i++)
        sum = (uint8_t)(sum + h[i]);
    strm_n += sprintf((char *)strm + strm_n, "$$Pic,%s%02X", h, sum);
    for (int i = 0; i < 7; i++)
        bin[7] = (uint8_t)(bin[7] + bin[i]);
    for (int i = 0; i < 8; i++) {
        if (bin[i] < 0x20 || bin[i] == 0x24 || bin[i] == 0x2C || bin[i] >= 0xE0) {
            strm[strm_n++] = 0xEF;
            strm[strm_n++] = bin[i] ^ 0x80;
        } else {
            strm[strm_n++] = bin[i];
        }
    }
    strm[strm_n++] = 13;
}

/* strm as fast or simple data, a call's superframes */
static void tap_strm(int kind)
{
    static const uint8_t none[6] = { 0x66, 0x66, 0x66, 0x66, 0x66, 0x66 };
    uint8_t f[13], blk[6];
    int o = 0;

    while (o < strm_n) {
        memset(frames, 0, sizeof frames);
        for (int k = 1; k <= 10; k++) {
            int max = kind == SIMPLE ? 5 : k == 1 ? 28 : 20, n = strm_n - o < max ? strm_n - o : max;

            if (!n) {
                put_slow(k, none);
            } else if (kind == SIMPLE) {
                memset(blk, 0x66, sizeof blk);
                blk[0] = (uint8_t)(0x30 | n);
                memcpy(blk + 1, strm + o, (unsigned)n);
                put_slow(k, blk);
            } else {
                put_fast(k, strm + o, n);
            }
            o += n;
        }
        for (int i = 0; i < 21; i++) {
            f[0] = (uint8_t)i;
            memcpy(f + 1, frames[i], 12);
            dstar_tap('F', f, sizeof f);
            pic_poll();
        }
    }
}

static void parts(const char *nn, int n)
{
    for (int i = 0; i < n; i++)
        part("N0CALL", nn, i % 10, i / 10);
}

static void picture_call(int kind)
{
    dstar_tap('B', 0, 0);
    tap_header("N0CALL");
    tap_strm(kind);
}

static void test_picture(void)
{
    struct pic_status s;
    struct pic_file f;
    uint32_t size, dir;
    int used;

    make_card();
    pic_set_capture(PIC_CAP_FAST);
    used = heap_used;

    /* sent with voice: the JPEG kept, the raw data not (CAPTURE FAST) */
    strm_n = 0;
    parts("01", 80);
    picture_call(SIMPLE);
    pic_status(&s);
    CHECK_EQ(s.parts, 80);
    CHECK_EQ(s.parts_all, 80);
    dstar_tap('E', 0, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.parts_all, 0);
    CHECK_STR(s.note, "DVP00001.JPG: 160 x 120, 80 of 80 parts");
    CHECK_EQ(load("DVP00001.JPG", &size), 0);
    CHECK(size > 700 && file[0] == 0xFF && file[1] == 0xD8 && file[size - 2] == 0xFF && file[size - 1] == 0xD9);
    CHECK_EQ(load("RAW00001.BIN", &size), -1);
    CHECK_EQ(heap_used, used);

    /* fast data: both; two pictures in a call, the second cut short */
    strm_n = 0;
    parts("02", 80);
    parts("03", 33);
    picture_call(FAST);
    dstar_tap('E', 0, 0);
    pic_poll();
    pic_status(&s);
    CHECK_STR(s.note, "DVP00003.JPG: 160 x 120, 33 of 80 parts");
    CHECK_EQ(load("DVP00002.JPG", &size), 0);
    CHECK_EQ(load("RAW00001.BIN", &size), 0);
    CHECK_EQ(s.n, 4);                   /* the pictures first, newest first */
    CHECK(!pic_list(0, &f) && f.jpg);
    CHECK_STR(f.name, "DVP00003.JPG");
    CHECK(!pic_list(3, &f));
    CHECK_STR(f.name, "RAW00001.BIN");

    /* the call's end not heard: kept when the next one begins */
    strm_n = 0;
    parts("04", 10);
    picture_call(SIMPLE);
    dstar_tap('B', 0, 0);
    pic_poll();
    CHECK_EQ(load("DVP00004.JPG", &size), 0);
    strm_n = 0;
    parts("05", 10);
    /* switched off while one comes in */
    picture_call(SIMPLE);
    pic_flush();
    CHECK_EQ(load("DVP00005.JPG", &size), 0);
    dstar_tap('E', 0, 0);
    pic_poll();

    /* CAPTURE OFF: nothing, also in the middle */
    picture_call(SIMPLE);
    pic_set_capture(PIC_CAP_OFF);
    pic_poll();
    CHECK_EQ(heap_used, used);
    picture_call(SIMPLE);
    dstar_tap('E', 0, 0);
    pic_poll();
    pic_set_capture(PIC_CAP_FAST);
    CHECK_EQ(load("DVP00006.JPG", &size), -1);

    /* no memory, and no card: said so, nothing asked of the heap in vain */
    heap_fail = 1;
    picture_call(SIMPLE);
    dstar_tap('E', 0, 0);
    pic_poll();
    heap_fail = 0;
    pic_status(&s);
    CHECK(has(s.note, "no memory"));
    CHECK_EQ(heap_full, 0);
    dir = ic705_dir;
    ic705_dir = 0;
    picture_call(SIMPLE);
    dstar_tap('E', 0, 0);
    pic_poll();
    pic_status(&s);
    CHECK(has(s.note, "no card"));
    ic705_dir = dir;
    CHECK_EQ(heap_used, used);
    CHECK(fsck());
}

/* a call of the picture @nn's parts @a to @z */
static void parts_call(const char *nn, int a, int z)
{
    strm_n = 0;
    for (int i = a; i < z; i++)
        part("N0CALL", nn, i % 10, i / 10);
    picture_call(SIMPLE);
    dstar_tap('E', 0, 0);
    pic_poll();
}

static void test_picture_again(void)
{
    struct pic_status s;
    uint32_t size, dir;
    int used;

    make_card();
    pic_poll();
    used = heap_used;

    /* a transmission cut in two, then sent again: one file */
    parts_call("06", 0, 46);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00001.JPG: 160 x 120, 46 of 80 parts");
    CHECK_EQ(heap_used, used + 1);      /* waiting for the rest */
    host_rtos_ticks += PICT_KEEP - 1;
    pic_poll();
    parts_call("06", 54, 80);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00001.JPG: 160 x 120, 72 of 80 parts");
    parts_call("06", 0, 80);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00001.JPG: 160 x 120, 80 of 80 parts");
    CHECK_EQ(s.n, 1);
    CHECK_EQ(heap_used, used);          /* whole: not kept any longer */

    /* another number: another file; too late: another file */
    parts_call("07", 0, 40);
    parts_call("08", 40, 80);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00003.JPG: 160 x 120, 40 of 80 parts");
    host_rtos_ticks += PICT_KEEP;
    pic_poll();
    CHECK_EQ(heap_used, used);
    parts_call("08", 0, 40);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00004.JPG: 160 x 120, 40 of 80 parts");

    /* the card out, or CAPTURE OFF: forgotten */
    dir = ic705_dir;
    ic705_dir = 0;
    pic_poll();
    ic705_dir = dir;
    CHECK_EQ(heap_used, used);
    parts_call("08", 40, 80);
    pic_status(&s);
    CHECK_STR(s.note, "DVP00005.JPG: 160 x 120, 40 of 80 parts");
    pic_set_capture(PIC_CAP_OFF);
    pic_poll();
    pic_set_capture(PIC_CAP_FAST);
    CHECK_EQ(heap_used, used);

    /* the heap low: saved, not kept waiting */
    heap_free = PICT_ROOM - 1;
    parts_call("09", 0, 40);
    heap_free = 512 * 1024;
    CHECK_EQ(load("DVP00006.JPG", &size), 0);
    CHECK_EQ(heap_used, used);
    CHECK(fsck());
}

/* the live picture's middle of tile @i of 160 x 120 */
static uint16_t live_px(int i)
{
    return pic_pixels()[(i / 10 * 32 + 8) * PIC_LIVE_W + i % 10 * 32 + 16];
}

/* the page open while a picture comes in, is cut, comes again */
static void test_live(void)
{
    struct pic_status s;
    int used, n;

    make_card();
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    used = heap_used;
    gps.time_ok = 1, gps.year = 2026, gps.month = 12, gps.day = 29, gps.hh = 14, gps.mm = 1, gps.ss = 59;

    pic_ask(PIC_LIVE, 0);               /* nothing yet, in this folder */
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.mode, PIC_LIVE);
    CHECK_EQ(s.live.all, 0);
    CHECK_EQ(heap_used, used + 1);
    for (int i = n = 0; i < PIC_LIVE_W * PIC_LIVE_H; i++)
        n += pic_pixels()[i] != NO_TILE;
    CHECK_EQ(n, 0);

    strm_n = 0;                         /* the first half, and no more yet */
    parts("06", 40);
    picture_call(SIMPLE);
    pic_status(&s);
    CHECK(s.live_on && s.live.got == 40 && s.live.all == 80);
    CHECK_STR(s.live.my, "N0CALL");
    CHECK(s.live_w == 160 && s.live_h == 120 && s.live_quality == 50);
    CHECK(s.live_x == 9 && s.live_y == 3);
    CHECK_STR(s.live_name, "");
    CHECK_EQ(live_px(39), GREY);        /* a grey tile, heard */
    CHECK_EQ(live_px(40), NO_TILE);

    /* another page, then back: as far as it is */
    pic_ask_thumbs(0);
    pic_poll();
    pic_ask(PIC_LIVE, 0);
    pic_poll();
    CHECK_EQ(live_px(0), GREY);
    CHECK_EQ(live_px(40), NO_TILE);

    dstar_tap('E', 0, 0);               /* cut there: the rest grey, as in the file */
    pic_poll();
    pic_status(&s);
    CHECK(!s.live_on && s.live.got == 40);
    CHECK_STR(s.live_name, "DVP00001.JPG");
    CHECK_STR(s.live.when, "2026-12-29 14:01 UTC");
    CHECK_EQ(live_px(79), GREY);

    /* the rest in another call: what was here before shown and counted */
    strm_n = 0;
    for (int i = 50; i < 60; i++)
        part("N0CALL", "06", i % 10, i / 10);
    picture_call(SIMPLE);
    pic_status(&s);
    CHECK(s.live_on && s.live.got == 50 && s.parts == 10);
    CHECK_EQ(live_px(0), GREY);
    CHECK_EQ(live_px(45), NO_TILE);
    CHECK_EQ(live_px(55), GREY);
    dstar_tap('E', 0, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.live.got, 50);
    CHECK_STR(s.live_name, "DVP00001.JPG");

    /* the page closed while the next one comes: opened after it, the file */
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    parts_call("07", 0, 80);
    pic_ask(PIC_LIVE, 0);
    pic_poll();
    pic_status(&s);
    CHECK(!s.live_on && s.live.got == 80);
    CHECK_STR(s.live_name, "DVP00002.JPG");
    n = 0;
    for (int y = 0; y < PIC_LIVE_H; y++)
        for (int x = 0; x < PIC_LIVE_W; x++)
            n += !near(pic_pixels()[y * PIC_LIVE_W + x], x / 2, y / 2, 160, 120);
    CHECK_EQ(n, 0);
    pic_ask(PIC_CLOSE, 0);
    pic_poll();

    /* its file gone: nothing to show */
    {
        uint32_t dir, size;

        CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
        CHECK_EQ(fat_delete(dir, "DVP00002.JPG"), 0);
    }
    pic_ask(PIC_LIVE, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.live.all, 0);
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    parts_call("06", 0, 80);            /* and nothing waiting any more */
    CHECK_EQ(heap_used, used);
    CHECK(fsck());
}

/* the history: a file a turn, with what its comment says */
static void test_thumbs(void)
{
    struct pic_thumb h;
    struct pic_status s;
    uint32_t dir, size;
    int used = heap_used, n, bad;

    /* DVP00001 and 2 are there; two more, a RAW file, a JPEG of another's */
    parts_call("08", 0, 25);
    gps.time_ok = 0;
    strm_n = 0;
    parts("09", 80);
    picture_call(FAST);
    dstar_tap('E', 0, 0);
    pic_poll();
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
    for (int i = 0; i < 20000; i++)
        file[i] = (uint8_t)(i * 7);
    file[0] = 'F', file[1] = 'J', file[2] = 640 & 0xFF, file[3] = 640 >> 8, file[4] = 480 & 0xFF, file[5] = 480 >> 8;
    CHECK_EQ(fat_write(dir, "CAT.JPG", file, 20000, DATE, 0), 0);
    file[0] = 'P';
    CHECK_EQ(fat_write(dir, "PROG.JPG", file, 20000, DATE, 0), 0);
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_ask_thumbs(0);
    pic_poll();
    CHECK(!pic_thumb(0, &h) && !h.done);
    CHECK_STR(h.name, "DVP00004.JPG");
    for (n = 0; n < 6; n++)
        pic_poll();
    CHECK(!pic_thumb(0, &h) && h.done && h.w == 120 && h.h == 90);
    CHECK_STR(h.about.my, "N0CALL");
    CHECK_STR(h.about.when, "");
    CHECK(h.about.got == 80 && h.about.all == 80);
    CHECK(!pic_thumb(1, &h) && h.about.got == 25);
    CHECK_STR(h.about.when, "2026-12-29 14:01 UTC");
    CHECK(!pic_thumb(4, &h) && h.done && !h.w);        /* the RAW file */
    CHECK_STR(h.name, "RAW00001.BIN");
    CHECK(!pic_thumb(5, &h) && h.w == 120 && !h.about.all);
    CHECK_STR(h.name, "CAT.JPG");
    bad = 0;
    for (int y = 0; y < 90; y++)
        for (int x = 0; x < 120; x++)
            bad += !near(pic_thumb_pixels(5)[y * PIC_THUMB_W + x], x, y, 120, 90);
    CHECK_EQ(bad, 0);
    /* the same again: nothing read anew; further down: the last ones only */
    pic_ask_thumbs(0);
    pic_poll();
    CHECK(!pic_thumb(0, &h) && h.done);
    pic_ask_thumbs(3);
    for (n = 0; n < 7; n++)
        pic_poll();
    CHECK(!pic_thumb(2, &h) && h.w == 120);
    CHECK_STR(h.name, "CAT.JPG");
    CHECK(!pic_thumb(3, &h) && h.done && !h.w);        /* not one it can read */
    CHECK_STR(h.name, "PROG.JPG");
    CHECK(pic_thumb(4, &h));
    CHECK(pic_thumb(-1, &h) && pic_thumb(PIC_THUMB_N, &h));
    pic_status(&s);
    CHECK_EQ(s.mode, PIC_THUMBS);
    /* a picture coming in meanwhile is kept as ever */
    parts_call("10", 0, 80);
    CHECK_EQ(load("DVP00005.JPG", &size), 0);
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    CHECK_EQ(heap_used, used);
    CHECK(fsck());
}

static void test_folders(void)
{
    struct pic_status s;
    struct pic_file f;
    uint32_t old, nw, cluster, size;

    make_card();
    /* an older card's capture and its sidecar; then the start makes \SHACKBOX */
    CHECK_EQ(fat_mkdir(ic705_dir, PIC_DIR, DATE, 0, &old), 0);
    memset(file, 0, 64);
    memcpy(file, "From: OLD1 /705\r\n", 17);
    CHECK_EQ(fat_write(old, "RAW00007.BIN", file, 4, DATE, 0), 0);
    CHECK_EQ(fat_write(old, "RAW00007.TXT", file, 17, DATE, 0), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_PICTURE, &nw), 0);
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.n, 1);                   /* the RAW files: their sidecars not listed */
    call(1, 3, FAST);
    pic_status(&s);
    CHECK_STR(s.name, "RAW00008.BIN"); /* after the old folder's */
    CHECK_EQ(fat_find_in(nw, "RAW00008.BIN", 0, &cluster, &size), 0);
    CHECK(size > 0);
    CHECK_EQ(fat_find_in(nw, "RAW00008.TXT", 0, &cluster, &size), 0);
    CHECK_EQ(fat_find_in(old, "RAW00008.BIN", 0, &cluster, &size), E_NOFILE);
    pic_status(&s);
    CHECK_EQ(s.n, 2);                   /* both folders */
    CHECK(!pic_list(0, &f));
    CHECK_STR(f.name, "RAW00008.BIN");
    /* the old one's sidecar, read from beside it */
    pic_ask(PIC_VIEW, "RAW00007.BIN");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_TEXT);
    CHECK(has(pic_view_text(), "From: OLD1 /705"));
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    CHECK(fsck());
}

/* DELETE: one picture, a RAW file with its sidecar, then every RAW file,
 * a few a turn; the rest of a picture deleted is a new one */
static void test_delete(void)
{
    struct pic_status s, was;
    struct pic_file f;
    uint32_t size;
    int raws, jpgs = 0, left = 0;

    for (int i = 0; i < 5; i++) {       /* five more, each a RAW file */
        strm_n = 0;
        parts("08", 80);
        picture_call(FAST);
        dstar_tap('E', 0, 0);
        pic_poll();
    }
    pic_ask(PIC_LOOK, 0);
    pic_poll();
    pic_status(&was);
    for (int i = 0; !pic_list(i, &f); i++)
        jpgs += f.jpg;
    raws = was.n - jpgs;
    CHECK(raws > 4 && jpgs > 1);        /* more than a turn's */
    pic_delete("DVP00001.JPG");
    pic_ask_thumbs(0);                  /* asked for meanwhile: both are done */
    pic_poll();
    pic_status(&s);
    CHECK(load("DVP00001.JPG", &size) != 0);
    CHECK(s.deleted == was.deleted + 1 && !s.error && s.n == was.n - 1 && s.mode == PIC_THUMBS);
    pic_delete("DVP00001.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.error, E_NOFILE);
    CHECK_EQ(load("RAW00001.TXT", &size), 0);
    pic_delete("RAW00001.BIN");
    pic_poll();
    CHECK(load("RAW00001.BIN", &size) != 0 && load("RAW00001.TXT", &size) != 0);
    /* cut in two, the first half deleted in between */
    parts_call("20", 0, 40);
    pic_status(&s);
    memcpy(f.name, s.live_name, sizeof f.name);
    CHECK_EQ(load(f.name, &size), 0);
    pic_delete(f.name);
    pic_poll();
    CHECK(load(f.name, &size) != 0);
    parts_call("20", 40, 80);
    pic_status(&s);
    CHECK(s.live.got == 40 && !load(s.live_name, &size));
    pic_delete_raw();
    for (int i = 0; i < 40; i++)
        pic_poll();
    pic_status(&s);
    CHECK(!s.error);
    for (int i = 0; !pic_list(i, &f); i++) {
        CHECK(f.jpg);
        left++;
    }
    CHECK_EQ(left, jpgs);               /* one gone, one come */
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    CHECK(fsck());
}

/* the picture given to dv_send: received whole, its number in @nn; how
 * many of its pixels are not the stand-in's made @ow x @oh amid black */
static int sent_wrong(int w, int h, int ow, int oh, char nn[3])
{
    static struct dvp_rx rx;
    static struct dvp_pic p;
    static uint8_t room[SEND_ROOM];
    struct dvp_tile t;
    uint8_t rgb[768];
    int wrong = 0, x0 = (w - ow) / 2, y0 = (h - oh) / 2;

    dvp_rx_reset(&rx);
    p.w = 0;
    for (uint32_t i = 0; i < sent_n; i++)
        if (dvp_rx_byte(&rx, sent_all[i], &t)) {
            if (!p.w)
                dvp_begin(&p, &t, room, sizeof room);
            CHECK(dvp_same(&p, &t));
            CHECK_EQ(dvp_put(&p, &t), 1);
        }
    CHECK_EQ(rx.bad, 0);
    CHECK(p.w == w && p.h == h);
    CHECK_EQ(p.got, p.cols * p.rows);
    CHECK_STR(p.my, "N0CALL");
    CHECK_STR(p.to, "CQCQCQ");
    memcpy(nn, p.nn, 3);
    for (int i = 0; i < p.cols * p.rows; i++) {
        CHECK(dvp_pixels(&p, i, rgb));
        for (int k = 0; k < 256; k++) {
            int x = i % p.cols * 16 + k % 16 - x0, y = i / p.cols * 16 + k / 16 - y0;
            const uint8_t *c = rgb + 3 * k;

            if (y + y0 >= h || (x > -16 && x < 16) || (y > -16 && y < 16) || (x > ow - 16 && x < ow + 16) ||
                (y > oh - 16 && y < oh + 16))
                continue;               /* below the picture; the edges, where the black runs in */
            if (x < 0 || y < 0 || x >= ow || y >= oh)
                wrong += c[0] > 12 || c[1] > 12 || c[2] > 12;
            else
                wrong += abs(c[0] - (2 * x + 1) * 255 / (2 * ow)) > 22 || abs(c[1] - (2 * y + 1) * 255 / (2 * oh)) > 22 ||
                         abs(c[2] - 0x80) > 22;
        }
    }
    return wrong;
}

static void polls(int n)
{
    while (n-- > 0)
        pic_poll();
}

/* the one ready, in as many transmissions as it takes */
static void all_sent(void)
{
    struct pic_status s;

    pic_status(&s);
    sent_n = 0;
    sent_times = 0;
    while (sent_n < s.send_bytes && sent_times < 5) {
        uint32_t was = sent_n;

        CHECK_EQ(pic_send_start(sent_n), TXG_OK);
        CHECK_EQ(pic_send_rest(sent_n), sent_n);        /* all of it out */
        if (sent_n - was > 2000) {                      /* stopped amid it: from a packet's start on */
            uint32_t r = pic_send_rest(was + 1000);

            CHECK(r > was && r <= was + 1000 && sent_all[r] == '$' && sent_all[r - 1] == '\r');
        }
    }
}

/* the folder as it is when the page opens, nothing received since the
 * start; the same with a card put in while it is open */
static void test_open(void)
{
    struct pic_status s;
    struct pic_file f;
    uint32_t dir, size, was_dir = ic705_dir;
    int was;

    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    pic_status(&s);
    was = s.n;
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
    CHECK_EQ(fat_write(dir, "OPENED.JPG", file, 100, DATE, 0), 0);
    pic_ask(PIC_LIVE, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.n, was + 1);
    for (int i = 0; !pic_list(i, &f) && strcmp(f.name, "OPENED.JPG"); i++)
        ;
    CHECK_STR(f.name, "OPENED.JPG");
    was = (int)s.list_seq;
    pic_ask_thumbs(0);
    pic_poll();
    pic_poll();
    pic_status(&s);
    CHECK_EQ((int)s.list_seq, was);     /* once an opening */
    ic705_dir = 0;                      /* the card out, and in */
    pic_poll();
    CHECK_EQ(fat_delete(dir, "OPENED.JPG"), 0);
    ic705_dir = was_dir;
    pic_poll();
    pic_status(&s);
    for (int i = 0; !pic_list(i, &f); i++)
        CHECK(strcmp(f.name, "OPENED.JPG"));
    CHECK((int)s.list_seq != was);
    pic_ask(PIC_CLOSE, 0);
    pic_poll();
}

static void test_send(void)
{
    struct pic_status s;
    uint32_t dir, size;
    char nn[3], again[3];
    int before, twice = 0;

    pic_ask(PIC_CLOSE, 0);
    pic_poll();
    before = heap_used;
    CHECK_EQ(pic_send_start(0), TXG_NO_MODE);    /* none ready */
    CHECK_EQ(fat_find_in(ic705_dir, "PICTURE", 1, &dir, &size), 0);
    for (int i = 0; i < 20000; i++)
        file[i] = (uint8_t)(i * 7);
    file[0] = 'F', file[1] = 'J', file[2] = 1000 & 0xFF, file[3] = 1000 >> 8, file[4] = 500 & 0xFF, file[5] = 500 >> 8;
    CHECK_EQ(fat_write(dir, "WIDE.JPG", file, 20000, DATE, 0), 0);
    file[2] = 40, file[3] = 0, file[4] = 60, file[5] = 0;
    CHECK_EQ(fat_write(dir, "TALL.JPG", file, 20000, DATE, 0), 0);
    /* every size and quality, of a file wider and one taller, made smaller and bigger */
    for (int form = 0; form < 24; form++) {
        int w = 160 << (form >> 3), h = 120 << (form >> 3);

        if (form & 4 || (form & 3) == 3)
            continue;
        for (int k = 0; k < 2; k++) {
            pic_ask_send(k ? "TALL.JPG" : "WIDE.JPG", form);
            pic_status(&s);
            CHECK_EQ(s.send, PIC_S_BUSY);
            CHECK_EQ(pic_send_start(0), TXG_NO_MODE);
            polls(8);
            pic_status(&s);
            CHECK_EQ(s.send, PIC_S_READY);
            CHECK_EQ(s.mode, PIC_SEND);
            CHECK_STR(s.send_my, "N0CALL");
            all_sent();
            CHECK_EQ(pic_send_start(s.send_bytes), TXG_NO_MODE);
            CHECK_EQ(sent_times, 1 + (s.send_s > DV_SEND_PIC_MAX_S));
            twice += sent_times == 2;
            CHECK_EQ(sent_n, s.send_bytes);
            CHECK_EQ(s.send_s, dv_send_pic_s(sent_n));
            CHECK_EQ(k ? sent_wrong(w, h, h * 40 / 60, h, nn) : sent_wrong(w, h, w, w / 2, nn), 0);
            /* what the page shows of it: the middle of the picture */
            CHECK(near(pic_pixels()[120 * PIC_LIVE_W + 160], 160, 60, 320, 120));
            /* while it goes out the next one waits, and its bytes stay; itself,
               its page opened again, is there at once */
            {
                const uint8_t *at = sent_p;
                uint32_t bytes = s.send_bytes;

                pic_ask(PIC_CLOSE, 0);
                polls(3);
                pic_ask_send(k ? "TALL.JPG" : "WIDE.JPG", form);
                polls(3);
                pic_status(&s);
                CHECK_EQ(s.send, PIC_S_READY);
                CHECK_EQ(s.mode, PIC_SEND);
                CHECK_EQ(s.send_bytes, bytes);
                CHECK(near(pic_pixels()[120 * PIC_LIVE_W + 160], 160, 60, 320, 120));
                pic_ask_send(k ? "WIDE.JPG" : "TALL.JPG", form);
                polls(3);
                pic_status(&s);
                CHECK_EQ(s.send, PIC_S_BUSY);
                CHECK(sent_p == at && sent_p[0] == '$');
            }
            sending = -1;
            polls(8);
            pic_status(&s);
            CHECK_EQ(s.send, PIC_S_READY);
        }
    }
    CHECK(twice > 0);
    /* the same again has its number, another one the next */
    pic_ask_send("TALL.JPG", 0);
    polls(3);
    all_sent();
    sent_wrong(160, 120, 80, 120, nn);
    sending = -1;
    pic_ask_send("TALL.JPG", 0);
    polls(3);
    all_sent();
    sent_wrong(160, 120, 80, 120, again);
    CHECK_STR(again, nn);
    sending = -1;
    pic_ask_send("TALL.JPG", 1);
    polls(3);
    all_sent();
    sent_wrong(160, 120, 80, 120, again);
    CHECK(strcmp(again, nn));
    /* the page closed while it goes out: its bytes given back after */
    pic_ask(PIC_CLOSE, 0);
    polls(3);
    CHECK_EQ(heap_used, before + 1);
    CHECK_EQ(sent_p[0], '$');
    sending = -1;
    polls(1);
    CHECK_EQ(heap_used, before);
    /* why not */
    pic_ask_send("NONE.JPG", 0);
    polls(3);
    pic_status(&s);
    CHECK_EQ(s.send, PIC_S_FAILED);
    pic_ask_send("PROG.JPG", 0);
    polls(3);
    pic_status(&s);
    CHECK_EQ(s.send, PIC_S_FAILED);
    pic_ask_send("RAW00001.BIN", 0);
    polls(3);
    pic_status(&s);
    CHECK_EQ(s.send, PIC_S_FAILED);
    own.my_call[0] = 0;
    pic_ask_send("WIDE.JPG", 0);
    polls(3);
    pic_status(&s);
    CHECK_EQ(s.send, PIC_S_CALL);
    memcpy(own.my_call, "N0CALL", 7);
    CHECK_EQ(pic_send_start(0), TXG_NO_MODE);
    /* another job while it is made: dropped */
    pic_ask_send("WIDE.JPG", 16);
    polls(2);
    pic_ask_thumbs(0);
    polls(5);
    pic_status(&s);
    CHECK(s.mode == PIC_THUMBS && s.send == PIC_S_NONE);
    pic_ask(PIC_CLOSE, 0);
    polls(2);
    heap_free = 40000;                  /* no room for its bytes */
    pic_ask_send("WIDE.JPG", 0);
    polls(3);
    pic_status(&s);
    CHECK_EQ(s.send, PIC_S_FAILED);
    heap_free = 512 * 1024;
    pic_ask(PIC_CLOSE, 0);
    polls(2);
    CHECK_EQ(heap_used, before);
    CHECK_EQ(heap_full, 0);
}

int main(void)
{
    test_capture();
    test_view();
    test_picture();
    test_picture_again();
    test_live();
    test_thumbs();
    test_delete();
    test_open();
    test_send();
    test_not_freed();
    test_folders();
    return check_done("test_pic");
}
