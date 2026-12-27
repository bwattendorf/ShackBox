/* The MAP app's screen: see map_ui.h */
#include "map_ui.h"
#include <string.h>
#include "keys.h"
#include "dials.h"
#include "map_render.h"

#define PANEL_X (MAP_W + 4)             /* 388 */
#define PANEL_W (480 - PANEL_X)         /* 92 */
#define BTN_H   28

enum { K_EXIT = 0, K_ZIN = 1, K_ZOUT = 2, K_CENTRE = 3 };

static struct {
    lv_obj_t *root, *canvas;
    lv_obj_t *status, *zoom, *focus, *legend, *scale, *credit;
    void (*exit)(void);
    uint32_t gen_shown;
    int dragging;
    int last_x, last_y;
} u;

static lv_obj_t *label(lv_obj_t *p, uint32_t colour, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(p);

    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    if (w) {
        lv_obj_set_width(l, w < 0 ? -w : w);
        lv_label_set_long_mode(l, w < 0 ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_WRAP);
    }
    return l;
}

static void on_btn(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (k) {
    case K_EXIT:   if (u.exit) u.exit(); break;
    case K_ZIN:    map_render_zoom(+1); break;
    case K_ZOUT:   map_render_zoom(-1); break;
    case K_CENTRE: map_render_recentre(); break;
    default: break;
    }
}

static void button(lv_obj_t *p, const char *text, int x, int y, int w, int k)
{
    lv_obj_t *b = lv_button_create(p), *l;

    lv_obj_set_size(b, w, BTN_H);
    lv_obj_set_pos(b, x, y);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)k);
}

void map_ui_build(lv_obj_t *root, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.gen_shown = (uint32_t)-1;

    u.canvas = lv_canvas_create(root);
    lv_obj_remove_style_all(u.canvas);
    lv_canvas_set_buffer(u.canvas, (void *)(intptr_t)map_render_fb(), MAP_W, MAP_H,
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(u.canvas, 0, 0);
    lv_obj_clear_flag(u.canvas, LV_OBJ_FLAG_SCROLLABLE);    /* a drag pans, not scrolls */

    /* the OpenStreetMap credit, over the map's bottom-right (ODbL) */
    u.credit = label(root, 0xC8D0E0, 110, MAP_H - 15, -(MAP_W - 116));
    lv_obj_set_style_text_align(u.credit, LV_TEXT_ALIGN_RIGHT, 0);
    u.scale = label(root, 0xE8ECF4, 8, MAP_H - 24, 90);

    /* the panel beside the map */
    u.status = label(root, 0xFFC040, PANEL_X, 4, PANEL_W);
    lv_obj_set_height(u.status, 34);     /* two lines at most */
    lv_label_set_long_mode(u.status, LV_LABEL_LONG_DOT);
    u.zoom = label(root, 0x8890A0, PANEL_X, 38, PANEL_W);
    u.focus = label(root, 0xE8ECF4, PANEL_X, 57, PANEL_W);
    u.legend = label(root, 0x8890A0, PANEL_X, 112, PANEL_W);
    lv_label_set_text(u.legend, "You +\nStations .");

    button(root, "ZOOM+", PANEL_X, 150, PANEL_W, K_ZIN);
    button(root, "ZOOM-", PANEL_X, 150 + (BTN_H + 2), PANEL_W, K_ZOUT);
    button(root, "CENTRE", PANEL_X, 150 + 2 * (BTN_H + 2), PANEL_W, K_CENTRE);
    button(root, "EXIT", PANEL_X, 150 + 3 * (BTN_H + 2), PANEL_W, K_EXIT);

    map_ui_tick();
}

void map_ui_tick(void)
{
    struct map_read r;
    char t[32];
    uint32_t g = map_render_gen();

    if (!u.root || g == u.gen_shown)
        return;
    u.gen_shown = g;
    map_render_read(&r);
    lv_canvas_set_buffer(u.canvas, (void *)(intptr_t)map_render_fb(), MAP_W, MAP_H,
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_invalidate(u.canvas);
    lv_label_set_text(u.status, r.status);
    /* "60 m/px" */
    {
        int n = 0, v = r.zoom_pct;
        char num[12];
        int k = 0;

        if (v <= 0)
            v = 0;
        if (v == 0)
            num[k++] = '0';
        while (v) {
            num[k++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (k > 0 && n < (int)sizeof t - 6)
            t[n++] = num[--k];
        t[n++] = ' ';
        t[n++] = 'm';
        t[n++] = '/';
        t[n++] = 'p';
        t[n++] = 'x';
        t[n] = 0;
        lv_label_set_text(u.zoom, t);
    }
    lv_label_set_text(u.focus, r.focus[0] ? r.focus : (r.have_me ? "" : "No position yet"));
    lv_label_set_text(u.scale, r.scale_px ? r.scale : "");
    lv_label_set_text(u.credit, r.credit);
}

/* a touch inside the map area pans; buttons and the panel are LVGL's */
static int on_touch(const struct input_event *e)
{
    if (e->id == TOUCH_DOWN) {
        if (e->x < MAP_W && e->y < MAP_H) {
            u.dragging = 1;
            u.last_x = e->x;
            u.last_y = e->y;
            return 1;
        }
        u.dragging = 0;
        return 0;
    }
    if (e->id == TOUCH_MOVE && u.dragging) {
        int dx = (int)e->x - u.last_x, dy = (int)e->y - u.last_y;

        u.last_x = e->x;
        u.last_y = e->y;
        if (dx || dy)
            map_render_pan(dx, dy);     /* the map follows the finger */
        return 1;
    }
    if (e->id == TOUCH_UP) {
        int was = u.dragging;

        u.dragging = 0;
        return was;
    }
    return 0;
}

int map_ui_input(const struct input_event *e)
{
    if (!e || !u.root)
        return 0;
    if (e->type == INPUT_KEY && e->value && e->id == KEY_EXIT) {
        if (u.exit)
            u.exit();
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MAIN && e->value) {
        map_render_zoom(e->value > 0 ? +1 : -1);        /* clockwise: in */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && e->value) {
        map_render_focus(e->value);
        return 1;
    }
    if (e->type == INPUT_TOUCH)
        return on_touch(e);
    return 0;
}

void map_ui_closed(void)
{
    u.root = 0;
}
