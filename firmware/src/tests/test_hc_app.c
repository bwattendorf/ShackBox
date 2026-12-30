/* hamclock_app.c, the HamClock app's glue (apps/kit): its start (the
 * clock from the hand-over, the GPS task), the card read (the GPS on or
 * off as ShackBox keeps it), on stand-ins for the kit, the card, the GPS
 * and the screen (hc_ui.h), which record what they are asked. */
#include "host.h"
#include <stdio.h>
#include "lib.h"
#include "handover.h"
#include "settings.h"
#include "errors.h"
#include "sd_paths.h"
#include "world_map.h"
#include "kit_station.h"

struct handover sim_handover;           /* handover.h's HANDOVER here (SIM) */

/* ---- the GPS */
static int gps_inits, gps_on_asked = -1;
void gps_init(void) { gps_inits++; }
void gps_set_on(int on) { gps_on_asked = on; }

/* ---- the settings */
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

/* ---- the kit and the console */
void app_kit_exit(void) {}
const struct kit_station_if kit_station;        /* the station page: tests/test_kit_station.c */
/* app_image.c's whole-image check is not used here (handover.c needs only
   its file-name check) */
const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }
void say(const char *fmt, ...) { (void)fmt; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

/* ---- the card: \SHACKBOX\CONFIG with STATIONS.CSV of @stations_size */
static uint32_t stations_size = 20;
#define HEARD_CLUSTER 31                /* HEARD.BIN of @heard_len bytes, 0 none */
static uint8_t heard_card[8192];
static uint32_t heard_len;
const char *sdp_file_name(int f) { return f == SDF_STATIONS ? "STATIONS.CSV" : f == SDF_HEARD ? "HEARD.BIN" : "LOOKUP.BIN"; }
int sdp_file_dir(int f, uint32_t *dir) { *dir = 5; return 0; }
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    if (!strcmp(name, "HEARD.BIN") && heard_len) {
        *cluster = HEARD_CLUSTER;
        *size = heard_len;
        return 0;
    }
    if (strcmp(name, "STATIONS.CSV"))
        return -1;
    *cluster = 9;
    *size = stations_size;
    return 0;
}
/* ... and WORLD.MAP (cluster MAP_CLUSTER) of @map_len bytes from @map, or
   none (@map_there 0); @map_fail: the card fails reading it */
#define MAP_CLUSTER 30
uint32_t ic705_dir = 2;
static uint8_t map[8192];
static uint32_t map_len;
static int map_there, map_fail, map_reads;
int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cluster, uint32_t *size)
{
    if (k != SDP_MAPS || strcmp(name, "WORLD.MAP") || !map_there)
        return E_NOFILE;
    *dir = 7;
    *cluster = MAP_CLUSTER;
    *size = map_len;
    return 0;
}
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    /* whole sectors are read, as fat.c's: refused when they do not fit */
    if ((size + 511) / 512 * 512 > room)
        return E_TOOBIG;
    if (cluster == HEARD_CLUSTER) {
        memcpy(dest, heard_card, size);
        return 0;
    }
    if (cluster == MAP_CLUSTER) {
        map_reads++;
        if (map_fail)
            return E_CARD;
        memcpy(dest, map, size);
        return 0;
    }
    memset(dest, 'x', (size + 511) / 512 * 512);
    return 0;
}

/* a made-up map: sea (0), land (1) at x 100..199 on rows 40..139 */
static void make_map(void)
{
    uint32_t c;

    memset(map, 0, sizeof map);
    memcpy(map, "SBWMAP1\n", 8);
    map[8] = 360 & 255; map[9] = 360 >> 8; map[10] = 180;
    map[12] = 2;
    map_len = 16;
    map[map_len++] = 10; map[map_len++] = 30; map[map_len++] = 70;
    map[map_len++] = 60; map[map_len++] = 120; map[map_len++] = 40;
    for (int y = 0; y < 180; y++) {
        int runs[3][2] = { { 0, 360 } }, n = 1;

        if (y >= 40 && y < 140) {
            runs[0][1] = 100;
            runs[1][0] = 1; runs[1][1] = 100;
            runs[2][0] = 0; runs[2][1] = 160;
            n = 3;
        }
        for (int r = 0; r < n; r++)
            for (int left = runs[r][1]; left > 0;) {
                int k = left > 271 ? 271 : left;

                if (k < 16) {
                    map[map_len++] = (uint8_t)(runs[r][0] << 4 | (k - 1));
                } else {
                    map[map_len++] = (uint8_t)(runs[r][0] << 4 | 15);
                    map[map_len++] = (uint8_t)(k - 16);
                }
                left -= k;
            }
    }
    c = crc32(map, map_len);
    for (int i = 0; i < 4; i++)
        map[map_len++] = (uint8_t)(c >> 8 * i);
}

