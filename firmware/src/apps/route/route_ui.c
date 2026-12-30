/* MENU > DIGITAL > ROUTE: see route_ui.h. Receive only: TUNE sets the
 * receiver (kit_rx_tune), nothing here keys. The tuning and the list's
 * texts are the repeater directory's own (app/rptdir.c), so there is one
 * copy of them. */
#include "dig_ui.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "route_file.h"
#include "route_ui.h"
#include "rptdir.h"
#include "shackbox_rptdir.h"
#include "theme.h"

#define INFO_X  6
#define INFO_W  (DIG_UI_KEYS_X - 12)
#define LINE_H  20
#define LIST_Y  46
#define ROW_H   20
#define KEYS    2

static const uint16_t ranges_km[ROUTE_N_RANGES] = ROUTE_RANGES;
static int range_i = 2;                 /* 25 km: not saved, reset each open */

static struct {
    lv_obj_t *root, *line[2], *list, *key_l[KEYS];
    void (*exit)(void);
    int top, built, asked, have, rows;
    struct route_answer a;
    struct sbx_route_rpt shown[ROUTE_UI_MAX];
} u;

static uint32_t range_m(void)
{
    uint32_t km = ranges_km[range_i >= 0 && range_i < ROUTE_N_RANGES ? range_i : 0];

    return km * 1000u;                  /* 0 = any */
}

static void search(void)
{
    if (!route_file_ask(range_m()))
        u.asked = 1;
}

/* ------------------------------------------------------------ the repeater directory's tuning */

static int can_tune(uint32_t hz)
{
    return kit_rx_can(KIT_RX_MAIN, hz, KIT_MODE_KEEP);
}

/* the sbx_route_rpt as the repeater directory's struct, so its one tuning
 * and texts serve both pages */
static void as_rpt(const struct sbx_route_rpt *in, struct sbx_rpt *out)
{
    memset(out, 0, sizeof *out);
    out->out_khz = in->out_khz;
    out->offset_khz = in->offset_khz;
    out->tone_dhz = in->tone_dhz;
    out->dcs = in->dcs;
    out->mode = in->mode;
    out->lat_e7 = in->lat_e7;
    out->lon_e7 = in->lon_e7;
    out->dist_m = in->dist_m;
    for (int i = 0; i < (int)sizeof out->call && in->call[i]; i++)
        out->call[i] = in->call[i];
    for (int i = 0; i < (int)sizeof out->name && in->name[i]; i++)
        out->name[i] = in->name[i];
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), mode;
    struct sbx_rpt r;
    uint32_t hz;
    char t[96];

    if (i < 0 || i >= u.rows)
        return;
    as_rpt(&u.shown[i], &r);
    if (rptdir_tune(&r, can_tune, &hz, &mode)) {    /* the receiver only: TUNE never keys */
        kit_note(tr(STR_ROUTE_CANNOT_TUNE));
        return;
    }
    if (kit_rx_tune(KIT_RX_MAIN, hz, mode)) {
        kit_note(tr(STR_ROUTE_CANNOT_TUNE));
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_ROUTE_TUNED), r.call[0] ? r.call : r.name, (unsigned)(hz / 1000000),
                (unsigned)(hz / 1000 % 1000), rptdir_mode_name(r.mode));
    kit_note(t);
}

/* ------------------------------------------------------------ keys */

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (!u.built)
        return;
    if (k == 0) {                       /* RANGE */
        range_i = (range_i + 1) % ROUTE_N_RANGES;
        search();
    } else {                            /* RELOAD */
        search();
    }
    route_ui_update();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void key(int i, int y)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, 33);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    u.key_l[i] = ui_text(k, &ui_font_semi_14, UI_FG, "");
    lv_obj_align(u.key_l[i], LV_ALIGN_CENTER, 0, 0);
}

