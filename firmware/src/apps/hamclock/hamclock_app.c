/* HAMCLOCK.BIN: the app (apps/kit/app_kit.h) around the HamClock screen
 * (hc_ui.h): the full-size world map with the gray line, the sun and the
 * moon, the operator's own place and the stations the card places, and a
 * LOOKUP view of the cached call records. Receive and display only: it
 * keys nothing (no gen_tx, no app_tx), fetches nothing and writes nothing.
 *
 * The card's part, read once at start into the app's own static buffers
 * (no heap: an app has none of ShackBox's FreeRTOS heap, docs/APPS.md):
 * \SHACKBOX\CONFIG\STATIONS.CSV (the hotspot's and decoders' own saved
 * positions, hs_pos.h's format) and \SHACKBOX\CONFIG\LOOKUP.BIN (the
 * cache of online call lookups, lookup_view.h), and the land outline,
 * WORLD.MAP (\SHACKBOX\MAPS, else \IC-705; world_card.h), drawn as the
 * CLOCK page draws it; a missing or bad map leaves the grid, the gray
 * line and the markers, with a short note. Online lookups themselves need HTTPS,
 * which this radio does not have yet, so nothing is fetched: the LOOKUP
 * view shows the card's cached records and says the services are off. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "fat.h"
#include "gps.h"
#include "handover.h"
#include "hc_ui.h"
#include "kit_station.h"
#include "lib.h"
#include "lookup_view.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "world_card.h"

#define STATIONS_BUF 8192

static char stations_buf[STATIONS_BUF];         /* STATIONS.CSV, NUL-ended */
static uint8_t look_buf[LOOKUP_FILE_MAX + 1];   /* LOOKUP.BIN */
static uint8_t map_file[WCARD_ROOM] __attribute__((aligned(4)));   /* WORLD.MAP as read */
static uint8_t map_px[WMAP_BYTES];              /* its pixels, the screen's to draw */
static struct wmap_info map_info;
static int read_done, map_read;

/* EXIT / the return key: back to ShackBox (app_kit_exit, docs/APPS.md) */
static void on_exit(void)
{
    app_kit_exit();
}

/* before the scheduler: the clock and the GPS. An app has no clock: it
 * starts from ShackBox's UTC in the hand-over (left there for the way
 * back), and its own GPS task (from the kit's FreeRTOS heap, as ShackBox's
 * main.c starts it) takes over once the receiver has the time. */
static void start(void)
{
    struct handover h;

    if (handover_peek(HANDOVER, &h))
        hc_ui_set_start_utc(h.utc, 0);  /* the GUI's ms clock starts at 0 here */
    gps_init();
}

static void gui_build(lv_obj_t *scr)
{
    hc_ui_build(scr, on_exit);
}

/* the console's "hc" (the remote task) asks; the GUI task does it (LVGL
 * is the GUI task's alone), as app/ui_cmd.c's ui_request */
static struct {
    int view;                           /* -1 nothing asked, 0 the map, 1 LOOKUP */
    int has_call;
    char call[LOOKUP_CALL_MAX + 1];
} req = { -1, 0, "" };

static void gui_tick(void)
{
    char call[LOOKUP_CALL_MAX + 1];
    int view, has_call;

    taskENTER_CRITICAL();
    view = req.view;
    has_call = req.has_call;
    memcpy(call, req.call, sizeof call);
    req.view = -1;
    req.has_call = 0;
    taskEXIT_CRITICAL();
    if (has_call)
        hc_ui_lookup_call(call);
    if (view >= 0)
        hc_ui_view(view);
    hc_ui_tick();
}

/* any task: ask the GUI task for @view (0 map, 1 LOOKUP), with @call (or 0) */
static void ask(int view, const char *call)
{
    taskENTER_CRITICAL();
    if (call) {
        int i = 0;

        for (; call[i] && i < LOOKUP_CALL_MAX; i++)
            req.call[i] = call[i];
        req.call[i] = 0;
        req.has_call = 1;
    }
    req.view = view;
    taskEXIT_CRITICAL();
}

static int on_input(const struct input_event *e)
{
    return hc_ui_input(e);
}

