/* hc_card.c on a FAT16 card image in RAM: the HamClock web page's card
 * part. The part of a long SWPC file read (the head of the flux file, the
 * tail of the others, from a sector's start) and cut to whole records at
 * every cut point (always a JSON array of whole objects from the file, or
 * whole lines; nothing when no whole record is left); WORLD.MAP read when
 * asked, handed out byte for byte, kept while held or recently asked,
 * then given back to the heap; a missing map said so and asked again
 * later; the solar files in \SHACKBOX\CONFIG read at the first turn,
 * again only when changed or asked, long ones in part; the heap given
 * back after every job. Made-up data in SWPC's layouts. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/hc_card.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint32_t config_dir, maps_dir;

/* hc_feed_solar's stand-in: what it was handed */
static int got_kind, got_calls;
static uint8_t got[HC_SOLAR_MAX + 1];
static uint32_t got_len;
static int refuse_solar;

int hc_feed_solar(int kind, const uint8_t *buf, uint32_t len)
{
    got_calls++;
    got_kind = kind;
    got_len = len < sizeof got - 1 ? len : sizeof got - 1;
    memcpy(got, buf, got_len);
    got[got_len] = 0;
    return refuse_solar ? -1 : 0;
}

/* hc_feed_wx's: the WEATHER page's record */
static int wx_calls;
static uint32_t wx_len;

int hc_feed_wx(const uint8_t *rec, uint32_t len)
{
    wx_calls++;
    wx_len = len;
    CHECK(rec && rec[0] == 'W');
    return 0;
}

int card_open(void)
{
    return ic705_dir ? 0 : E_NOCARD;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f hc.img; mkfs.vfat -C -F 16 hc.img 16384 >/dev/null") || !(fp = fopen("hc.img", "rb"))) {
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
    CHECK_EQ(sdp_new_dir(SDP_CONFIG, &config_dir), 0);
    CHECK_EQ(sdp_new_dir(SDP_MAPS, &maps_dir), 0);
}

static uint8_t file_buf[96 * 1024] __attribute__((aligned(4)));

static void put(uint32_t dir, const char *name, const char *text, uint32_t n)
{
    memcpy(file_buf, text, n);
    CHECK_EQ(fat_write(dir, name, file_buf, n, 0x5D91, 0), 0);
}

/* a made-up SWPC-like array of @count flat objects, oldest first */
static uint32_t make_json(char *out, uint32_t room, int count)
{
    uint32_t n = 0;

    n += (uint32_t)snprintf(out + n, room - n, "[");
    for (int i = 0; i < count; i++)
        n += (uint32_t)snprintf(out + n, room - n,
                                "%s{\"time_tag\": \"2026-12-18T%02d:%02d:00Z\", \"satellite\": 18, "
                                "\"flux\": 1.%02de-07, \"energy\": \"0.1-0.8nm\", \"n\": %d}",
                                i ? ", " : "", i / 60 % 24, i % 60, i % 100, i);
    n += (uint32_t)snprintf(out + n, room - n, "]\n");
    return n;
}

static uint32_t make_text(char *out, uint32_t room, int lines)
{
    uint32_t n = (uint32_t)snprintf(out, room, ":Product: made-up daily indices\n# header\n");

    for (int i = 0; i < lines; i++)
        n += (uint32_t)snprintf(out + n, room - n, "2026 %02d %02d   %3d   %3d    120      1    *    B1.0  0  0  0  0  0  0  0\n",
                                1 + i / 28 % 12, 1 + i % 28, 70 + i % 50, i % 90);
    return n;
}

/* @what in @s from *@at on: 1 and *@at past it, or 0 */
static int found(const char *s, size_t n, const char *what, size_t *at)
{
    size_t w = strlen(what);

    for (size_t i = *at; i + w <= n; i++)
        if (!memcmp(s + i, what, w)) {
            *at = i + w;
            return 1;
        }
    return 0;
}

/* @s (@n bytes) is "[" + objects of @whole, each whole, + "]": every
 * object in it is found in @whole, in the file's order */
static int whole_objects(const char *s, uint32_t n, const char *whole)
{
    uint32_t i = 1;
    size_t at = 0, wn = strlen(whole);

    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == ' '))     /* the file's own end of line */
        n--;
    if (n < 2 || s[0] != '[' || s[n - 1] != ']')
        return 0;
    while (i < n - 1) {
        uint32_t a, b;
        char obj[256];

        while (i < n - 1 && s[i] != '{')
            if (s[i] != ',' && s[i] != ' ' && s[i] != '\n')
                return 0;
            else
                i++;
        if (i >= n - 1)
            break;
        a = i;
        while (i < n - 1 && s[i] != '}')
            i++;
        if (i >= n - 1)
            return 0;
        b = ++i;
        if (b - a >= sizeof obj)
            return 0;
        memcpy(obj, s + a, b - a);
        obj[b - a] = 0;
        if (!found(whole, wn, obj, &at))
            return 0;
    }
    return 1;
}

