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

/* the last source pixel drawn to @d of @o (of @w): the blocks go left to
 * right, top to bottom, so the furthest one */
static int last_src(int d, int o, int w)
{
    int x = w - 1;

    while (x > 0 && x * o / w != d)
        x--;
    return x;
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
    px = pic_view_pixels();
    CHECK(px != 0);
    if (px) {
        static const int at[][2] = { { 0, 0 }, { 297, 223 }, { 149, 112 }, { 13, 200 } };

        for (int i = 0; i < 4; i++) {
            int x = last_src(at[i][0], 298, 640), y = last_src(at[i][1], 224, 480);

            CHECK_EQ(px[at[i][1] * 298 + at[i][0]], pic_565((uint8_t)red(x, 640), (uint8_t)green(y, 480), 0x80));
        }
    }
    CHECK_EQ(heap_used, 2);             /* pic_init's, the pixels */
    pic_ask(PIC_VIEW, "PROG.JPG");
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_FAILED);
    CHECK(has(pic_view_text(), "not a baseline JPEG"));
    CHECK(!pic_view_pixels());
    CHECK_EQ(heap_used, 1);
    pic_ask(PIC_VIEW, "CAT.JPG");
    pic_poll();
    pic_ask(PIC_UNVIEW, 0);
    pic_poll();
    pic_status(&s);
    CHECK_EQ(s.view, PIC_V_NONE);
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
    pic_ask(PIC_UNVIEW, 0);
    pic_poll();
    CHECK(fsck());
}

int main(void)
{
    test_capture();
    test_view();
    test_picture();
    test_picture_again();
    test_not_freed();
    test_folders();
    return check_done("test_pic");
}