static uint8_t heard_file[(HEARD_CACHE_MAX + 511) / 512 * 512] __attribute__((aligned(4)));
static sbx_heard_spot heard_spots[HEARD_MAX];

/* a \SHACKBOX\CONFIG file (SDF_*) of at most @max bytes into @dest (a
 * buffer of @buf_size bytes, whose whole sectors fat_load may fill: so
 * @max rounded up to a sector must fit in it): 0 and the bytes read
 * (*@len); -2 for a file too big (its size in *@len); -1 for no card, no
 * file or a read error. Heap-free: the remote task (the card's owner)
 * reads it straight into the app's buffer. */
static int read_config(int sdf, uint8_t *dest, uint32_t max, uint32_t buf_size, uint32_t *len)
{
    uint32_t dir, cluster, size;

    *len = 0;
    if (sdp_file_dir(sdf, &dir))
        return -1;
    if (fat_find_in(dir, sdp_file_name(sdf), 0, &cluster, &size))
        return -1;
    if (size > max) {
        *len = size;
        return -2;
    }
    if (fat_load(cluster, size, dest, buf_size / 512 * 512))
        return -1;
    *len = size;
    return 0;
}

/* WORLD.MAP once (the remote task): its land to the screen, or none and
 * why. Once only: the screen draws from map_px from then on, so it is
 * never parsed into again. */
static void read_map(void)
{
    uint32_t size;
    int r;

    if (map_read)
        return;
    map_read = 1;
    r = wcard_load(map_file, sizeof map_file, map_px, &map_info, &size);
    hc_ui_set_land(r == WCARD_OK ? map_px : 0, &map_info, wcard_note(r));
}

/* the remote task, the card's owner: read the card's files once */
static void card_ready(void)
{
    struct settings s;
    uint32_t len;
    int r;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* on or off as ShackBox keeps it (SET > GPS) */
    r = read_config(SDF_STATIONS, (uint8_t *)stations_buf, sizeof stations_buf - 1, sizeof stations_buf, &len);
    if (!r) {
        stations_buf[len] = 0;
        hc_ui_set_stations(stations_buf);
    } else {
        hc_ui_set_stations(0);
    }
    hc_ui_stations_too_big(r == -2 ? len : 0, sizeof stations_buf - 1);   /* said on the screen */
    if (!read_config(SDF_LOOKUP, look_buf, LOOKUP_FILE_MAX, sizeof look_buf, &len))
        hc_ui_set_lookup(look_buf, len);
    else
        hc_ui_set_lookup(0, 0);
    if (!read_config(SDF_HEARD, heard_file, HEARD_CACHE_MAX, sizeof heard_file, &len)) {
        int own = 0, n;
        int32_t lat = 0, lon = 0;
        int64_t as_of = 0;

        n = heard_cache_read(heard_file, len, heard_spots, HEARD_MAX, &own, &lat, &lon, &as_of);
        hc_ui_set_heard(heard_spots, n, own, lat, lon, as_of);
    }
    read_map();
    read_done = 1;
}

static void card_poll(void)
{
    (void)read_done;                    /* one-shot read in card_ready */
}

static void leaving(void)
{
    hc_ui_closed();
}

static int cmd_hc(int argc, char **argv)
{
    if (argc >= 1 && same_text(argv[0], "lookup")) {
        ask(1, argc >= 2 ? argv[1] : 0);
        say("HamClock: LOOKUP (card's cached records only; online lookups off, need HTTPS)\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "map")) {
        ask(0, 0);
        say("HamClock: map\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    say("HamClock: the world map, the gray line, the sun and the moon, our place and the\n");
    say("  card's stations; LOOKUP shows the card's cached call records. Nothing is sent.\n");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "hc", "[lookup [CALL] | map]", 0,
      "HamClock: the map, or the LOOKUP view of the card's cached call records", cmd_hc },
};

static void info(void)
{
    say("HamClock: world map, gray line, sun, moon; LOOKUP from the card (no network)\n");
}

const struct app_def app_def = {
    .name = "HAMCLOCK",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .input = on_input,
    .card_ready = card_ready,
    .card_poll = card_poll,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* a station on the map tapped: its page */
};
