/* dvpic.c: Icom's D-STAR pictures out of a call's data. Packets made up
 * here (their tiles coded by this test's own bit writer), then a real
 * transmission of an ID-52 recorded by PICTURE, with no call sign in it
 * (tests/data/dvpic). The files made are read back by the viewer's own
 * decoder, LVGL's TJpgDec, and the colours looked at. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../third_party/lvgl/src/libs/tjpgd/tjpgd.h"
#include "../app/picfile.h"
#include "../app/dvpic.h"

static struct dvp_rx rx;
static struct dvp_pic pic;
static uint8_t store[256 * 1024], file[300 * 1024], px[480][640][3];

/* ------------------------------------------------------------ reading the file back */

static uint32_t file_n, file_at;

static size_t in(JDEC *d, uint8_t *buf, size_t n)
{
    (void)d;
    if (n > file_n - file_at)
        n = file_n - file_at;
    if (buf)
        memcpy(buf, file + file_at, n);
    file_at += (uint32_t)n;
    return n;
}

static int out(JDEC *d, void *bitmap, JRECT *r)
{
    const uint8_t *p = bitmap;

    (void)d;
    for (int y = r->top; y <= r->bottom; y++)
        for (int x = r->left; x <= r->right; x++, p += 3)
            memcpy(px[y][x], p, 3);
    return 1;
}

/* the picture's file made in parts of @step bytes and decoded: 1 */
static int decode(int step, int w, int h)
{
    static uint8_t pool[4096];
    static JDEC jd;
    int n;

    dvp_file(&pic);
    file_n = file_at = 0;
    while ((n = dvp_read(&pic, file + file_n, step)) > 0)
        file_n += (uint32_t)n;
    CHECK_EQ(file_n, dvp_size(&pic));
    memset(px, 0, sizeof px);
    if (jd_prepare(&jd, in, pool, sizeof pool, 0) != JDR_OK || jd.width != w || jd.height != h)
        return 0;
    return jd_decomp(&jd, out, 0) == JDR_OK;
}

/* the pixel is about this colour */
static int is(int x, int y, int r, int g, int b)
{
    const uint8_t *p = px[y][x];        /* blue first */

    return abs(p[2] - r) < 24 && abs(p[1] - g) < 24 && abs(p[0] - b) < 24;
}

/* the tiles' own pixels against the picture just decoded: the largest
 * difference of a colour, over all the tiles here */
static int against(void)
{
    uint8_t rgb[16 * 16 * 3];
    int most = 0;

    for (int i = 0; i < pic.cols * pic.rows; i++) {
        if (!dvp_pixels(&pic, i, rgb)) {
            CHECK(!pic.at[i]);
            continue;
        }
        for (int y = 0; y < 16 && i / pic.cols * 16 + y < pic.h; y++)
            for (int x = 0; x < 16; x++)
                for (int c = 0; c < 3; c++) {
                    int d = abs(rgb[(16 * y + x) * 3 + c] - px[i / pic.cols * 16 + y][i % pic.cols * 16 + x][2 - c]);

                    most = d > most ? d : most;
                }
    }
    return most;
}

/* ------------------------------------------------------------ packets made here */

static uint8_t mcu[64];
static int mcu_bits;

static void put(int v, int n)
{
    while (n-- > 0) {
        if (v >> n & 1)
            mcu[mcu_bits / 8] |= (uint8_t)(0x80 >> mcu_bits % 8);
        mcu_bits++;
    }
}

/* a block: DC @dc of up to 6 bits, then nothing */
static void flat(int dc, int chroma)
{
    static const int code_y[7][2] = { { 0, 2 }, { 2, 3 }, { 3, 3 }, { 4, 3 }, { 5, 3 }, { 6, 3 }, { 14, 4 } };
    static const int code_c[7][2] = { { 0, 2 }, { 1, 2 }, { 2, 2 }, { 6, 3 }, { 14, 4 }, { 30, 5 }, { 62, 6 } };
    const int (*code)[2] = chroma ? code_c : code_y;
    int s = 0;

    while (abs(dc) >> s)
        s++;
    put(code[s][0], code[s][1]);
    put(dc < 0 ? dc + (1 << s) - 1 : dc, s);
    put(chroma ? 0 : 10, chroma ? 2 : 4);       /* the end of the block */
}

