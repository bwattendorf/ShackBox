/* The full-screen APRS map and the station card: see aprs_full.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_full.h"
#include "aprs_map_card.h"
#include "aprs_scr.h"
#include "aprs_view.h"
#include "heap_room.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "stn_look.h"
#include "stn_ui.h"
#include "theme.h"
#include "../apps/map/map_draw.h"       /* map_fmt_distance, map_fmt_scale */

#define SCR_W   LV_HOR_RES
#define SCR_H   (LV_VER_RES - UI_PAGE_TOP)   /* under the status bar: its TX light stays in sight */
#define MPP0    100u                    /* metres a pixel at the start: 48 km across */
#define CARD_MPP 50u                    /* the card's small map: 10 km */
#define SLOP    9                       /* a finger that moved less is a touch */
#define SETTLE  56                      /* dragged this far: the labels and streets for there */
#define STRAY   24                      /* our own place this far off the middle: followed */
#define OLD_S   7200                    /* off the map, as off the radar */
#define DIM_S   1800                    /* fainter from here */
#define KEY_X   (SCR_W - 50)
#define KEY_W   46
#define BIG_H   40
#define RET_X   (SCR_W - 70)            /* the return key, where the other pages have it */
#define RET_Y   UI_PAGE_RETURN_Y
#define CW_X    6                       /* the card's small map */
#define CW_Y    40
#define CW_W    200
#define CW_H    (SCR_H - CW_Y - 8)
#define TX      (CW_X + CW_W + 12)      /* the card's text */
#define ME      (-1)                    /* a mark's row: our own place */
#define MARKS   (1 + APRS_ROWS + APRS_MAP_TOWNS)

static struct aprs_full_page pg;
static uint32_t big_mpp = MPP0;         /* kept from one opening to the next */

static struct {
    lv_obj_t *full;                     /* over the page; 0 none */
    lv_obj_t *win, *canvas, *over;      /* the map's window, its streets, the stations over them */
    lv_obj_t *locate, *credit, *scale_l, *bar, *none, *count;
    lv_obj_t *path_l, *head;            /* the card's */
    int card, from_map;                 /* the card shows; its return key leads to the map */
    char call[APRS_CALL];               /* the card's station; on the map the one last looked at */
    struct asv v;                       /* the view the marks are placed for */
    int have;                           /* it is a place */
    int follow;                         /* our own place kept in the middle */
    int32_t map_lat, map_lon;           /* the map's middle while the card shows */
    int map_follow, map_have;
    int dx, dy;                         /* dragged since then */
    int down, moved;
    lv_point_t at;                      /* the finger when @dx, @dy were 0 */
    uint16_t *px;                       /* the picture the canvas shows, 0 none */
    struct aprs_map_pic pic;
    int have_pic;
    int own;                            /* our own place is known: */
    int32_t own_lat, own_lon;
    struct asv_mark mark[MARKS];
    int8_t row[MARKS];                  /* the mark's station in the page's copy, ME, or a town's number */
    int n;
} f;

static uint16_t map_dummy[1];           /* the canvas's while the heap's is not there */

static const struct aprs_row *row_of(const char *call)
{
    for (int i = 0; call[0] && i < pg.snap->n_rows; i++)
        if (!strcmp(pg.snap->row[i].call, call))
            return &pg.snap->row[i];
    return 0;
}

static uint32_t colour(const struct aprs_row *r)
{
    switch (asv_icon_class(asv_icon(r->sym[0], r->sym[1]))) {
    case ASV_C_MOVES: return 0x7CF0A0;
    case ASV_C_FIXED: return 0x5CD6F4;
    case ASV_C_WX:    return 0x8CB8FF;
    case ASV_C_NET:   return 0xC4A4FF;
    case ASV_C_HELP:  return 0xFF6A5E;
    default:          return 0xFFC458;
    }
}

/* ------------------------------------------------------------- the marks */

