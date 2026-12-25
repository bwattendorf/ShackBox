/* MAP.BIN: the offline street map (apps/map/map_render.c, crates/mapfile),
 * the operator's own place from the GPS (or the My Station grid), the APRS
 * and decoded stations the card knows (\SHACKBOX\CONFIG\STATIONS.CSV,
 * hs_pos.h's format, as the HamClock app reads them) as dots, with the
 * distance and bearing to the station in focus. Pan by a drag, zoom by
 * MAIN, step the focus by MULTI; CENTRE goes back to our place.
 *
 * Receive and display only: it keys nothing (no gen_tx, no app_tx),
 * fetches nothing and writes nothing to the card. No heap (an app has none
 * of ShackBox's): the station list, the map's frame buffer and the read
 * buffers are the app's own static memory. The map data is
 * (c) OpenStreetMap contributors (ODbL); the credit is always on screen. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "fat.h"
#include "gps.h"
#include "hc_stations.h"
#include "lib.h"
#include "maiden.h"
#include "map_render.h"
#include "map_ui.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "world_st.h"

#define STATIONS_BUF 8192

static char stations_buf[STATIONS_BUF];
static struct wst_list list;
static int loaded;

static uint32_t now_s(void)
{
    return (uint32_t)(xTaskGetTickCount() / pdMS_TO_TICKS(1000));
}

static void on_exit(void)
{
    app_kit_exit();
}

static void gui_build(lv_obj_t *scr)
{
    map_ui_build(scr, on_exit);
}

static void gui_tick(void)
{
    map_ui_tick();
}

static int on_input(const struct input_event *e)
{
    return map_ui_input(e);
}

/* a \SHACKBOX\CONFIG file into @dest (as the HamClock app reads it): 0 and
 * the length, -1 none or a read error, -2 too big */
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

/* our own place: the GPS fix, else the My Station grid's middle */
static void update_me(void)
{
    struct settings s;
    int32_t lat, lon;

    if (gps.fix) {
        map_render_set_me(1, gps.lat_e6, gps.lon_e6);
        return;
    }
    settings_get(&s);
    if (s.ft8_grid[0] && maiden_pos(s.ft8_grid, &lat, &lon) == 0)
        map_render_set_me(1, lat, lon);
    else
        map_render_set_me(0, 0, 0);
}

/* the remote task, once the card is read */
static void card_ready(void)
{
    struct settings s;
    uint32_t len;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* on or off as ShackBox keeps it */
    wst_clear(&list);
    if (read_config(SDF_STATIONS, (uint8_t *)stations_buf, sizeof stations_buf - 1,
                    sizeof stations_buf, &len) == 0) {
        stations_buf[len] = 0;
        hc_stations_load(&list, stations_buf, now_s(), 0);
    }
    map_render_set_stations(&list);
    map_render_scan_files();
    update_me();
    loaded = 1;
}

static void card_poll(void)
{
    if (!loaded)
        return;
    update_me();
    map_render_poll(now_s());
}

static void leaving(void)
{
    map_ui_closed();
}

static int cmd_map(int argc, char **argv)
{
    struct map_read r;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    map_render_read(&r);
    say("MAP: %d map file(s) on the card; %s; %d m/px; %s\n", map_render_file_count(),
        r.status, r.zoom_pct, r.have_me ? "our place known" : "no position yet");
    say("  %s%s%s; receive and display only, nothing is sent\n", r.focus[0] ? r.focus : "(no station in focus)",
        r.credit[0] ? "; " : "", r.credit);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "map", "", 0, "MAP: the street map's state (receive and display only)", cmd_map },
};

static void start(void)
{
    map_render_init();
    gps_init();
}

static void info(void)
{
    say("MAP: offline street map, our place, APRS/decoded stations; nothing is sent\n");
}

const struct app_def app_def = {
    .name = "MAP",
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
};