/* a tile of one colour (the DC levels): its bytes, stuffed, into @o */
static int tile(uint8_t *o, int y, int cb, int cr)
{
    int n = 0;

    memset(mcu, 0, sizeof mcu);
    mcu_bits = 0;
    flat(y, 0);
    flat(0, 0);
    flat(0, 0);
    flat(0, 0);
    flat(cb, 1);
    flat(cr, 1);
    while (mcu_bits % 8)
        put(1, 1);
    for (int i = 0; i < mcu_bits / 8; i++) {
        o[n++] = mcu[i];
        if (mcu[i] == 0xFF)
            o[n++] = 0;
    }
    return n;
}

static uint8_t pk[400];
static int pk_n;

/* a packet around @n bytes of @data */
static void packet(const char *names, const char *nn, int format, int x, int y, const uint8_t *data, int n)
{
    static const uint8_t esc[] = { 0x00, 0x0D, 0x11, 0x13, 0x1A, 0x24, 0x2C, 0xE7, 0xEF, 0xFD, 0xFE, 0xFF };
    uint8_t bin[100], sum = 0;
    char h[64];

    snprintf(h, sizeof h, "%s,%s", names, nn);
    for (int i = 0; h[i]; i++)
        sum = (uint8_t)(sum + h[i]);
    pk_n = sprintf((char *)pk, "$$Pic,%s%02X", h, sum);
    bin[0] = (uint8_t)format;
    bin[1] = (uint8_t)x;
    bin[2] = (uint8_t)y;
    memcpy(bin + 3, data, (unsigned)n);
    n += 3;
    sum = 0;
    for (int i = 0; i < n; i++)
        sum = (uint8_t)(sum + bin[i]);
    bin[n++] = sum;
    for (int i = 0; i < n; i++) {
        int e = 0;

        for (unsigned k = 0; k < sizeof esc; k++)
            e |= bin[i] == esc[k];
        if (e)
            pk[pk_n++] = 0xEF;
        pk[pk_n++] = e ? bin[i] ^ 0x80 : bin[i];
    }
    pk[pk_n++] = 13;
}

static struct dvp_tile t;

static int send(const uint8_t *p, int n)
{
    int good = 0;

    for (int i = 0; i < n; i++)
        good += dvp_rx_byte(&rx, p[i], &t);
    return good;
}

/* ------------------------------------------------------------ the tests */

