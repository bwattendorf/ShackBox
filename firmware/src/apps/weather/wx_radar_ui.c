/* The WEATHER page's radar view: see wx_radar_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_ui.h"
#include "gps.h"
#include "lang.h"
#include "maiden.h"
#include "net_get.h"
#include "page_mem.h"
#include "popup.h"
#include "remote.h"
#include "settings.h"
#include "shackbox_weather.h"
#include "theme.h"
#include "wx_fetch.h"
#include "wx_radar.h"
#include "wx_radar_ui.h"

#define KEY_H 40

static struct {
    lv_obj_t *box, *canvas, *line, *credit, *rings;
    uint16_t *fb;
    uint8_t *ans;                       /* the answer's room; 0 closed */
    struct wx_get g;
    struct wxr_view v, shown;           /* asked for, and on the screen */
    int zoom, busy, have, wanted, last;
    uint32_t t, wait, utc;              /* the last end and the wait after it; the picture's time */
    int32_t lat, lon;
    int placed;
} r;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* the GPS's place, else the middle of the grid square of SET > My Station */
static void place(void)
{
    struct settings s;
    char grid[7];

    if (gps.on && gps.fix) {
        r.lat = gps.lat_e6;
        r.lon = gps.lon_e6;
        r.placed = 1;
        return;
    }
    settings_get(&s);
    memcpy(grid, s.ft8_grid, 6);
    grid[6] = 0;
    r.placed = !maiden_pos(grid, &r.lat, &r.lon);
}

static void say_line(const char *t, uint32_t colour)
{
    lv_label_set_text(r.line, t);
    lv_obj_set_style_text_color(r.line, ui_c(colour), 0);
}

static void on_zoom(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e), z = k == 2 ? WXR_ZOOM_ALL : r.zoom + k;

    if (z < 0 || z > WXR_ZOOM_ALL || z == r.zoom)
        return;
    r.zoom = z;
    r.wanted = 1;
}

static void on_close(lv_event_t *e)
{
    (void)e;
    wx_radar_ui_close();
}

static lv_obj_t *key(int y, int h, const char *name, lv_event_cb_t cb, int arg)
{
    lv_obj_t *k = ui_box(r.box, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_12, UI_FG, name));
    return k;
}