void route_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *r;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    for (int i = 0; i < 2; i++) {
        u.line[i] = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.line[i], INFO_X, top + 2 + i * LINE_H);
        lv_obj_set_width(u.line[i], INFO_W);
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_CLIP);
    }
    u.list = ui_box(root, 2, top + LIST_Y, DIG_UI_KEYS_X - 8, LV_VER_RES - UI_PAGE_TOP - top - LIST_Y - 4);
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(u.list, LV_DIR_VER);
    for (int i = 0; i < KEYS; i++)
        key(i, top + 4 + i * 36);
    r = ui_box(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(r, UI_TILE_NORMAL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(r);
    u.built = 1;
    search();
    route_ui_update();
}

/* ------------------------------------------------------------ drawing */

/* a km figure for a distance in metres (rounded) */
static void km_text(char *t, int size, uint64_t m)
{
    format(t, size, "%u", (unsigned)((m + 500) / 1000));
}

static void rows_draw(void)
{
    char t[128], freq[16], off[16], tone[16], dist[16], along[16];

    lv_obj_clean(u.list);
    u.rows = u.a.n;
    for (int i = 0; i < u.a.n; i++) {
        const struct sbx_route_rpt *g = &u.shown[i];
        lv_obj_t *row = ui_box(u.list, 0, i * ROW_H, DIG_UI_KEYS_X - 14, ROW_H), *l;

        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        rptdir_freq_text(freq, sizeof freq, g->out_khz);
        rptdir_offset_text(off, sizeof off, g->offset_khz);
        rptdir_tone_text(tone, sizeof tone, g->tone_dhz, g->dcs);
        rptdir_dist_text(dist, sizeof dist, g->dist_m);
        km_text(along, sizeof along, g->along_m);
        lv_snprintf(t, sizeof t, "%-8s %-7s %-4s %-6s %6s  %s %s", freq, off, rptdir_mode_name(g->mode),
                    tone[0] ? tone : "-", dist, along, g->call[0] ? g->call : g->name);
        l = ui_text(row, &ui_font_semi_14, UI_FG, t);
        lv_obj_set_width(l, DIG_UI_KEYS_X - 18);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_pos(l, 2, 1);
    }
    if (!u.a.n && u.a.kind == RT_DONE)
        lv_obj_set_pos(ui_text(u.list, &ui_font_semi_14, UI_DIM, tr(STR_ROUTE_NONE)), 2, 2);
}

static const char *why(int kind)
{
    switch (kind) {
    case RT_NOROUTE: return tr(STR_ROUTE_NO_FILE);
    case RT_EMPTY:   return tr(STR_ROUTE_EMPTY);
    case RT_BIG:     return tr(STR_ROUTE_BIG);
    case RT_NOCARD:  return tr(STR_ROUTE_NO_CARD);
    case RT_NOMEM:   return tr(STR_ROUTE_NO_MEM);
    case RT_ERROR:   return tr(STR_ROUTE_ERROR);
    default:         return tr(STR_ROUTE_READING);
    }
}

static void lines_draw(void)
{
    char t[160], rng[24];
    uint32_t km = ranges_km[range_i >= 0 && range_i < ROUTE_N_RANGES ? range_i : 0];

    if (!u.have) {
        lv_label_set_text(u.line[0], tr(STR_ROUTE_READING));
        lv_label_set_text(u.line[1], "");
        return;
    }
    if (u.a.kind != RT_DONE) {
        lv_label_set_text(u.line[0], why(u.a.kind));
        lv_obj_set_style_text_color(u.line[0], ui_c(UI_AMBER), 0);
        lv_label_set_text(u.line[1], "");
        return;
    }
    lv_obj_set_style_text_color(u.line[0], ui_c(UI_FG), 0);
    lv_snprintf(t, sizeof t, tr(STR_ROUTE_SUMMARY), u.a.n, u.a.points,
                u.a.from == ROUTE_FROM_GPX ? tr(STR_ROUTE_GPX) : tr(STR_ROUTE_WPT),
                (unsigned)((u.a.len_m + 500) / 1000));
    lv_label_set_text(u.line[0], t);
    if (km)
        lv_snprintf(rng, sizeof rng, "%u km", (unsigned)km);
    else
        format(rng, sizeof rng, "%s", tr(STR_ROUTE_ANY));
    lv_snprintf(t, sizeof t, tr(STR_ROUTE_WITHIN), rng, u.a.matched, u.a.errors);
    lv_label_set_text(u.line[1], t);
}

static void keys_draw(void)
{
    char t[24];
    uint32_t km = ranges_km[range_i >= 0 && range_i < ROUTE_N_RANGES ? range_i : 0];

    if (km)
        lv_snprintf(t, sizeof t, "%u km", (unsigned)km);
    else
        format(t, sizeof t, "%s", tr(STR_ROUTE_ANY));
    lv_label_set_text(u.key_l[0], t);
    lv_label_set_text(u.key_l[1], tr(STR_ROUTE_RELOAD));
}

void route_ui_update(void)
{
    if (!u.built)
        return;
    if (u.asked && route_file_state() != RT_BUSY) {
        if (!route_file_take(&u.a)) {
            u.asked = 0;
            u.have = 1;
            for (int i = 0; i < u.a.n && i < ROUTE_UI_MAX; i++)
                u.shown[i] = u.a.r[i];
            rows_draw();
            lines_draw();
        } else if (route_file_state() != RT_BUSY) {
            u.asked = 0;                 /* no answer (cancelled, replaced) */
        }
    }
    keys_draw();
}

void route_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    route_file_cancel();
}