static char big[96 * 1024];
static uint8_t cut[sizeof big];

static void test_window(void)
{
    uint32_t off, n;

    hc_solar_window(SBX_HC_KP_JSON, 5000, &off, &n);
    CHECK_EQ(off, 0);
    CHECK_EQ(n, 5000);
    hc_solar_window(SBX_HC_KP_JSON, HC_SOLAR_MAX, &off, &n);
    CHECK_EQ(off, 0);
    CHECK_EQ(n, HC_SOLAR_MAX);
    hc_solar_window(SBX_HC_F107_JSON, 90000, &off, &n);     /* the newest first: the head */
    CHECK_EQ(off, 0);
    CHECK_EQ(n, HC_SOLAR_MAX);
    for (uint32_t size = HC_SOLAR_MAX + 1; size < HC_SOLAR_MAX + 2000; size += 37) {
        int bad = 0;

        for (int k = SBX_HC_KP_JSON; k <= SBX_HC_DAILY_GEOMAG; k++) {
            if (k == SBX_HC_F107_JSON)
                continue;
            hc_solar_window(k, size, &off, &n);
            bad += off % 512 != 0 || off + n != size || n > HC_SOLAR_MAX || n + 512 <= HC_SOLAR_MAX;
        }
        CHECK_EQ(bad, 0);
    }
}