#include "../apps/hamclock/hamclock_app.c"

/* ---- the screen: what it was handed */
static uint32_t start_utc = 0xFFFFFFFFu, start_ms = 0xFFFFFFFFu;
static const char *csv_set;
static int csv_calls;
void hc_ui_build(lv_obj_t *root, void (*exit)(void)) {}
void hc_ui_tick(void) {}
int hc_ui_input(const struct input_event *e) { return 0; }
void hc_ui_closed(void) {}
void hc_ui_set_start_utc(uint32_t utc, uint32_t at_ms) { start_utc = utc; start_ms = at_ms; }
void hc_ui_set_stations(const char *csv) { csv_set = csv; csv_calls++; }
static uint32_t too_big_size = 0xFFFFFFFFu, too_big_max;
void hc_ui_stations_too_big(uint32_t size, uint32_t max) { too_big_size = size; too_big_max = max; }
void hc_ui_set_lookup(const uint8_t *file, uint32_t len) {}
static int heard_calls, heard_n, heard_own;
static int64_t heard_as_of;
static const sbx_heard_spot *heard_s;
void hc_ui_set_heard(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6, int64_t as_of_utc)
{
    heard_calls++;
    heard_s = s;
    heard_n = n;
    heard_own = have_own;
    heard_as_of = as_of_utc;
}
static const uint8_t *land_px;
static struct wmap_info land_info;
static const char *land_note;
static int land_calls;
void hc_ui_set_land(const uint8_t *px, const struct wmap_info *info, const char *note)
{
    land_calls++;
    land_px = px;
    if (px)
        land_info = *info;
    land_note = note;
}
static char call_set[16];
static int view_set = -1, gui_calls;
void hc_ui_lookup_call(const char *call) { gui_calls++; snprintf(call_set, sizeof call_set, "%s", call); }
void hc_ui_view(int lookup) { gui_calls++; view_set = lookup; }
void hc_ui_state(char *out, int size) {}


static void test_start(void)
{
    struct handover h;

    /* started by ShackBox: its UTC from the hand-over, which stays for
       the way back; the GPS task made */
    CHECK_EQ(handover_put(HANDOVER, 14074000, 2, 69, "HAMCLOCK.BIN", 1797897600u), 0);
    CHECK(app_def.start != 0);
    CHECK(app_def.station == &kit_station);
    if (app_def.start)
        app_def.start();
    CHECK_EQ(start_utc, 1797897600u);
    CHECK_EQ(start_ms, 0u);
    CHECK_EQ(gps_inits, 1);
    CHECK_EQ(handover_peek(HANDOVER, &h), 1);
    /* the card read: the GPS switched on as ShackBox keeps it ... */
    set.gps_off = 0;
    app_def.card_ready();
    CHECK_EQ(gps_on_asked, 1);
    /* ... or left off when switched off there */
    set.gps_off = 1;
    app_def.card_ready();
    CHECK_EQ(gps_on_asked, 0);
}

/* STATIONS.CSV bigger than the app's buffer: no stations, and the screen
   told why (not an empty map with no reason) */
static void test_too_big(void)
{
    stations_size = 20;
    app_def.card_ready();
    CHECK(csv_set != 0);
    CHECK_EQ(too_big_size, 0u);
    stations_size = 9000;
    app_def.card_ready();
    CHECK(csv_set == 0);
    CHECK_EQ(too_big_size, 9000u);
    CHECK_EQ(too_big_max, 8191u);
    stations_size = 7681;               /* past the last whole sector below the buffer's end */
    app_def.card_ready();
    CHECK(csv_set != 0);
    CHECK_EQ(too_big_size, 0u);
    stations_size = 8191;               /* the most it takes */
    app_def.card_ready();
    CHECK(csv_set != 0);
    CHECK_EQ(too_big_size, 0u);
}

/* HEARD.BIN, as ShackBox wrote it: its reports to the screen; a damaged
   one none; one too big not read at all */
static void test_heard(void)
{
    static sbx_heard_spot s[2];
    int calls = heard_calls;

    app_def.card_ready();
    CHECK_EQ(heard_calls, calls);       /* no file */
    strcpy(s[0].call, "G0ABC");
    strcpy(s[1].call, "K9XYZ");
    s[0].has_time = s[1].has_time = 1;
    s[0].time_utc = 1797600000;
    s[1].time_utc = 1797599000;
    heard_len = (uint32_t)heard_cache_write(heard_card, sizeof heard_card, s, 2, 1, 42000000, -71000000, 1797600000);
    CHECK(heard_len > 0);
    app_def.card_ready();
    CHECK_EQ(heard_calls, calls + 1);
    CHECK_EQ(heard_n, 2);
    CHECK_EQ(heard_own, 1);
    CHECK(heard_as_of == 1797600000);
    CHECK(heard_n == 2 && !strcmp(heard_s[1].call, "K9XYZ"));
    heard_card[heard_len / 2] ^= 1;
    app_def.card_ready();
    CHECK(heard_n <= 0);
    calls = heard_calls;
    heard_len = HEARD_CACHE_MAX + 1;
    app_def.card_ready();
    CHECK_EQ(heard_calls, calls);
    heard_len = 0;
}

