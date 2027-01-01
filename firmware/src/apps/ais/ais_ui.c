/* MENU > DIGITAL > AIS: see ais_ui.h. Receive only. */
#include <string.h>
#include "ais_msg.h"
#include "ais_rx.h"
#include "ais_ui.h"
#include "aprs_view.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "kit_page.h"
#include "popup.h"
#include "kit_radio.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     7
#define LIST_Y   40                     /* under the info line and the column heads */
#define VIEW_Y   22                     /* the radar and the reader: from the heads down */
#define VIEW_H   (LIST_Y + ROWS * ROW_H - VIEW_Y + 2)
#define COLS     5
#define DOTS     16                     /* ships drawn on the radar at most */
#define RINGS    3
#define DOT      6
#define SEL_BG   0x0E6A80
#define PATH     KIT_DISC_25K             /* the digital modes' receive path, 20 kHz wide (docs/AIS.md) */
#define QUIET_MS 1500
#define SCALE0   100u                   /* m a pixel at the start: about 7 km to the radar's top */

static const uint16_t col_x[COLS] = { 4, 76, 168, 316, 378 };
static const uint8_t col_w[COLS] = { 70, 86, 144, 58, 24 };

/* kept while the radio is on (not saved), but chan_b and SAVE: those in
 * the settings file (app/dig_cfg.h, bytes 671..672), read again when the
 * page opens */
static int chan_b;                      /* channel B, not A */
static int radar_on;
static uint32_t scale = SCALE0;

static struct {
    lv_obj_t *root, *info, *head[COLS], *row[ROWS], *cell[ROWS][COLS], *status, *note;
    lv_obj_t *chan_val, *save_val, *view_lbl;
    lv_obj_t *radar, *none, *ring[RINGS], *ring_l[RINGS], *dot[DOTS], *dot_l[DOTS];
    lv_obj_t *reader, *r_head, *r_body;
    void (*exit)(void);
    int built, reading, first, dirty, listening;
    uint32_t picked;                    /* the ship picked (MMSI), 0 none */
    uint32_t seq_shown, now_shown, status_colour;
    int save_shown, chan_shown;
    uint32_t samples_seen, samples_at;
    uint32_t was_hz;
    int was_mode, tuned;
    int best_db;                        /* the strongest signal since the channel was tuned */
} u;

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static uint32_t chan_hz(void)
{
    return chan_b ? AIS_B_HZ : AIS_A_HZ;
}