static void hide(lv_obj_t *o, int off)
{
    if (!o)
        return;
    if (off)
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static int wide(const char *t)
{
    return (int)lv_text_get_width(t, strlen(t), &ui_font_semi_12, 0) + 8;
}

/* the canvas where its drawing lies in the view; none of this scale: away */
static void put_canvas(void)
{
    int x, y, show = f.px && f.have && f.have_pic && f.pic.r.has_map && f.pic.mpp == f.v.mpp &&
                     !asv_xy(&f.v, f.pic.lat, f.pic.lon, &x, &y);

    if (show)
        lv_obj_set_pos(f.canvas, x - SCR_W / 2 + f.dx, y - SCR_H / 2 + f.dy);
    hide(f.canvas, !show);
}

static void add(int row, int lat, int lon, int lw)
{
    int x, y;

    if (f.n >= MARKS || asv_xy(&f.v, lat, lon, &x, &y) || x < -8 || y < -8 || x > f.v.w + 8 || y > f.v.h + 8)
        return;
    f.mark[f.n] = (struct asv_mark){ .x = (int16_t)x, .y = (int16_t)y, .lw = (int16_t)lw };
    f.row[f.n++] = (int8_t)row;
}

/* the marks for the view: the station looked at first, then our own place,
 * the others as they were heard, the towns last */
static void place(void)
{
    const struct asv_box keys[] = {
        { (int16_t)(KEY_X - 2), 0, 60, 3 * (BIG_H + 6) + 8 }, { (int16_t)(RET_X - 2), (int16_t)(RET_Y - 2), 80, 60 },
        { 0, (int16_t)(SCR_H - 34), 250, 40 }, { 0, 0, 90, 24 },
    };
    const struct aprs_row *sel = row_of(f.call);

    f.n = 0;
    if (f.have) {
        if (sel && sel->has_pos)
            add((int)(sel - pg.snap->row), sel->lat_e6, sel->lon_e6, wide(sel->call));
        if (f.own)
            add(ME, f.own_lat, f.own_lon, 0);
        for (int i = 0; i < pg.snap->n_rows; i++) {
            const struct aprs_row *r = &pg.snap->row[i];

            if (r != sel && r->has_pos && r->age_s < OLD_S)
                add(i, r->lat_e6, r->lon_e6, wide(r->call));
        }
        if (f.have_pic && f.pic.mpp == f.v.mpp)
            for (int i = 0; i < f.pic.r.n_towns && f.n < MARKS; i++) {
                const struct aprs_map_town *t = &f.pic.r.town[i];
                int x, y;

                if (asv_xy(&f.v, f.pic.lat, f.pic.lon, &x, &y))
                    break;
                f.mark[f.n] = (struct asv_mark){ .x = (int16_t)(x - SCR_W / 2 + t->x), .y = (int16_t)(y - SCR_H / 2 + t->y),
                                                 .lw = (int16_t)wide(t->name), .town = 1 };
                f.row[f.n++] = (int8_t)i;
            }
        asv_place(f.mark, f.n, f.v.w, f.v.h, keys, f.card ? 0 : 4);
    }
    put_canvas();
    lv_obj_invalidate(f.over);
}

static void draw_text(lv_layer_t *layer, int x, int y, int w, const char *t, uint32_t rgb, lv_opa_t opa)
{
    lv_draw_label_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + ASV_LAB_H };

    lv_draw_label_dsc_init(&d);
    d.font = &ui_font_semi_12;
    d.color = lv_color_hex(rgb);
    d.opa = opa;
    d.text = t;
    d.text_local = 1;
    lv_draw_label(layer, &d, &a);
}

static void draw_box(lv_layer_t *layer, int x, int y, int w, int h, int r, uint32_t rgb, lv_opa_t opa, uint32_t edge)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };

    lv_draw_rect_dsc_init(&d);
    d.radius = r;
    d.bg_color = lv_color_hex(rgb);
    d.bg_opa = opa;
    if (edge) {
        d.border_width = 1;
        d.border_color = lv_color_hex(edge);
        d.border_opa = opa;
    }
    lv_draw_rect(layer, &d, &a);
}