/* the console's "hc" runs in the remote task: it only asks; the GUI task
   (gui_tick) does it, LVGL being the GUI task's alone */
static void test_console(void)
{
    char a0[] = "lookup", a1[] = "k1abc", m0[] = "map", bad[] = "x";
    char *lookup[] = { a0, a1 }, *map[] = { m0 }, *other[] = { bad };

    gui_calls = 0;
    CHECK_EQ(cmd_hc(2, lookup), CMD_OK);
    CHECK_EQ(gui_calls, 0);             /* nothing of the screen touched from here */
    app_def.gui_tick();
    CHECK_STR(call_set, "k1abc");
    CHECK_EQ(view_set, 1);
    gui_calls = 0;
    app_def.gui_tick();                 /* asked once, done once */
    CHECK_EQ(gui_calls, 0);
    CHECK_EQ(cmd_hc(1, map), CMD_OK);
    CHECK_EQ(gui_calls, 0);
    app_def.gui_tick();
    CHECK_EQ(view_set, 0);
    CHECK_EQ(gui_calls, 1);             /* no call with "map" */
    CHECK_EQ(cmd_hc(1, other), CMD_USAGE);
}

static int land_count(const uint8_t *px)
{
    int n = 0;

    for (int y = 0; y < WMAP_H; y++)
        for (int x = 0; x < WMAP_W; x++)
            n += wmap_px(px, x, y) != 0;
    return n;
}

/* the card's read: WORLD.MAP into the app's own buffers (no heap) and
   its land handed to the screen; a missing or bad file: no land and a
   short note for the map, the rest of the card read as before */
static void test_land(void)
{
    /* a good map: its land and colours, no note */
    make_map();
    map_there = 1;
    map_fail = 0;
    map_read = 0;                       /* the earlier tests read it (none there) */
    land_calls = map_reads = 0;
    land_px = 0;
    land_note = "unset";
    app_def.card_ready();
    CHECK_EQ(land_calls, 1);
    CHECK(land_px != 0);
    if (land_px) {
        CHECK_EQ(land_count(land_px), 100 * 100);
        CHECK_EQ(wmap_px(land_px, 150, 90), 1);
        CHECK_EQ(wmap_px(land_px, 50, 90), 0);
    }
    CHECK_EQ(land_info.colours, 2);
    CHECK_EQ(land_info.rgb[1][1], 120);
    CHECK(land_note != 0 && !land_note[0]);
    CHECK(csv_set != 0);                /* STATIONS.CSV read as before */
    /* read once: a later card_ready (the app's own restart of the card)
       does not parse into the buffer the screen is drawing from */
    app_def.card_ready();
    CHECK_EQ(map_reads, 1);

    /* missing */
    map_read = 0;
    map_there = 0;
    app_def.card_ready();
    CHECK(land_px == 0);
    CHECK(land_note != 0);
    if (land_note)
        CHECK_STR(land_note, "WORLD map file missing");
    CHECK(csv_set != 0);

    /* a flipped byte: refused, no land drawn, the reason given */
    map_read = 0;
    make_map();
    map[40] ^= 0x10;
    map_there = 1;
    app_def.card_ready();
    CHECK(land_px == 0);
    if (land_note)
        CHECK_STR(land_note, wmap_error(WMAP_E_CRC));

    /* cut short */
    map_read = 0;
    make_map();
    map_len -= 5;
    app_def.card_ready();
    CHECK(land_px == 0);
    CHECK(land_note != 0 && land_note[0]);

    /* a card error while reading it */
    map_read = 0;
    make_map();
    map_fail = 1;
    app_def.card_ready();
    CHECK(land_px == 0);
    CHECK(land_note != 0 && land_note[0]);
    map_fail = 0;

    /* and a good one again after all that */
    map_read = 0;
    app_def.card_ready();
    CHECK(land_px != 0);
    if (land_px)
        CHECK_EQ(land_count(land_px), 100 * 100);
}

int main(void)
{
    test_start();
    test_console();
    test_too_big();
    test_heard();
    test_land();
    return check_done("test_hc_app");
}