static int tune(uint32_t hz)
{
    if (!u.listening)
        return -1;
    if (!kit_rx_can(KIT_RX_MAIN, hz, PATH)) {
        kit_note(tr(STR_AIS_CANNOT_TUNE));
        return -1;
    }
    if (!u.tuned) {
        u.was_hz = rx_now().hz;
        u.was_mode = rx_now().mode;
        u.tuned = 1;
    }
    kit_rx_tune(KIT_RX_MAIN, hz, PATH);
    u.best_db = KIT_S_NONE;
    return 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

/* CHAN and SAVE into the settings (saved a few seconds later) */
static void save_cfg(void)
{
    struct dig_cfg d;
    struct ais_rx_status s;

    dig_cfg_load(&d);
    ais_rx_status(&s);
    d.ais.chan_b = chan_b;
    d.ais.save = !!s.save;
    dig_cfg_store(&d);
}

static void on_chan(lv_event_t *e)
{
    (void)e;
    chan_b = !chan_b;
    if (tune(chan_hz()))
        chan_b = !chan_b;
    ais_rx_chan(chan_b ? 'B' : 'A');
    save_cfg();
}

static void show_view(void)
{
    if (radar_on)
        lv_obj_remove_flag(u.radar, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.radar, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(u.view_lbl, radar_on ? tr(STR_AIS_LIST) : tr(STR_AIS_RADAR));
    u.dirty = 1;
}

static void on_view(lv_event_t *e)
{
    (void)e;
    radar_on = !radar_on;
    show_view();
}

static void zoom(int steps)
{
    scale = aprs_scale_step(scale, steps);
    u.dirty = 1;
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

static void on_save(lv_event_t *e)
{
    struct ais_rx_status s;

    (void)e;
    ais_rx_status(&s);
    ais_rx_save(!s.save);
    save_cfg();
}

static void set_reading(int on)
{
    u.reading = on;
    if (on)
        lv_obj_remove_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    u.dirty = 1;
}

static void on_row(lv_event_t *e)
{
    struct ais_ship s;

    if (!ais_rx_get((int)(intptr_t)lv_event_get_user_data(e) + u.first, &s)) {
        u.picked = s.mmsi;
        set_reading(1);
    }
}

static void on_head(lv_event_t *e)
{
    (void)e;
    set_reading(0);
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl, lv_obj_t **val)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 0 : 7);
        if (lbl)
            *lbl = l;
    }
    if (val) {
        *val = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static lv_obj_t *panel(int top)
{
    lv_obj_t *p = ui_box(u.root, LIST_X, top + VIEW_Y, LIST_W, VIEW_H);

    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

static void build_views(int top)
{
    lv_obj_t *c, *b;

    u.radar = panel(top);
    lv_obj_set_style_bg_color(u.radar, ui_c(0x05080C), 0);
    lv_obj_set_style_border_color(u.radar, ui_c(UI_EDGE_DIM), 0);
    for (int i = 0; i < RINGS; i++) {
        u.ring[i] = c = ui_box(u.radar, 0, 0, 2, 2);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_color(c, ui_c(UI_EDGE), 0);
        u.ring_l[i] = ui_text(u.radar, &ui_font_semi_12, UI_DIM, "");
    }
    c = ui_box(u.radar, LIST_W / 2 - 5, VIEW_H / 2, 11, 1);       /* us: a cross */
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, ui_c(UI_GREEN), 0);
    c = ui_box(u.radar, LIST_W / 2, VIEW_H / 2 - 5, 1, 11);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, ui_c(UI_GREEN), 0);
    c = ui_text(u.radar, &ui_font_semi_12, UI_DIM, "N");
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 1);
    for (int i = 0; i < DOTS; i++) {
        u.dot[i] = c = ui_box(u.radar, 0, 0, DOT, DOT);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        u.dot_l[i] = ui_text(u.radar, &ui_font_semi_12, UI_FG, "");
    }
    u.none = ui_text(u.radar, &ui_font_semi_14, UI_DIM, tr(STR_AIS_NO_FIX));
    lv_obj_center(u.none);

    u.reader = panel(top);
    lv_obj_set_style_bg_color(u.reader, ui_c(UI_PANEL), 0);
    lv_obj_set_style_border_color(u.reader, ui_c(UI_EDGE), 0);
    b = ui_box(u.reader, 2, 1, LIST_W - 6, 20);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_head, LV_EVENT_CLICKED, 0);
    u.r_head = clipped(b, 4, 1, LIST_W - 14, &ui_font_semi_14, UI_CYAN);
    u.r_body = ui_text(u.reader, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(u.r_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.r_body, LIST_W - 14);
    lv_obj_set_pos(u.r_body, 6, 24);
}

void ais_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t heads[COLS] = { STR_AIS_H_MMSI, STR_AIS_H_NAME, STR_AIS_H_POS, STR_AIS_H_COURSE,
                                          STR_AIS_H_AGE };
    struct dig_cfg d;

    dig_cfg_load(&d);                   /* CHAN and SAVE as last saved */
    chan_b = d.ais.chan_b;
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int c = 0; c < COLS; c++) {
        u.head[c] = clipped(root, LIST_X + col_x[c], top + 22, col_w[c], &ui_font_semi_12, UI_DIM);
        lv_label_set_text(u.head[c], tr_id(heads[c]));
    }
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        for (int c = 0; c < COLS; c++)
            u.cell[i][c] = clipped(b, col_x[c], 2, col_w[c], &ui_font_semi_12, UI_FG);
        /* a long name ends in "...", clear of the position; the dots need
         * the height of one line */
        lv_obj_set_height(u.cell[i][1], lv_font_get_line_height(&ui_font_semi_12));
        lv_label_set_long_mode(u.cell[i][1], LV_LABEL_LONG_DOT);
    }
    u.status = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_AMBER, tr(STR_AIS_NOTE));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    key(top + 4, 36, on_chan, tr(STR_AIS_CHAN), 0, &u.chan_val);
    key(top + 42, 30, on_view, tr(STR_AIS_RADAR), &u.view_lbl, 0);
    key(top + 74, 30, on_in, tr(STR_AIS_IN), 0, 0);
    key(top + 106, 30, on_out, tr(STR_AIS_OUT), 0, 0);
    key(top + 138, 36, on_save, tr(STR_AIS_SAVE), 0, &u.save_val);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0, 0));
    build_views(top);
    show_view();
    u.save_shown = u.chan_shown = -1;
    u.seq_shown = 0xFFFFFFFFu;
    u.samples_at = lv_tick_get();
    u.built = 1;
    ais_rx_chan(chan_b ? 'B' : 'A');
    /* the listener first: keying refused before the radio is tuned */
    u.listening = !ais_rx_want(1);
    if (u.listening)
        tune(chan_hz());
    if (d.ais.save >= 0)
        ais_rx_save(d.ais.save);        /* else as the receiver has it */
    ais_ui_update();
}