static void test_trim(void)
{
    uint32_t start, n = make_json(big, sizeof big, 400);
    int len, bad = 0, none = 0;

    /* whole: as it is */
    memcpy(cut, big, 1000);
    CHECK_EQ(hc_solar_trim(SBX_HC_XRAY_JSON, cut, 1000, 0, 1000, &start), 1000);
    CHECK_EQ(start, 0);

    /* cut in front at every place: whole objects of the file, in an array */
    for (uint32_t off = 1; off < 2000; off++) {
        uint32_t k = n - off;

        memcpy(cut, big + off, k);
        len = hc_solar_trim(SBX_HC_XRAY_JSON, cut, k, off, n, &start);
        if (len < 0) {
            none++;
            continue;
        }
        bad += !whole_objects((char *)cut + start, (uint32_t)len, big);
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(none, 0);
    /* cut at the end at every place (the flux file's head) */
    bad = none = 0;
    for (uint32_t k = 2; k < 3000; k++) {
        memcpy(cut, big, k);
        len = hc_solar_trim(SBX_HC_F107_JSON, cut, k, 0, n, &start);
        if (len < 0) {
            none++;
            continue;
        }
        bad += start != 0 || !whole_objects((char *)cut, (uint32_t)len, big);
    }
    CHECK_EQ(bad, 0);
    /* only the bytes before the first object's end give nothing */
    CHECK(none > 0 && none < 200);

    /* no whole object left */
    memcpy(cut, "\"x\": 1}, {\"y\": 2", 16);
    CHECK_EQ(hc_solar_trim(SBX_HC_KP_JSON, cut, 16, 512, 4096, &start), -1);
    memcpy(cut, "abc", 3);
    CHECK_EQ(hc_solar_trim(SBX_HC_KP_JSON, cut, 3, 512, 4096, &start), -1);
    CHECK_EQ(hc_solar_trim(SBX_HC_F107_JSON, cut, 3, 0, 4096, &start), -1);
    /* an array of arrays (the older K-index layout): nothing, not broken JSON */
    memcpy(cut, "\"],[\"2026\",\"1\"],[\"2026\",\"2\"]]", 30);
    CHECK_EQ(hc_solar_trim(SBX_HC_KP_JSON, cut, 30, 512, 4096, &start), -1);

    /* text cut in front: from the first whole line */
    n = make_text(big, sizeof big, 300);
    bad = 0;
    for (uint32_t off = 1; off < 300; off++) {
        uint32_t k = n - off;

        memcpy(cut, big + off, k);
        len = hc_solar_trim(SBX_HC_DAILY_SOLAR, cut, k, off, n, &start);
        bad += len <= 0 || big[off + start - 1] != '\n' || start + (uint32_t)len != k;
    }
    CHECK_EQ(bad, 0);
    memcpy(cut, "no newline", 10);
    CHECK_EQ(hc_solar_trim(SBX_HC_DAILY_GEOMAG, cut, 10, 512, 4096, &start), -1);
}

static void test_map(void)
{
    const uint8_t *data = 0;
    uint32_t len = 0, t = 100;
    long blocks = host_heap_blocks;
    static char m[6000];

    for (unsigned i = 0; i < sizeof m; i++)
        m[i] = (char)(i * 7 + 3);
    /* no file: said so, asked again only after a while */
    CHECK_EQ(hc_map_want(t, &data, &len), HC_MAP_READING);
    hc_card_poll(t);
    CHECK_EQ(hc_map_want(t, &data, &len), HC_MAP_NOFILE);
    put(maps_dir, "WORLD.MAP", m, sizeof m);
    hc_card_poll(t + 5);
    CHECK_EQ(hc_map_want(t + 5, &data, &len), HC_MAP_NOFILE);
    t += MAP_RETRY_S;
    CHECK_EQ(hc_map_want(t, &data, &len), HC_MAP_READING);
    hc_card_poll(t);
    CHECK_EQ(hc_map_want(t, &data, &len), HC_MAP_OK);
    CHECK_EQ(len, sizeof m);
    CHECK(data && !memcmp(data, m, sizeof m));
    CHECK_EQ(host_heap_blocks, blocks + 1);
    /* held: kept however long */
    hc_card_poll(t + HC_MAP_KEEP_S + 50);
    CHECK_EQ(map_state, HC_MAP_OK);
    hc_map_drop();
    /* let go, but asked recently: kept */
    CHECK_EQ(hc_map_want(t + HC_MAP_KEEP_S + 50, &data, &len), HC_MAP_OK);
    hc_map_drop();
    hc_card_poll(t + HC_MAP_KEEP_S + 60);
    CHECK_EQ(map_state, HC_MAP_OK);
    /* not asked for long: given back; asked again: read again */
    hc_card_poll(t + 2 * HC_MAP_KEEP_S + 60);
    CHECK_EQ(map_state, HC_MAP_NONE);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(hc_map_want(t + 1000, &data, &len), HC_MAP_READING);
    hc_card_poll(t + 1000);
    CHECK_EQ(hc_map_want(t + 1000, &data, &len), HC_MAP_OK);
    hc_map_drop();
    hc_map_drop();                      /* one too many: no harm */
    CHECK_EQ(map_holds, 0);
    hc_card_poll(t + 2000);
    CHECK_EQ(host_heap_blocks, blocks);
    /* no card */
    {
        uint32_t keep = ic705_dir;

        ic705_dir = 0;
        CHECK_EQ(hc_map_want(t + 3000, &data, &len), HC_MAP_READING);
        hc_card_poll(t + 3000);
        CHECK_EQ(hc_map_want(t + 3000, &data, &len), HC_MAP_NOCARD);
        ic705_dir = keep;
        CHECK_EQ(hc_map_want(t + 3000 + MAP_RETRY_S, &data, &len), HC_MAP_READING);
        hc_card_poll(t + 3000 + MAP_RETRY_S);
        CHECK_EQ(hc_map_want(t + 3000 + MAP_RETRY_S, &data, &len), HC_MAP_OK);
        hc_map_drop();
        hc_card_poll(t + 9000);
        CHECK_EQ(host_heap_blocks, blocks);
    }
}

static void test_solar(void)
{
    static const char kp[] = "[{\"time_tag\":\"2026-12-17T21:00:00\",\"Kp\":1.67,\"a_running\":6,\"station_count\":8}]";
    uint32_t t = 50000, n;
    long blocks = host_heap_blocks;

    /* the first turn: none there */
    got_calls = 0;
    hc_card_poll(t);
    CHECK_EQ(got_calls, 0);
    /* a small one: read whole, at the next look */
    put(config_dir, "KP.JSN", kp, sizeof kp - 1);
    hc_card_poll(t + 10);
    CHECK_EQ(got_calls, 0);             /* not looked at yet */
    hc_card_poll(t + HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 1);
    CHECK_EQ(got_kind, SBX_HC_KP_JSON);
    CHECK_EQ(got_len, sizeof kp - 1);
    CHECK(!memcmp(got, kp, sizeof kp - 1));
    CHECK_EQ(hc_solar_read_count(), 1);
    /* unchanged: not read again; asked: read again at once */
    hc_card_poll(t + 2 * HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 1);
    hc_solar_reload();
    hc_card_poll(t + 2 * HC_SOLAR_EVERY_S + 1);
    CHECK_EQ(got_calls, 2);

    /* long ones: the newest part, whole records */
    n = make_json(big, sizeof big, 500);
    CHECK(n > HC_SOLAR_MAX + 1000);
    put(config_dir, "XRAY.JSN", big, n);
    got_calls = 0;
    hc_solar_reload();
    hc_card_poll(t + 3 * HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 2);             /* KP.JSN read again with it (asked) */
    put(config_dir, "F107.JSN", big, n);
    got_calls = 0;
    hc_card_poll(t + 4 * HC_SOLAR_EVERY_S);     /* only the new one: changed */
    CHECK_EQ(got_calls, 1);
    CHECK_EQ(got_kind, SBX_HC_F107_JSON);
    CHECK(got_len <= HC_SOLAR_MAX && got_len > HC_SOLAR_MAX - 300);
    CHECK(whole_objects((char *)got, got_len, big));
    CHECK(!memcmp(got, big, 100));      /* its head */
    /* the X-ray file, read alone: its tail */
    hc_solar_reload();
    refuse_solar = 1;                   /* a file the library refuses: no harm */
    got_calls = 0;
    hc_card_poll(t + 5 * HC_SOLAR_EVERY_S);
    refuse_solar = 0;
    CHECK_EQ(got_calls, 3);
    /* refused files are not read again until they change */
    got_calls = 0;
    hc_card_poll(t + 6 * HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 0);
    /* a long text file: from a whole line */
    n = make_text(big, sizeof big, 400);
    CHECK(n > HC_SOLAR_MAX);
    put(config_dir, "DGEOMAG.TXT", big, n);
    got_calls = 0;
    hc_card_poll(t + 7 * HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 1);
    CHECK_EQ(got_kind, SBX_HC_DAILY_GEOMAG);
    CHECK(got_len < HC_SOLAR_MAX && !memcmp(got, "2026 ", 5));
    CHECK(!memcmp(got + got_len - 1, "\n", 1));
    CHECK(!memcmp(big + n - got_len, got, got_len));
    /* deleted: forgotten, read again when back */
    CHECK_EQ(fat_delete(config_dir, "KP.JSN"), 0);
    hc_card_poll(t + 8 * HC_SOLAR_EVERY_S);
    put(config_dir, "KP.JSN", kp, sizeof kp - 1);
    got_calls = 0;
    hc_card_poll(t + 9 * HC_SOLAR_EVERY_S);
    CHECK_EQ(got_calls, 1);
    CHECK_EQ(got_kind, SBX_HC_KP_JSON);
    /* no card: nothing, no harm */
    {
        uint32_t keep = ic705_dir;

        ic705_dir = 0;
        hc_solar_reload();
        got_calls = 0;
        hc_card_poll(t + 10 * HC_SOLAR_EVERY_S);
        CHECK_EQ(got_calls, 0);
        ic705_dir = keep;
    }
    CHECK_EQ(host_heap_blocks, blocks);
}

/* WEATHER.BIN: whole, to its own call; again only when it changes */
static void test_wx(void)
{
    static char rec[3164] = "W";
    uint32_t t = 800000;
    long blocks = host_heap_blocks;

    hc_solar_reload();
    wx_calls = 0;
    hc_card_poll(t);
    CHECK_EQ(wx_calls, 0);
    put(config_dir, "WEATHER.BIN", rec, sizeof rec);
    got_calls = 0;
    hc_card_poll(t + HC_SOLAR_EVERY_S);
    CHECK_EQ(wx_calls, 1);
    CHECK_EQ(wx_len, sizeof rec);
    CHECK_EQ(got_calls, 0);
    hc_card_poll(t + 2 * HC_SOLAR_EVERY_S);
    CHECK_EQ(wx_calls, 1);
    hc_solar_reload();                  /* the feed lent again */
    hc_card_poll(t + 3 * HC_SOLAR_EVERY_S);
    CHECK_EQ(wx_calls, 2);
    CHECK_EQ(fat_delete(config_dir, "WEATHER.BIN"), 0);
    CHECK_EQ(host_heap_blocks, blocks);
}

/* the X-ray file's tail: handed over alone */
static void test_xray_tail(void)
{
    uint32_t t = 900000, n = make_json(big, sizeof big, 500);

    CHECK_EQ(fat_delete(config_dir, "KP.JSN"), 0);
    CHECK_EQ(fat_delete(config_dir, "F107.JSN"), 0);
    CHECK_EQ(fat_delete(config_dir, "DGEOMAG.TXT"), 0);
    hc_solar_reload();
    got_calls = 0;
    hc_card_poll(t);
    CHECK_EQ(got_calls, 1);
    CHECK_EQ(got_kind, SBX_HC_XRAY_JSON);
    CHECK(got_len <= HC_SOLAR_MAX && got_len > HC_SOLAR_MAX - 1000);
    CHECK(whole_objects((char *)got, got_len, big));
    CHECK(!memcmp(got + got_len - 32, big + n - 32, 32));   /* the newest, then the file's "]" and end */
}

int main(void)
{
    test_window();
    test_trim();
    make_card();
    test_map();
    test_solar();
    test_wx();
    test_xray_tail();
    return check_done("test_hc_card");
}
