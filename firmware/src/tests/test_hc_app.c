/* hamclock_app.c, the HamClock app's glue (apps/kit): its start (the
 * clock from the hand-over, the GPS task), the card read (the GPS on or
 * off as ShackBox keeps it), on stand-ins for the kit, the card, the GPS
 * and the screen (hc_ui.h), which record what they are asked. */
#include "host.h"
#include <stdio.h>
#include "lib.h"
#include "handover.h"
#include "settings.h"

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
const char *sdp_file_name(int f) { return f == SDF_STATIONS ? "STATIONS.CSV" : "LOOKUP.BIN"; }
int sdp_file_dir(int f, uint32_t *dir) { *dir = 5; return 0; }
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    if (strcmp(name, "STATIONS.CSV"))
        return -1;
    *cluster = 9;
    *size = stations_size;
    return 0;
}
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    if (size > room)
        return -1;
    memset(dest, 'x', size);
    return 0;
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
    stations_size = 8191;               /* the most it takes */
    app_def.card_ready();
    CHECK(csv_set != 0);
    CHECK_EQ(too_big_size, 0u);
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

int main(void)
{
    test_start();
    test_console();
    test_too_big();
    return check_done("test_hc_app");
}