static void draw_mark(lv_layer_t *layer, const struct asv_mark *m, int row, int ox, int oy)
{
    static lv_image_dsc_t dsc[ASI_N];   /* LVGL draws later: each symbol's stays */
    const struct aprs_row *r = &pg.snap->row[row];
    int x = ox + m->x, y = oy + m->y, picked = f.call[0] && !strcmp(r->call, f.call);
    uint32_t c = colour(r);
    lv_opa_t opa = r->age_s >= DIM_S && !picked ? LV_OPA_60 : LV_OPA_COVER;

    if (m->look == ASV_DOT) {
        draw_box(layer, x - 4, y - 4, 8, 8, LV_RADIUS_CIRCLE, c, opa, 0x05080C);
    } else {
        enum asv_icon i = asv_icon(r->sym[0], r->sym[1]);
        lv_draw_image_dsc_t d;
        lv_area_t a = { x - ASV_SYM / 2, y - ASV_SYM / 2, x + ASV_SYM / 2 - 1, y + ASV_SYM / 2 - 1 };

        draw_box(layer, x - 11, y - 11, 22, 22, 6, 0x0A0F16, opa == LV_OPA_COVER ? LV_OPA_80 : LV_OPA_50,
                 picked ? 0xFFFFFF : c);
        dsc[i].header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc[i].header.cf = LV_COLOR_FORMAT_A8;
        dsc[i].header.w = dsc[i].header.h = dsc[i].header.stride = ASV_SYM;
        dsc[i].data_size = ASV_SYM * ASV_SYM;
        dsc[i].data = asv_icon_px[i];
        lv_draw_image_dsc_init(&d);
        d.src = &dsc[i];
        d.recolor = lv_color_hex(c);
        d.recolor_opa = LV_OPA_COVER;
        d.opa = opa;
        lv_draw_image(layer, &d, &a);
    }
    if (m->label) {
        draw_box(layer, ox + m->lab.x, oy + m->lab.y, m->lab.w, m->lab.h, 4, 0x0A0F16,
                 opa == LV_OPA_COVER ? LV_OPA_80 : LV_OPA_50, picked ? 0xFFFFFF : 0);
        draw_text(layer, ox + m->lab.x + 4, oy + m->lab.y + 1, m->lab.w, r->call, picked ? 0xFFFFFF : 0xECF0F5, opa);
    }
}

static void on_over_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    int ox, oy;

    lv_obj_get_coords(f.over, &a);
    ox = a.x1 + f.dx;
    oy = a.y1 + f.dy;
    for (int i = f.n - 1; i >= 0; i--) {            /* the most important on top */
        const struct asv_mark *m = &f.mark[i];

        if (m->look == ASV_HIDE)
            continue;
        if (m->town) {
            if (f.row[i] < f.pic.r.n_towns)
                draw_text(layer, ox + m->lab.x + 4, oy + m->lab.y + 1, m->lab.w, f.pic.r.town[f.row[i]].name,
                          0xA8B4C4, LV_OPA_COVER);
        } else if (f.row[i] == ME) {                /* us: a white ring and dot */
            draw_box(layer, ox + m->x - 9, oy + m->y - 9, 19, 19, LV_RADIUS_CIRCLE, 0x208040, LV_OPA_50, 0xFFFFFF);
            draw_box(layer, ox + m->x - 3, oy + m->y - 3, 7, 7, LV_RADIUS_CIRCLE, 0xFFFFFF, LV_OPA_COVER, 0);
        } else if (f.row[i] < pg.snap->n_rows) {
            draw_mark(layer, m, f.row[i], ox, oy);
        }
    }
}

/* ------------------------------------------------------------- the view */