/* the picked ship's place in the list, -1 none */
static int picked_at(int n)
{
    struct ais_ship s;

    for (int k = 0; k < n; k++)
        if (!ais_rx_get(k, &s) && s.mmsi == u.picked)
            return k;
    return -1;
}

static void draw_list(int n, uint32_t now)
{
    struct ais_ship s;
    struct ais_cols c;
    int at = picked_at(n);

    if (at >= 0 && at < u.first)
        u.first = at;
    if (at >= u.first + ROWS)
        u.first = at - ROWS + 1;
    if (u.first > (n > ROWS ? n - ROWS : 0))
        u.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i, none = ais_rx_get(k, &s);
        const char *t[COLS];

        if (none) {
            for (int j = 0; j < COLS; j++)
                lv_label_set_text(u.cell[i][j], "");
            if (i == 0 && !n)
                lv_label_set_text(u.cell[i][1], tr(STR_AIS_NONE_YET));
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        ais_cols(&c, &s, now);
        t[0] = c.mmsi;
        t[1] = c.name;
        t[2] = c.pos;
        t[3] = c.course;
        t[4] = c.age;
        for (int j = 0; j < COLS; j++) {
            lv_label_set_text(u.cell[i][j], t[j]);
            lv_obj_set_style_text_color(u.cell[i][j], ui_c(now - s.heard > 600 ? UI_DIM : UI_FG), 0);
        }
        lv_obj_set_style_bg_opa(u.row[i], k == at ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void distance_text(char *t, int cap, uint32_t m)
{
    if (m < 1000)
        lv_snprintf(t, cap, "%lu m", (unsigned long)m);
    else
        lv_snprintf(t, cap, "%lu km", (unsigned long)(m / 1000));
}

static void draw_radar(int n, uint32_t now)
{
    struct ais_ship s;
    int cx = LIST_W / 2, cy = VIEW_H / 2, d = 0, k;
    uint32_t step = 1, r;
    char t[24];

    if (gps.fix)
        lv_obj_add_flag(u.none, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(u.none, LV_OBJ_FLAG_HIDDEN);
    /* rings 1-2-5 apart, at least 24 pixels */
    while (step / scale < 24 && step < 1000000) {
        uint32_t lead = step;

        while (lead >= 10)
            lead /= 10;
        step = lead == 2 ? step / 2 * 5 : step * 2;     /* 1, 2, 5, 10, 20, 50 ... */
    }
    for (int i = 0; i < RINGS; i++) {
        r = step * (uint32_t)(i + 1) / scale;
        if (r > (uint32_t)cy - 2) {
            lv_obj_add_flag(u.ring[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(u.ring_l[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_set_pos(u.ring[i], cx - (int)r, cy - (int)r);
        lv_obj_set_size(u.ring[i], 2 * (int)r + 1, 2 * (int)r + 1);
        lv_obj_remove_flag(u.ring[i], LV_OBJ_FLAG_HIDDEN);
        distance_text(t, sizeof t, step * (uint32_t)(i + 1));
        lv_label_set_text(u.ring_l[i], t);
        lv_obj_set_pos(u.ring_l[i], cx + 3, cy - (int)r + 1);
        lv_obj_remove_flag(u.ring_l[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (k = 0; k < n && d < DOTS && gps.fix; k++) {
        int32_t e, no;
        int x, y, picked;

        if (ais_rx_get(k, &s) || !s.has_pos || ais_offset(gps.lat_e6, gps.lon_e6, s.lat, s.lon, &e, &no))
            continue;
        x = cx + e / (int32_t)scale;
        y = cy - no / (int32_t)scale;
        if (x < 2 || x > LIST_W - 3 || y < 2 || y > VIEW_H - 3)
            continue;
        picked = s.mmsi == u.picked;
        lv_obj_set_pos(u.dot[d], x - DOT / 2, y - DOT / 2);
        lv_obj_set_style_bg_color(u.dot[d], ui_c(picked ? UI_AMBER : UI_CYAN), 0);
        lv_obj_set_style_opa(u.dot[d], now - s.heard > 600 ? LV_OPA_50 : LV_OPA_COVER, 0);
        lv_obj_remove_flag(u.dot[d], LV_OBJ_FLAG_HIDDEN);
        if (s.name[0])
            lv_label_set_text(u.dot_l[d], s.name);
        else
            lv_label_set_text_fmt(u.dot_l[d], "%09lu", (unsigned long)s.mmsi);
        lv_obj_set_style_text_color(u.dot_l[d], ui_c(picked ? UI_AMBER : UI_FG), 0);
        lv_obj_set_pos(u.dot_l[d], x + DOT, y - 8);
        lv_obj_remove_flag(u.dot_l[d], LV_OBJ_FLAG_HIDDEN);
        d++;
    }
    for (; d < DOTS; d++) {
        lv_obj_add_flag(u.dot[d], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(u.dot_l[d], LV_OBJ_FLAG_HIDDEN);
    }
}

/* the navigational status's words: STR_AIS_STATUSES is "0|1|...|8" */
static void status_text(char *t, int cap, int st)
{
    const char *p = tr(STR_AIS_STATUSES);
    int n = 0;

    for (int i = 0; i < st && *p; p++)
        if (*p == '|')
            i++;
    if (st > 8 || !*p) {
        lv_snprintf(t, cap, "%d", st);
        return;
    }
    while (p[n] && p[n] != '|' && n < cap - 1) {
        t[n] = p[n];
        n++;
    }
    t[n] = 0;
}

static void draw_reader(int n, uint32_t now)
{
    struct ais_ship s;
    struct ais_cols c;
    char st[48], far[64], age[8], hdg[8];
    static char body[400];
    int32_t e, no;
    int at = picked_at(n);

    if (ais_rx_get(at < 0 ? 0 : at, &s)) {
        lv_label_set_text(u.r_head, tr(STR_AIS_NONE_YET));
        lv_label_set_text(u.r_body, "");
        return;
    }
    u.picked = s.mmsi;
    ais_cols(&c, &s, now);
    lv_label_set_text_fmt(u.r_head, "%s  %s  MMSI %s", s.name[0] ? s.name : "-", s.call, c.mmsi);
    if (s.status == 15 || s.cls == 'B')
        st[0] = 0;
    else
        status_text(st, sizeof st, s.status);
    if (!s.has_pos)
        lv_snprintf(far, sizeof far, "%s", "");
    else if (!gps.fix || ais_offset(gps.lat_e6, gps.lon_e6, s.lat, s.lon, &e, &no))
        lv_snprintf(far, sizeof far, "%s", tr(STR_AIS_NO_FIX));
    else {
        uint32_t m = ais_dist(e, no);

        lv_snprintf(far, sizeof far, tr(STR_AIS_FAR), (unsigned long)(m / 1000), (unsigned long)(m % 1000 / 100),
                    ais_bearing(e, no));
    }
    ais_age_text(age, sizeof age, now - s.heard);
    if (s.heading < 360)
        lv_snprintf(hdg, sizeof hdg, "%03u", (unsigned)s.heading);
    else
        lv_snprintf(hdg, sizeof hdg, "---");
    lv_snprintf(body, sizeof body, tr(STR_AIS_READ_BODY), s.cls, (unsigned)s.ship_type, st, c.pos, far, c.course,
                hdg, age, (unsigned long)s.msgs);
    lv_label_set_text(u.r_body, body);
}

static void set_text(lv_obj_t *l, const char *t)
{
    const char *o = lv_label_get_text(l);

    if (strcmp(o, t))
        lv_label_set_text(l, t);
}

static void draw_status(const struct ais_rx_status *s)
{
    uint32_t colour, now = lv_tick_get();
    char t[120];
    int cpu10 = (int)(s->us_per_s / 100), quiet;

    if (s->samples != u.samples_seen) {
        u.samples_seen = s->samples;
        u.samples_at = now;
    }
    quiet = now - u.samples_at > QUIET_MS;
    if (rx_now().mode == PATH && rx_now().s_db > u.best_db)
        u.best_db = rx_now().s_db;
    if (s->no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (rx_now().mode != PATH)
        lv_snprintf(t, sizeof t, "%s", tr(STR_AIS_NOT_PATH));
    else if (!s->run)
        lv_snprintf(t, sizeof t, "%s", tr(STR_AIS_STARTING));
    else if (s->bad)
        lv_snprintf(t, sizeof t, "%s", tr(STR_AIS_REFUSED));
    else if (quiet)
        lv_snprintf(t, sizeof t, "%s", tr(STR_AIS_NO_SAMPLES));
    else {
        int n = lv_snprintf(t, sizeof t, tr(STR_AIS_COUNTS), (unsigned long)s->counts.frames,
                            (unsigned long)s->counts.short_frames, (unsigned long)s->card_lost, cpu10 / 10, cpu10 % 10);

        if (u.best_db != KIT_S_NONE && n > 0 && n < (int)sizeof t)      /* a signal there at all? */
            lv_snprintf(t + n, sizeof t - (unsigned)n, "  max S9%+d dB", u.best_db);
    }
    set_text(u.status, t);
    colour = s->run && !s->bad && !s->no_mem && !quiet && rx_now().mode == PATH ? UI_FG : UI_AMBER;
    if (colour != u.status_colour) {
        u.status_colour = colour;
        lv_obj_set_style_text_color(u.status, ui_c(colour), 0);
    }
}

void ais_ui_update(void)
{
    struct ais_rx_status s;
    uint32_t now = ais_rx_now(), hz = rx_now().hz;
    char t[96];

    if (!u.built)
        return;
    ais_rx_status(&s);
    if (chan_b != u.chan_shown) {
        u.chan_shown = chan_b;
        lv_label_set_text(u.chan_val, chan_b ? "B 162.025" : "A 161.975");
    }
    if (s.save != u.save_shown) {
        u.save_shown = s.save;
        lv_label_set_text(u.save_val, s.save ? tr(STR_AIS_ON) : tr(STR_AIS_OFF));
        lv_obj_set_style_text_color(u.save_val, ui_c(s.save ? UI_CYAN : UI_DIM), 0);
    }
    lv_snprintf(t, sizeof t, tr(STR_AIS_INFO), (unsigned long)(hz / 1000000), (unsigned long)(hz % 1000000 / 1000),
                s.n, (unsigned long)s.heard, (unsigned long)s.written, s.error ? tr(STR_AIS_CARD_ERROR) : "");
    set_text(u.info, t);
    draw_status(&s);
    if (u.dirty || s.seq != u.seq_shown || now != u.now_shown) {   /* ages move each second */
        u.dirty = 0;
        u.seq_shown = s.seq;
        u.now_shown = now;
        if (u.reading)
            draw_reader(s.n, now);
        else if (radar_on)
            draw_radar(s.n, now);
        else
            draw_list(s.n, now);
    }
}

void ais_ui_dial(int steps)
{
    struct ais_ship s;
    int n = 0, at;

    if (!u.built || !steps)
        return;
    if (radar_on && !u.reading) {
        zoom(-steps);                   /* clockwise: in */
        return;
    }
    while (!ais_rx_get(n, &s))
        n++;
    if (!n)
        return;
    at = picked_at(n);
    at = at < 0 ? 0 : at + steps;       /* clockwise: down, to older ones */
    at = at < 0 ? 0 : at >= n ? n - 1 : at;
    if (!ais_rx_get(at, &s))
        u.picked = s.mmsi;
    u.dirty = 1;
}

int ais_ui_back(void)
{
    if (!u.built || !u.reading)
        return 0;
    set_reading(0);
    return 1;
}

void ais_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    if (u.tuned)
        kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode);    /* the radio as the page found it */
    ais_rx_want(0);                     /* the listener let go (keying allowed again), the task ends */
}