int wx_radar_ui_open(lv_obj_t *root, int top)
{
    if (r.ans)
        return 0;
    memset(&r, 0, sizeof r);
    if (!(r.fb = page_mem_take(WXR_W * WXR_H * 2, "radar picture")))
        return -1;
    if (!(r.ans = page_mem_take(WXR_ANSWER_MAX, "radar answer"))) {
        vPortFree(r.fb);
        r.fb = 0;
        return -1;
    }
    for (int i = 0; i < WXR_W * WXR_H; i++)
        r.fb[i] = WXR_BG;
    r.zoom = WXR_ZOOM_START;
    r.wanted = 1;
    /* over the page, touches too */
    r.box = ui_box(root, 0, top, LV_HOR_RES, LV_VER_RES - UI_PAGE_TOP - top);
    lv_obj_set_style_bg_color(r.box, ui_c(UI_BG0), 0);
    lv_obj_set_style_bg_opa(r.box, LV_OPA_COVER, 0);
    lv_obj_add_flag(r.box, LV_OBJ_FLAG_CLICKABLE);
    r.canvas = lv_canvas_create(r.box);
    lv_obj_remove_style_all(r.canvas);
    lv_canvas_set_buffer(r.canvas, r.fb, WXR_W, WXR_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(r.canvas, 0, 0);
    r.line = ui_text(r.box, &ui_font_semi_12, UI_FG, "");
    lv_obj_set_pos(r.line, 4, 2);
    r.credit = ui_text(r.box, &ui_font_semi_12, UI_DIM, tr(STR_WX_RADAR_CREDIT));
    lv_obj_set_pos(r.credit, 4, WXR_H - 16);
    r.rings = ui_text(r.box, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(r.rings, LV_ALIGN_TOP_LEFT, WXR_W - 76, WXR_H - 16);
    for (int i = 0; i < 3; i++) {       /* readable over rain */
        lv_obj_t *l = i == 0 ? r.line : i == 1 ? r.credit : r.rings;

        lv_obj_set_style_bg_color(l, ui_c(UI_BG0), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_70, 0);
    }
    key(4, KEY_H, tr(STR_WX_RADAR_NEARER), on_zoom, -1);
    key(4 + KEY_H + 4, KEY_H, tr(STR_WX_RADAR_WIDER), on_zoom, 1);
    key(4 + 2 * (KEY_H + 4), KEY_H, "US", on_zoom, 2);
    ui_return_icon(key(UI_PAGE_RETURN_Y - top, UI_POPUP_RETURN_H, 0, on_close, 0));
    return 0;
}

int wx_radar_ui_is_open(void)
{
    return r.ans != 0;
}

static const char *why(int e)
{
    return tr_id(e == NG_NO_WIFI ? STR_WX_RADAR_NO_WIFI : e == NG_NOT_CHECKED ? STR_WX_RADAR_UNCHECKED
                 : STR_WX_RADAR_FAILED);
}

static void finished(int e, uint32_t utc)
{
    const uint8_t *png;
    uint32_t n;
    char t[64];

    r.busy = 0;
    r.last = e;
    r.t = now_ms();
    r.wait = WXR_UI_RETRY_MS;
    if (e == NG_OK && (png = wx_get_body(&r.g, &n))) {
        struct wxr_work *w = page_mem_take(sizeof *w, "radar unpacking");
        int step = 0;

        if (w && wxr_decode(w, png, n, r.fb) == WXR_OK) {
            struct settings s;
            int miles;

            settings_get(&s);
            miles = !(s.wx_units & SBX_WX_UNIT_KM);
            if (r.placed)
                step = wxr_marks(&r.v, r.lat, r.lon, miles, r.fb);
            r.have = 1;
            r.shown = r.v;
            r.utc = utc;
            r.wait = WXR_UI_AGAIN_MS;
            lv_snprintf(t, sizeof t, tr(STR_WX_RADAR_AT), (int)(utc % 86400 / 3600), (int)(utc % 3600 / 60));
            say_line(t, UI_FG);
            lv_label_set_text(r.credit, tr_id(r.g.unchecked ? STR_WX_RADAR_CREDIT_UNCHECKED : STR_WX_RADAR_CREDIT));
            if (step)
                lv_snprintf(t, sizeof t, "(%d %s)", step, miles ? "mi" : "km");
            else
                t[0] = 0;
            lv_label_set_text(r.rings, t);
        } else {
            r.have = 0;                 /* the picture is background now */
            e = NG_BAD_ANSWER;
        }
        if (w)
            vPortFree(w);
        lv_obj_invalidate(r.canvas);
    }
    if (e != NG_OK) {
        r.last = e;
        say_line(why(e), UI_AMBER);     /* an older picture stays, with this over it */
    }
    wx_get_stop(&r.g);
}

void wx_radar_ui_update(int link, int joined, uint32_t utc)
{
    char path[WXR_PATH_MAX];
    int e;

    if (!r.ans)
        return;
    if (r.busy) {
        if ((e = wx_get_step(&r.g, now_ms())) != NG_BUSY)
            finished(e, utc);
        return;
    }
    if (!r.wanted && now_ms() - r.t < r.wait)
        return;
    if (!joined || !utc) {
        say_line(tr(STR_WX_NEED_WIFI), UI_AMBER);
        return;
    }
    if (!link) {                        /* the forecast's fetch first: one connection */
        if (r.wanted)
            say_line(tr(STR_WX_RADAR_GETTING), UI_FG);
        return;
    }
    place();
    if (r.zoom != WXR_ZOOM_ALL && (!r.placed || !wxr_covered(r.lat, r.lon))) {
        if (r.wanted)
            say_line(tr_id(r.placed ? STR_WX_RADAR_US_ONLY : STR_WX_RADAR_NO_PLACE), UI_AMBER);
        r.wanted = 0;
        r.t = now_ms();
        r.wait = WXR_UI_RETRY_MS;
        return;
    }
    r.wanted = 0;
    wxr_view(&r.v, r.zoom, r.lat, r.lon);
    if (wxr_path(&r.v, path, sizeof path) < 0 ||
        wx_get_start(&r.g, WXR_HOST, path, r.ans, WXR_ANSWER_MAX, utc, now_ms()) != NG_BUSY) {
        finished(NG_BAD_ASK, utc);
        return;
    }
    r.busy = 1;
    say_line(tr(STR_WX_RADAR_GETTING), UI_FG);
}

void wx_radar_ui_gone(void)
{
    if (!r.ans)
        return;
    if (r.busy)
        wx_get_stop(&r.g);
    r.busy = 0;
    vPortFree(r.ans);
    r.ans = 0;
    vPortFree(r.fb);
    r.fb = 0;
    r.box = 0;
}

void wx_radar_ui_close(void)
{
    lv_obj_t *box = r.box;

    if (!r.ans)
        return;
    lv_canvas_set_buffer(r.canvas, r.fb, 0, 0, LV_COLOR_FORMAT_RGB565);     /* not drawn from once it is given back */
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    wx_radar_ui_gone();
    lv_obj_delete_async(box);           /* its own key's touch ends first */
}

void wx_radar_ui_say(void)
{
    if (r.ans)
        say("radar: %s, zoom %d, last end %d\n", r.busy ? "fetching" : r.have ? "shown" : "no picture", r.zoom, r.last);
}