static void show_scale(void)
{
    char t[16];
    int px;
    uint32_t m;

    if (!f.bar)
        return;
    m = asv_bar(f.v.mpp ? f.v.mpp : big_mpp, 90, &px);
    map_fmt_scale(m, t, sizeof t);
    lv_label_set_text(f.scale_l, t);
    lv_obj_set_width(f.bar, px < 2 ? 2 : px);
}

/* where the view is now: the marks placed, the streets asked for */
static void look(int32_t lat, int32_t lon, uint32_t mpp)
{
    if (asv_set(&f.v, lat, lon, mpp, f.card ? CW_W : SCR_W, f.card ? CW_H : SCR_H))
        return;
    f.have = 1;
    f.dx = f.dy = 0;
    aprs_map_card_view(lat, lon, mpp);
    show_scale();
    place();
}

/* the drag so far into the view; the finger goes on from here */
static void settle(void)
{
    struct asv v = f.v;

    if (!f.have || (!f.dx && !f.dy))
        return;
    asv_drag(&v, f.dx, f.dy);
    f.at.x += f.dx;
    f.at.y += f.dy;
    look(v.lat, v.lon, v.mpp);
}

static void own_place(void)
{
    f.own = stn_own_place(&f.own_lat, &f.own_lon);
}

static void show_follow(void)
{
    if (f.locate)
        ui_tile_style(f.locate, f.follow ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

/* the map's first middle: our own place, else the station heard last */
static void find_middle(void)
{
    own_place();
    if (f.own) {
        f.follow = 1;
        look(f.own_lat, f.own_lon, big_mpp);
        return;
    }
    for (int i = 0; i < pg.snap->n_rows; i++)
        if (pg.snap->row[i].has_pos) {
            look(pg.snap->row[i].lat_e6, pg.snap->row[i].lon_e6, big_mpp);
            return;
        }
}

static void zoom(int steps)
{
    uint32_t mpp;

    if (!f.have)
        return;
    settle();
    mpp = aprs_scale_step(f.v.mpp, steps);
    if (mpp == f.v.mpp)
        return;
    if (!f.card)
        big_mpp = mpp;
    look(f.v.lat, f.v.lon, mpp);
}

static void streets_off(void)
{
    if (f.canvas) {
        lv_canvas_set_buffer(f.canvas, map_dummy, 1, 1, LV_COLOR_FORMAT_RGB565);
        hide(f.canvas, 1);
    }
    f.px = 0;
    f.have_pic = 0;
}

static void clear(void)
{
    if (f.full) {
        streets_off();                  /* off the heap's picture before anything can draw it */
        lv_obj_delete(f.full);
    }
    f.full = f.win = f.canvas = f.over = f.locate = f.credit = f.scale_l = f.bar = f.none = f.count = 0;
    f.path_l = f.head = 0;
    f.n = f.have = f.down = f.dx = f.dy = 0;
}

/* back to the page */
static void leave(void)
{
    int map = !f.card;

    clear();
    aprs_map_card_close();
    f.call[0] = 0;
    if (pg.left)
        pg.left(map);
}

/* ------------------------------------------------------------- the finger */

static void on_over(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;

    if (!lv_indev_active())
        return;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) {
        f.down = 1;
        f.moved = 0;
        f.at = p;
    } else if (c == LV_EVENT_PRESSING && f.down && !f.card && f.have) {
        int dx = p.x - f.at.x, dy = p.y - f.at.y;

        if (!f.moved && dx < SLOP && dx > -SLOP && dy < SLOP && dy > -SLOP)
            return;
        if (!f.moved) {
            f.moved = 1;
            f.follow = 0;
            show_follow();
        }
        if (dx == f.dx && dy == f.dy)
            return;
        f.dx = dx;
        f.dy = dy;
        if (dx >= SETTLE || dx <= -SETTLE || dy >= SETTLE || dy <= -SETTLE) {
            settle();
        } else {
            put_canvas();
            lv_obj_invalidate(f.over);
        }
    } else if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && f.down) {
        lv_area_t a;
        int i;

        f.down = 0;
        if (f.moved || c == LV_EVENT_PRESS_LOST) {
            settle();
            return;
        }
        if (f.card) {                   /* the small map: the big one, there */
            const struct aprs_row *r = row_of(f.call);

            if (r && r->has_pos) {
                f.map_have = 1;
                f.map_follow = 0;
                f.map_lat = r->lat_e6;
                f.map_lon = r->lon_e6;
                aprs_full_map();
            }
            return;
        }
        lv_obj_get_coords(f.over, &a);
        i = asv_hit(f.mark, f.n, p.x - a.x1, p.y - a.y1);
        if (i >= 0 && f.row[i] != ME && f.row[i] < pg.snap->n_rows)
            aprs_full_card(pg.snap->row[f.row[i]].call);
    }
}