static void test_packet(void)
{
    uint8_t d[64], bad[400];
    int n = tile(d, 20, -10, 30), k = 0;

    dvp_rx_reset(&rx);
    packet("N0CALL,CQCQCQ", "0A", 0x09, 19, 14, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK_STR(t.my, "N0CALL");
    CHECK_STR(t.to, "CQCQCQ");
    CHECK_STR(t.nn, "0A");
    CHECK_EQ(t.format, 0x09);
    CHECK_EQ(t.x, 19);
    CHECK_EQ(t.y, 14);
    CHECK_EQ(t.len, n);
    CHECK(!memcmp(t.data, d, (unsigned)n));
    /* no names; other data and half a packet before it */
    CHECK_EQ(send((const uint8_t *)"$$CRC1234,N0CALL>API705:hello\r$$Pic,N0", 39), 0);
    packet(",", "00", 0x01, 0, 0, d, n);
    CHECK(!memcmp(pk, "$$Pic,,,00B8", 12));
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK_STR(t.my, "");
    CHECK_STR(t.to, "");
    CHECK_EQ(rx.good, 2);

    /* any one byte changed: not taken */
    for (int i = 0; i < pk_n; i++) {
        memcpy(bad, pk, (unsigned)pk_n);
        bad[i] ^= 0x01;
        dvp_rx_reset(&rx);
        k += send(bad, pk_n);
    }
    CHECK_EQ(k, 0);
    /* a byte lost */
    for (int i = 0; i < pk_n - 1; i++) {
        dvp_rx_reset(&rx);
        k += send(pk, i) + send(pk + i + 1, pk_n - i - 1);
    }
    CHECK_EQ(k, 0);

    /* the sums right, but no such size, quality or place */
    packet(",", "00", 0x03, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x19, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x04, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x01, 10, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x01, 0, 8, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    packet("TOOLONG99,", "00", 0x01, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 0);
    /* ... or not a whole tile, or more than one */
    packet(",", "00", 0x01, 0, 0, d, n - 1);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x01, 0, 0, d, 0);
    CHECK_EQ(send(pk, pk_n), 0);
    d[n] = 0x55;
    packet(",", "00", 0x01, 0, 0, d, n + 1);
    CHECK_EQ(send(pk, pk_n), 0);
    packet(",", "00", 0x01, 0, 0, (const uint8_t *)"\xFF\xD9\x28\xA2\x8A\x0F", 6);
    CHECK_EQ(send(pk, pk_n), 0);

    /* noise: nothing taken, nothing broken */
    srand(1);
    for (int i = 0; i < 300000; i++) {
        uint8_t c = (uint8_t)(rand() >> 7);

        if (!(i % 97))
            send((const uint8_t *)"$$Pic,,,00B8", 12);
        k += dvp_rx_byte(&rx, c, &t);
    }
    CHECK_EQ(k, 0);
}

static void test_picture(void)
{
    uint8_t d[64];
    int n;

    dvp_rx_reset(&rx);
    /* DC levels at 50 %: Y steps of 16 / 8, colour 17 / 8 */
    n = tile(d, -26, -20, 60);          /* red */
    packet("N0CALL,", "01", 0x01, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    dvp_begin(&pic, &t, store, sizeof store);
    CHECK_EQ(pic.w, 160);
    CHECK_EQ(pic.h, 120);
    CHECK_EQ(pic.cols * pic.rows, 80);
    CHECK_EQ(dvp_put(&pic, &t), 1);
    CHECK_EQ(dvp_put(&pic, &t), 0);     /* heard twice */
    n = tile(d, -50, 60, -10);          /* blue */
    packet("N0CALL,", "01", 0x01, 9, 7, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK(dvp_same(&pic, &t));
    CHECK_EQ(dvp_put(&pic, &t), 1);
    CHECK_EQ(pic.got, 2);
    CHECK(decode(7, 160, 120));
    CHECK(is(8, 8, 254, 0, 1));
    CHECK(is(152, 116, 0, 0, 254));
    CHECK(is(80, 60, 128, 128, 128));   /* not heard */
    CHECK(is(16, 8, 128, 128, 128));
    CHECK(is(143, 116, 128, 128, 128));
    CHECK(against() <= 3);

    /* others: the next number, another sender, another format */
    packet("N0CALL,", "02", 0x01, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK(!dvp_same(&pic, &t));
    packet("K1ABC,", "01", 0x01, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK(!dvp_same(&pic, &t));
    packet("N0CALL,", "01", 0x02, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK(!dvp_same(&pic, &t));

    /* the biggest, its last tile only; no room for a second */
    packet(",", "00", 0x12, 39, 29, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    dvp_begin(&pic, &t, store, (uint32_t)n);
    CHECK_EQ(dvp_put(&pic, &t), 1);
    CHECK(decode(65536, 640, 480));
    CHECK(is(639, 479, 62, 63, 197));    /* at 75 % the steps are half as big */
    CHECK(is(623, 479, 128, 128, 128));
    packet(",", "00", 0x12, 0, 0, d, n);
    CHECK_EQ(send(pk, pk_n), 1);
    CHECK_EQ(dvp_put(&pic, &t), -1);
    CHECK_EQ(pic.no_room, 1);
    CHECK_EQ(pic.got, 1);
}

/* a 160 x 120 picture @p in @room with the tiles @a to @z, their level @y */
static void some(struct dvp_pic *p, uint8_t *room, uint32_t size, const char *nn, int a, int z, int y)
{
    uint8_t d[64];
    int n = tile(d, y, 0, 0);

    p->w = 0;
    for (int i = a; i < z; i++) {
        packet("N0CALL,", nn, 0x01, i % 10, i / 10, d, n);
        CHECK_EQ(send(pk, pk_n), 1);
        if (!p->w)
            dvp_begin(p, &t, room, size);
        dvp_put(p, &t);
    }
}

static void test_merge(void)
{
    static struct dvp_pic old;
    static uint8_t room[4096];

    dvp_rx_reset(&rx);
    some(&old, room, sizeof room, "06", 0, 46, 30);
    some(&pic, store, sizeof store, "06", 54, 80, -30);
    CHECK_EQ(dvp_merge(&pic, &old), 46);
    CHECK_EQ(pic.got, 72);
    CHECK(decode(999, 160, 120));
    CHECK(is(8, 8, 188, 188, 188));     /* 128 + 30 * 16 / 8 */
    CHECK(is(152, 116, 68, 68, 68));
    CHECK(is(100, 72, 128, 128, 128));  /* 46: in neither */
    CHECK_EQ(dvp_merge(&pic, &old), 0); /* nothing new */

    /* the same number, other tiles: another picture, left as it was */
    some(&pic, store, sizeof store, "06", 40, 80, -30);
    CHECK_EQ(dvp_merge(&pic, &old), -1);
    CHECK_EQ(pic.got, 40);
    /* one damaged tile that got through does not make it another */
    some(&pic, store, sizeof store, "06", 0, 20, 30);
    pic.store[pic.at[3] >> 12] ^= 1;
    CHECK_EQ(dvp_merge(&pic, &old), 26);
    some(&pic, store, sizeof store, "07", 50, 80, 30);
    CHECK_EQ(dvp_merge(&pic, &old), -1);
    /* no room for all of them */
    some(&pic, store, 10 * (old.at[0] & 0xFFF), "06", 50, 55, 30);
    CHECK_EQ(dvp_merge(&pic, &old), 5);
    CHECK_EQ(pic.got, 10);
}

/* a call kept by PICTURE: its picture's tiles */
static int recorded(const char *name)
{
    static uint8_t raw[128 * 1024];
    struct pic_data pd;
    char path[80];
    FILE *fp;
    long n, o = PIC_MAGIC_LEN;

    snprintf(path, sizeof path, "../../tests/data/dvpic/%s", name);
    fp = fopen(path, "rb");
    CHECK(fp != 0);
    if (!fp)
        return 0;
    n = (long)fread(raw, 1, sizeof raw, fp);
    fclose(fp);
    pic_data_reset(&pd);
    dvp_rx_reset(&rx);
    memset(&pic, 0, sizeof pic);
    for (; o + 2 <= n; o += 2 + raw[o + 1]) {
        int k = raw[o] == 'F' ? pic_data_frame(&pd, raw[o + 2], raw + o + 3) : PIC_D_NONE;

        for (int i = 0; (k == PIC_D_FAST || k == PIC_D_SIMPLE) && i < pd.out_n; i++)
            if (dvp_rx_byte(&rx, pd.out[i], &t)) {
                if (!pic.w)
                    dvp_begin(&pic, &t, store, sizeof store);
                CHECK(dvp_same(&pic, &t));
                dvp_put(&pic, &t);
            }
    }
    return pic.got;
}

static void test_recorded(void)
{
    /* an ID-52's TX ALL, 160 x 120 at 25 %: the colour bars */
    CHECK_EQ(recorded("id52_25.dvraw"), 80);
    CHECK_EQ(pic.quality, 25);
    CHECK_STR(pic.my, "");
    CHECK(decode(512, 160, 120));
    CHECK(is(30, 25, 255, 255, 0));
    CHECK(is(50, 25, 0, 255, 255));
    CHECK(is(70, 25, 0, 255, 0));
    CHECK(is(90, 25, 255, 0, 255));
    CHECK(is(110, 25, 255, 0, 0));
    CHECK(is(130, 25, 0, 0, 255));
    CHECK(is(150, 25, 0, 0, 0));
    CHECK(against() <= 6);
}

/* ------------------------------------------------------------ sending */

static uint8_t stream[256 * 1024];
static uint32_t stream_n;

/* the ID-52's packets made anew from what they carry: the same bytes */
static void test_same_packets(void)
{
    static uint8_t raw[64 * 1024];
    static struct pic_data pd;
    FILE *fp = fopen("../../tests/data/dvpic/id52_25.dvraw", "rb");
    uint8_t p[DVP_PACKET];
    int n = 0, same = 0, from = 0, c, size = 0;

    CHECK(fp != 0);
    if (!fp)
        return;
    pic_data_reset(&pd);
    for (int i = 0; i < PIC_MAGIC_LEN; i++)
        fgetc(fp);
    while ((c = fgetc(fp)) != EOF) {
        uint8_t r[256];
        int len = fgetc(fp);

        if (len == EOF || (int)fread(r, 1, (size_t)len, fp) != len)
            break;
        if (c == PIC_R_FRAME && pic_data_frame(&pd, r[0], r + 1) == PIC_D_FAST)
            for (int i = 0; i < pd.out_n; i++)
                raw[size++] = pd.out[i];
    }
    fclose(fp);
    dvp_rx_reset(&rx);
    for (int i = 0; i < size; i++)
        if (dvp_rx_byte(&rx, raw[i], &t)) {
            int k = dvp_packet(&t, p, sizeof p);

            while (raw[from] != '$')
                from++;
            same += k == i + 1 - from && !memcmp(p, raw + from, (size_t)k);
            CHECK_EQ(dvp_packet(&t, p, k - 1), 0);
            from = i + 1;
            n++;
        }
    CHECK_EQ(n, 80);
    CHECK_EQ(same, 80);
}

/* a picture's colour at @x, @y */
static void colour(int kind, int x, int y, uint8_t c[3])
{
    static unsigned seed = 7;

    if (kind == 0) {                    /* slopes */
        c[0] = (uint8_t)(x * 255 / 640);
        c[1] = (uint8_t)(y * 255 / 480);
        c[2] = (uint8_t)(255 - x * 255 / 640);
    } else if (kind == 1) {             /* the darkest and lightest side by side */
        c[0] = c[1] = c[2] = (x / 4 + y / 4) & 1 ? 255 : 0;
    } else {                            /* noise: the most bytes */
        for (int i = 0; i < 3; i++, seed = seed * 1103515245 + 12345)
            c[i] = seed >> 16 & 1 ? 255 : 0;
    }
}

/* a whole picture as its packets into stream[] */
static void make(int kind, int format)
{
    static uint8_t mcu_[DVP_PACKET];
    uint8_t rgb[16 * 16 * 3];
    int w, h, q;

    CHECK_EQ(dvp_format(format, &w, &h, &q), 0);
    stream_n = 0;
    memcpy(t.my, "N0CALL", 7);
    memcpy(t.to, "CQCQCQ", 7);
    memcpy(t.nn, "3F", 3);
    t.format = (uint8_t)format;
    t.data = mcu_;
    for (int i = 0; i < w / 16 * ((h + 15) / 16); i++) {
        int n;

        t.x = (uint8_t)(i % (w / 16));
        t.y = (uint8_t)(i / (w / 16));
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                colour(kind, t.x * 16 + x, t.y * 16 + y, rgb + 3 * (16 * y + x));
        t.len = dvp_encode(rgb, q, mcu_, sizeof mcu_);
        CHECK(t.len > 0);
        CHECK_EQ(dvp_encode(rgb, q, mcu_, t.len - 1), 0);
        CHECK_EQ(dvp_encode(rgb, q, mcu_, sizeof mcu_), t.len);
        n = dvp_packet(&t, stream + stream_n, (int)(sizeof stream - stream_n));
        CHECK(n > 0);
        stream_n += (uint32_t)n;
    }
}

/* stream[] sent as a call's frames and received: the tiles in pic */
static int sent(void)
{
    static const uint8_t quiet[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    static struct pic_data pd;
    static struct pic_tx tx;
    uint32_t frames = 0;
    int data = 0, none = 0, bad = 0;

    pic_data_reset(&pd);
    pic_tx_begin(&tx, stream, stream_n);
    dvp_rx_reset(&rx);
    memset(&pic, 0, sizeof pic);
    while (!tx.done && frames < 100000) {
        uint8_t f[12];
        int k = (int)(frames++ % 21), r;

        pic_tx_frame(&tx, quiet, f);
        if (!k)
            CHECK(f[9] == 0x55 && f[10] == 0x2D && f[11] == 0x16);
        r = pic_data_frame(&pd, k, f);
        bad += r == PIC_D_BAD || r == PIC_D_SIMPLE;
        data += r == PIC_D_FAST;
        none += r == PIC_D_OTHER;
        for (int i = 0; r == PIC_D_FAST && i < pd.out_n; i++)
            if (dvp_rx_byte(&rx, pd.out[i], &t)) {
                if (!pic.w)
                    dvp_begin(&pic, &t, store, sizeof store);
                dvp_put(&pic, &t);
            }
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(rx.bad, 0);
    CHECK_EQ(data, (stream_n + 19) / 20);
    CHECK_EQ(none, (data - 1) / 21 * 3 + 1);
    CHECK_EQ(tx.at, stream_n);
    CHECK(frames <= pic_tx_frames(stream_n) && frames + 1 >= pic_tx_frames(stream_n));
    for (int i = 0; i < 50; i++) {      /* asked on: silence, no data */
        uint8_t f[12];
        int k = (int)(frames++ % 21);

        pic_tx_frame(&tx, quiet, f);
        CHECK(!memcmp(f, quiet, 9));
        CHECK(pic_data_frame(&pd, k, f) != PIC_D_FAST);
    }
    return pic.got;
}

/* with voice: 5 bytes a block, a packet's last block shorter, the next
 * packet in a block of its own, as in the ID-52's recordings; the PTT
 * pressed and let go anywhere, every byte once and in order */
static void test_with_voice(void)
{
    static struct pic_data pd;
    static struct pic_tx tx;
    static const uint8_t v[9] = { 9, 8, 7, 6, 5, 4, 3, 2, 1 };

    make(0, 0);
    for (int every = 0; every < 60; every++) {
        uint32_t at = 0, frames = 0;
        int ok = 1, crs = 0;

        pic_data_reset(&pd);
        pic_tx_begin(&tx, stream, stream_n);
        while (!tx.done && frames < 20000) {
            uint8_t f[12];
            int r;

            tx.talk = !every || frames / (uint32_t)every & 1;
            pic_tx_frame(&tx, v, f);
            r = pic_data_frame(&pd, (int)(frames++ % 21), f);
            ok &= r != PIC_D_BAD;
            if (r == PIC_D_SIMPLE) {
                ok &= pd.out_n == 5 || pd.out[pd.out_n - 1] == '\r' || at + (uint32_t)pd.out_n == stream_n;
                for (int i = 0; i < pd.out_n - 1; i++)
                    crs += pd.out[i] == '\r';
            }
            if (r == PIC_D_SIMPLE || r == PIC_D_FAST) {
                ok &= at + (uint32_t)pd.out_n <= stream_n && !memcmp(pd.out, stream + at, (size_t)pd.out_n);
                at += (uint32_t)pd.out_n;
            }
            if (!every)
                ok &= r != PIC_D_FAST && !memcmp(f, v, 9);
        }
        CHECK_EQ(ok, 1);
        CHECK_EQ(crs, 0);
        CHECK_EQ(at, stream_n);
    }
}

static void test_send(void)
{
    static const int off[3] = { 14, 11, 8 };     /* a colour's largest error at 25, 50, 75 */

    test_same_packets();
    test_with_voice();
    for (int size = 0; size < 3; size++)
        for (int q = 0; q < 3; q++) {
            int w = 160 << size, h = 120 << size, most = 0;

            make(0, size << 3 | q);
            CHECK_EQ(sent(), w / 16 * ((h + 15) / 16));
            CHECK_STR(pic.my, "N0CALL");
            CHECK_STR(pic.nn, "3F");
            CHECK_EQ(pic.quality, 25 * (q + 1));
            CHECK(decode(65536, w, h));
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    uint8_t c[3];

                    colour(0, x, y, c);
                    for (int i = 0; i < 3; i++)
                        most = abs(px[y][x][2 - i] - c[i]) > most ? abs(px[y][x][2 - i] - c[i]) : most;
                }
            CHECK(most <= off[q]);
            for (int kind = 1; kind < 3 && size < 2; kind++) {
                make(kind, size << 3 | q);
                CHECK_EQ(sent(), w / 16 * ((h + 15) / 16));
                CHECK(decode(65536, w, h));
            }
        }
    /* one tile's few bytes; nothing at all */
    make(0, 0);
    for (uint32_t n = 1, whole = 0; n < 200; n++) {
        stream_n = n;
        whole += stream[n - 1] == '\r';
        CHECK_EQ(sent(), whole);
    }
    /* the ID-52's own picture, its pixels coded anew: as good as the same */
    CHECK_EQ(recorded("id52_25.dvraw"), 80);
    {
        int most = 0;

        for (int i = 0; i < 80; i++) {
            uint8_t a[768], b[768], m[DVP_PACKET];
            static struct dvp_pic one;

            CHECK(dvp_pixels(&pic, i, a));
            one = pic;
            one.store = m;
            one.at[i] = (uint32_t)dvp_encode(a, 25, m, sizeof m);
            CHECK(dvp_pixels(&one, i, b));
            for (int k = 0; k < 768; k++)
                most = abs(a[k] - b[k]) > most ? abs(a[k] - b[k]) : most;
        }
        CHECK(most <= 60);
    }
}

/* any bytes as a tile: refused, or 256 pixels, and nothing else touched */
static void test_pixels_fuzz(void)
{
    uint8_t rgb[16 * 16 * 3 + 1];
    unsigned seed = 1;
    int shown = 0;

    CHECK_EQ(recorded("id52_25.dvraw"), 80);
    rgb[sizeof rgb - 1] = 0x5A;
    for (int k = 0; k < 20000; k++) {
        int i = k % 80, at;

        seed = seed * 1103515245 + 12345;
        at = (int)(pic.at[i] >> 12) + (int)(seed >> 16) % (int)(pic.at[i] & 0xFFF);
        pic.store[at] ^= (uint8_t)(1 << (seed >> 8 & 7));
        shown += dvp_pixels(&pic, i, rgb);
    }
    CHECK_EQ(rgb[sizeof rgb - 1], 0x5A);
    CHECK(shown > 0 && shown < 20000);
    CHECK(!dvp_pixels(&pic, -1, rgb));
    CHECK(!dvp_pixels(&pic, 80, rgb));
}

/* what the file says of itself, written and read back */
static void test_note(void)
{
    static const char *bad[] = {
        "D-STAR picture from ", "D-STAR picture from N0CALL", "D-STAR picture from N0CALL to CQCQCQ",
        "D-STAR picture from N0CALL to CQCQCQ, 9 of 8 parts", "D-STAR picture from N0CALL to CQCQCQ, 0 of 0 parts",
        "D-STAR picture from TOOLONGCALL to CQCQCQ, 1 of 8 parts", "Made with something else entirely, 1 of 2",
        "D-STAR picture from N0CALL to CQCQCQ, x of 8 parts",
    };
    struct dvp_said s;
    uint8_t d[64], h[256];

    dvp_rx_reset(&rx);
    packet("N0CALL A,CQCQCQ", "01", 0x09, 3, 2, d, tile(d, 0, 0, 0));
    CHECK_EQ(send(pk, pk_n), 1);
    dvp_begin(&pic, &t, store, sizeof store);
    dvp_put(&pic, &t);
    dvp_note(&pic, "2026-12-29 14:01 UTC");
    CHECK_STR(pic.note, "D-STAR picture from N0CALL A to CQCQCQ, 1 of 300 parts, 2026-12-29 14:01 UTC");
    CHECK(decode(100, 320, 240));       /* the decoder passes it by */
    CHECK(dvp_read_note(file, 512, &s));
    CHECK_STR(s.my, "N0CALL A");
    CHECK_STR(s.to, "CQCQCQ");
    CHECK_STR(s.when, "2026-12-29 14:01 UTC");
    CHECK_EQ(s.got, 1);
    CHECK_EQ(s.all, 300);
    for (int n = 0; n < 22 + (int)strlen(pic.note); n++)
        CHECK(!dvp_read_note(file, n, &s));     /* cut short: not read past */
    dvp_note(&pic, "");                 /* no time; no names at all */
    CHECK(decode(100, 320, 240));
    CHECK(dvp_read_note(file, 512, &s));
    CHECK_STR(s.when, "");
    pic.my[0] = pic.to[0] = 0;
    dvp_note(&pic, "");
    CHECK(decode(100, 320, 240));
    CHECK(dvp_read_note(file, 512, &s));
    CHECK_STR(s.my, "");
    CHECK_STR(s.to, "");
    CHECK_EQ(s.all, 300);
    pic.note[0] = 0;                    /* none: as the files of before */
    CHECK(decode(100, 320, 240));
    CHECK(!dvp_read_note(file, 512, &s));
    for (unsigned k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        int n = (int)strlen(bad[k]);

        h[0] = 0xFF, h[1] = 0xD8, h[2] = 0xFF, h[3] = 0xFE, h[4] = 0, h[5] = (uint8_t)(n + 2);
        memcpy(h + 6, bad[k], (unsigned)n);
        CHECK(!dvp_read_note(h, 6 + n, &s));
        CHECK_EQ(s.all, 0);
    }
}

int main(int argc, char **argv)
{
    if (argc == 3) {                    /* test_dvpic RAWnnnnn.BIN OUT.JPG: by hand, from build/test */
        int got = recorded(argv[1]);
        FILE *fp = fopen(argv[2], "wb");

        printf("%d of %d, %d %%, decoded %d", got, pic.cols * pic.rows, pic.quality, decode(65536, pic.w, pic.h));
        printf(", the tiles' own pixels within %d\n", against());
        fwrite(file, 1, file_n, fp);
        fclose(fp);
        return 0;
    }
    test_packet();
    test_picture();
    test_merge();
    test_recorded();
    test_send();
    test_pixels_fuzz();
    test_note();
    return check_done("test_dvpic");
}