/* ------------------------------------------------------------- the screens */

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(f.full, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

static void stroke(lv_obj_t *k, int x, int y, int w, int h)
{
    lv_obj_t *b = ui_box(k, x, y, w, h);

    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, ui_c(UI_FG), 0);
}

static void on_in(lv_event_t *e)
{
    (void)e;
    zoom(-1);
}

static void on_out(lv_event_t *e)
{
    (void)e;
    zoom(1);
}

static void on_locate(lv_event_t *e)
{
    (void)e;
    own_place();
    if (!f.own) {
        menu_ui_note(tr(STR_STN_NO_OWN));
        return;
    }
    f.follow = 1;
    show_follow();
    look(f.own_lat, f.own_lon, f.have ? f.v.mpp : big_mpp);
}

int aprs_full_back(void)
{
    if (!f.full)
        return 0;
    if (f.card && f.from_map)
        aprs_full_map();
    else
        leave();
    return 1;
}

static void on_back(lv_event_t *e)
{
    (void)e;
    aprs_full_back();
}

static void on_station(lv_event_t *e)
{
    (void)e;
    if (pg.station)
        pg.station(f.call);
}

/* the layer over the page, the map's window at @x, @y in it */
static void build(int x, int y, int w, int h)
{
    clear();
    f.full = ui_box(pg.root, 0, 0, SCR_W, SCR_H);
    lv_obj_set_style_bg_opa(f.full, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.full, ui_c(UI_BG0), 0);
    lv_obj_add_flag(f.full, LV_OBJ_FLAG_CLICKABLE);     /* nothing under it is touched */
    f.win = ui_box(f.full, x, y, w, h);
    lv_obj_set_style_bg_opa(f.win, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.win, ui_c(0x0E121A), 0);        /* the streets' own background */
    f.canvas = lv_canvas_create(f.win);
    lv_obj_remove_style_all(f.canvas);
    lv_obj_remove_flag(f.canvas, LV_OBJ_FLAG_SCROLLABLE);
    hide(f.canvas, 1);
    f.over = ui_box(f.win, 0, 0, w, h);
    lv_obj_add_flag(f.over, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(f.over, on_over_draw, LV_EVENT_DRAW_MAIN, 0);
    lv_obj_add_event_cb(f.over, on_over, LV_EVENT_ALL, 0);
    f.none = ui_text(f.win, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_style_text_align(f.none, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(f.none, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(f.none, w > 260 ? 260 : w - 16);
    lv_obj_center(f.none);
    aprs_map_card_open((uint16_t)SCR_W, (uint16_t)SCR_H);
}

/* a label over the map in a dark box, readable on any street */
static lv_obj_t *plate(int x, int y)
{
    lv_obj_t *l = ui_text(f.full, &ui_font_semi_12, 0xD8E0EA, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_bg_opa(l, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(l, lv_color_hex(0x0A0F16), 0);
    lv_obj_set_style_pad_hor(l, 4, 0);
    lv_obj_set_style_radius(l, 4, 0);
    return l;
}

static void words(void);

void aprs_full_map(void)
{
    lv_obj_t *k;

    if (!pg.root)
        return;
    f.card = 0;
    build(0, 0, SCR_W, SCR_H);
    f.count = plate(6, 5);              /* north, and how many */
    k = key(KEY_X, 6, KEY_W, BIG_H, on_in);
    stroke(k, KEY_W / 2 - 9, BIG_H / 2 - 2, 18, 3);
    stroke(k, KEY_W / 2 - 2, BIG_H / 2 - 9, 3, 18);
    k = key(KEY_X, 6 + BIG_H + 6, KEY_W, BIG_H, on_out);
    stroke(k, KEY_W / 2 - 9, BIG_H / 2 - 2, 18, 3);
    f.locate = k = key(KEY_X, 6 + 2 * (BIG_H + 6), KEY_W, BIG_H, on_locate);
    {
        lv_obj_t *c = ui_box(k, KEY_W / 2 - 9, BIG_H / 2 - 9, 18, 18);

        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(c, 2, 0);
        lv_obj_set_style_border_color(c, ui_c(UI_FG), 0);
        stroke(k, KEY_W / 2 - 1, BIG_H / 2 - 13, 2, 8);
        stroke(k, KEY_W / 2 - 1, BIG_H / 2 + 5, 2, 8);
        stroke(k, KEY_W / 2 - 13, BIG_H / 2 - 1, 8, 2);
        stroke(k, KEY_W / 2 + 5, BIG_H / 2 - 1, 8, 2);
    }
    ui_return_icon(key(RET_X, RET_Y, 64, UI_POPUP_RETURN_H, on_back));
    f.scale_l = plate(4, SCR_H - 34);
    f.bar = ui_box(f.full, 8, SCR_H - 19, 60, 3);
    lv_obj_set_style_bg_opa(f.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.bar, lv_color_hex(0xF0F4F8), 0);
    f.credit = plate(4, SCR_H - 16);
    hide(f.credit, 1);
    own_place();
    f.follow = f.map_have && f.map_follow;
    if (f.map_have && !f.follow)
        look(f.map_lat, f.map_lon, big_mpp);
    else
        find_middle();
    f.map_have = 0;
    show_follow();
    show_scale();
    words();
}

/* "41.12345 N" */
static void coord(char *t, int cap, int32_t e6, char pos, char neg)
{
    uint32_t v = (uint32_t)(e6 < 0 ? -(int64_t)e6 : e6);

    format(t, cap, "%lu.%05lu %c", (unsigned long)(v / 1000000), (unsigned long)(v % 1000000 / 10), e6 < 0 ? neg : pos);
}

static void ago(char *t, int cap, uint32_t s)
{
    if (s < 60)
        lv_snprintf(t, cap, "%s", tr(STR_STN_AGO_NOW));
    else if (s < 3600)
        lv_snprintf(t, cap, tr(STR_STN_AGO_MIN), (int)(s / 60));
    else if (s < 86400)
        lv_snprintf(t, cap, tr(STR_STN_AGO_H), (int)(s / 3600));
    else
        lv_snprintf(t, cap, tr(STR_STN_AGO_DAYS), (int)(s / 86400));
}

static lv_obj_t *line(const lv_font_t *font, uint32_t c, int y, int h)
{
    lv_obj_t *l = ui_text(f.full, font, c, "");

    lv_label_set_long_mode(l, h > 20 ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    lv_obj_set_pos(l, TX, y);
    lv_obj_set_size(l, SCR_W - TX - 6, h);
    return l;
}

/* the card's lines, from the station as last heard */
static void card_lines(void)
{
    const struct aprs_row *r = row_of(f.call);
    lv_obj_t *l = f.head;
    char t[96], d[24], a[24], b[24];

    if (!r || !l)
        return;
    ago(t, sizeof t, r->age_s);
    lv_label_set_text(l, t);
    l = lv_obj_get_sibling(l, 1);       /* how far and which way */
    if (r->has_pos && f.own) {
        int deg;
        uint32_t m = asv_path(f.own_lat, f.own_lon, r->lat_e6, r->lon_e6, &deg);

        map_fmt_distance(m, d, sizeof d);
        lv_snprintf(t, sizeof t, "%s   %d\xC2\xB0 %s", d, deg, aprs_compass(deg));
    } else {
        lv_snprintf(t, sizeof t, "%s", r->has_pos ? tr(STR_STN_NO_OWN) : tr(STR_APRS_NO_PLACE));
    }
    lv_label_set_text(l, t);
    l = lv_obj_get_sibling(l, 1);       /* its place */
    t[0] = 0;
    if (r->has_pos) {
        char g[9];

        coord(a, sizeof a, r->lat_e6, 'N', 'S');
        coord(b, sizeof b, r->lon_e6, 'E', 'W');
        stn_grid(r->lat_e6, r->lon_e6, g);
        lv_snprintf(t, sizeof t, "%s  %s\n%s", a, b, g);
    }
    if (r->has_pos && r->alt_m != INT32_MIN)
        lv_snprintf(t + strlen(t), sizeof t - strlen(t), "   %ld m", (long)r->alt_m);
    if (r->kmh > 0)
        lv_snprintf(t + strlen(t), sizeof t - strlen(t), "   %d km/h", r->kmh);
    if (r->kmh > 0 && r->course >= 0)
        lv_snprintf(t + strlen(t), sizeof t - strlen(t), " %s", aprs_compass(r->course));
    lv_label_set_text(l, t);
    l = lv_obj_get_sibling(l, 1);
    lv_label_set_text(l, r->comment);
    lv_label_set_text(f.path_l, r->path[0] ? r->path : tr(STR_APRS_DIRECT));
}

static void card_icon(lv_event_t *e)
{
    const struct aprs_row *r = row_of(f.call);
    struct asv_mark m = { .x = 12, .y = 12, .look = ASV_FULL };
    lv_area_t a;

    if (!r)
        return;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    draw_mark(lv_event_get_layer(e), &m, (int)(r - pg.snap->row), a.x1, a.y1);
}

void aprs_full_card(const char *call)
{
    const struct aprs_row *r;
    char keep[APRS_CALL];
    lv_obj_t *o;

    if (!pg.root)
        return;
    lv_snprintf(keep, sizeof keep, "%s", call);
    r = row_of(keep);
    if (!r)
        return;
    f.from_map = f.full && !f.card;
    if (f.from_map) {                   /* the map as it was, for the way back */
        settle();
        f.map_have = f.have;
        f.map_lat = f.v.lat;
        f.map_lon = f.v.lon;
        f.map_follow = f.follow;
    }
    f.card = 1;
    f.follow = 0;
    build(CW_X, CW_Y, CW_W, CW_H);
    memcpy(f.call, keep, sizeof keep);
    own_place();
    o = ui_box(f.full, 8, 8, 24, 24);
    lv_obj_add_event_cb(o, card_icon, LV_EVENT_DRAW_MAIN, 0);
    o = ui_text(f.full, &ui_font_bold_28, UI_FG, f.call);
    lv_obj_set_pos(o, 40, 2);
    f.head = line(&ui_font_semi_14, UI_AMBER, 12, 18);
    line(&ui_font_bold_18, UI_CYAN, 42, r->has_pos && f.own ? 24 : 40);
    line(&ui_font_semi_14, UI_FG, r->has_pos && f.own ? 66 : 82, 38);
    line(&ui_font_semi_14, UI_FG, r->has_pos && f.own ? 108 : 122, 54);
    f.path_l = line(&ui_font_semi_12, UI_DIM, 170, 32);
    o = key(TX, RET_Y, 116, UI_POPUP_RETURN_H, on_station);
    lv_obj_center(ui_text(o, &ui_font_bold_16, UI_FG, tr(STR_STN_INFO_KEY)));
    ui_return_icon(key(RET_X, RET_Y, 64, UI_POPUP_RETURN_H, on_back));
    f.credit = ui_text(f.full, &ui_font_semi_10, UI_DIM, "");
    lv_obj_align_to(f.credit, f.win, LV_ALIGN_BOTTOM_LEFT, 3, 0);
    hide(f.credit, 1);
    card_lines();
    if (r->has_pos)
        look(r->lat_e6, r->lon_e6, CARD_MPP);
    words();
}

/* what the window says when there is nothing to see, the count, the credit */
static void words(void)
{
    char t[24];
    int n = 0;

    for (int i = 0; i < pg.snap->n_rows; i++)
        n += pg.snap->row[i].has_pos && pg.snap->row[i].age_s < OLD_S;
    if (f.count) {
        lv_snprintf(t, sizeof t, "N \xE2\x96\xB2  %d", n);
        lv_label_set_text(f.count, t);
    }
    lv_label_set_text(f.none, f.have ? "" : f.card ? tr(STR_APRS_NO_PLACE) : tr(STR_APRS_MAP_EMPTY));
    if (f.credit) {                     /* OpenStreetMap's, with its streets (ODbL) */
        const char *c = f.have_pic && f.pic.r.has_map ? (const char *)f.pic.r.credit :
                        f.card || !f.have ? "" :
                        aprs_map_card_no_room() ? HEAP_NO_ROOM :
                        f.have_pic ? tr(STR_APRS_NO_MAP_HERE) : "";

        lv_label_set_text(f.credit, c);
        hide(f.credit, !c[0]);
    }
}

void aprs_full_init(const struct aprs_full_page *p)
{
    memset(&f, 0, sizeof f);
    pg = *p;
}

int aprs_full_on(void)
{
    return f.full != 0;
}

void aprs_full_update(int fresh)
{
    uint16_t w, h, *px;
    int new_pic;

    if (!f.full)
        return;
    px = aprs_map_card_buffer(&w, &h);
    if (px != f.px) {
        if (px) {
            lv_canvas_set_buffer(f.canvas, px, w, h, LV_COLOR_FORMAT_RGB565);
            lv_obj_set_size(f.canvas, w, h);
            f.px = px;
        } else {
            streets_off();
        }
    }
    new_pic = f.px && aprs_map_card_take(&f.pic);
    if (new_pic) {
        f.have_pic = 1;
        lv_obj_invalidate(f.canvas);
    }
    if (fresh) {
        own_place();
        if (f.card)
            card_lines();
    }
    if (f.down && f.moved) {            /* under the finger: the view is the finger's */
        if (fresh || new_pic)
            place();
        return;
    }
    if (fresh && f.card) {              /* a station that moves stays in the middle of its card */
        const struct aprs_row *r = row_of(f.call);

        if (r && r->has_pos && (!f.have || r->lat_e6 != f.v.lat || r->lon_e6 != f.v.lon))
            look(r->lat_e6, r->lon_e6, f.have ? f.v.mpp : CARD_MPP);
    } else if (fresh && !f.have) {
        find_middle();
        show_follow();
    } else if (fresh && f.follow && f.own) {
        int x, y;

        if (asv_xy(&f.v, f.own_lat, f.own_lon, &x, &y) || x - f.v.w / 2 > STRAY || f.v.w / 2 - x > STRAY ||
            y - f.v.h / 2 > STRAY || f.v.h / 2 - y > STRAY)
            look(f.own_lat, f.own_lon, f.v.mpp);
    }
    if (fresh || new_pic) {
        place();
        words();
    }
}

void aprs_full_dial(int steps)
{
    zoom(-steps);                       /* clockwise: in */
}

void aprs_full_close(void)
{
    aprs_map_card_close();              /* its objects went with the page's root: not touched */
    memset(&f, 0, sizeof f);
    pg.root = 0;
}
