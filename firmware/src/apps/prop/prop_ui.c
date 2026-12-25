/* PROP's page: see prop_ui.h. A band-by-hour HF propagation estimate from
 * the operator's grid to a region (or a typed grid), as a grid of coloured
 * cells. It is an ESTIMATE (crates/propagation, sbx_prop_*), never measured
 * data, and the page says so. Receive and display only: nothing tunes a
 * transmitter or asks gen_tx. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "entry.h"
#include "gps.h"
#include "handover.h"
#include "kit_page.h"
#include "lang.h"
#include "popup.h"
#include "remote.h"
#include "rx_clock.h"
#include "settings.h"
#include "shackbox_prop.h"
#include "str_id.h"
#include "theme.h"

/* the layout, in the page root (the title bar is the top @top rows) */
#define LABEL_X     2
#define CHART_X     34                  /* the cells begin here, band names left of it */
#define COL_W       14                  /* a cell */
#define COL_GAP     1
#define COL_PITCH   (COL_W + COL_GAP)
#define ROW_H       13                  /* a band row */
#define KEY_X       (LV_HOR_RES - 72)
#define KEY_W       68
#define KEY_H       32
#define KEY_GAP     4
#define HOURS       24
#define MAXB        16

/* a destination: a region, by a representative Maidenhead square (our own
 * geography, no outside data). The last one is CUSTOM: a typed grid. */
struct region {
    unsigned name;                      /* a str_id (PROP_R_*) */
    const char *grid;                   /* "" for CUSTOM: u.custom is used */
};
static const struct region regions[] = {
    { STR_PROP_R_NE_US, "FN42" },
    { STR_PROP_R_W_US, "DM13" },
    { STR_PROP_R_EUROPE, "JN48" },
    { STR_PROP_R_UK, "IO91" },
    { STR_PROP_R_JAPAN, "PM95" },
    { STR_PROP_R_AUSTRALIA, "QF56" },
    { STR_PROP_R_S_AMERICA, "GG66" },
    { STR_PROP_R_AFRICA, "KG44" },
    { STR_PROP_R_CARIBBEAN, "FK68" },
    { STR_PROP_R_PACIFIC, "BL11" },
    { STR_PROP_R_S_ASIA, "MK82" },
    { STR_PROP_R_CUSTOM, "" },
};
#define NREG ((int)(sizeof regions / sizeof regions[0]))
#define REG_CUSTOM (NREG - 1)

#define CELL_ABSORBED 0                 /* the same codes as SBX_PROP_* */
#define CELL_OPEN     1
#define CELL_CLOSED   2
#define CELL_NONE     3                 /* not computed yet */
#define CELL_DARK     0x1A2028

static struct {
    lv_obj_t *root, *chart, *hdr, *sum, *note;
    lv_obj_t *band_lbl[MAXB];
    lv_obj_t *from_val, *to_val, *sfi_val, *kp_val, *path_val;
    void (*exit)(void);
    struct rx_clock clk;

    char from[8];                       /* the operator's grid */
    char custom[8];                     /* a typed destination grid */
    int ri;                             /* the region (TO) */
    int sfi;                            /* solar flux, SFU (whole) */
    int kp;                             /* K index, 0..9 (whole) */
    int lp;                             /* long path */
    uint32_t sfi_set_ms, kp_set_ms;     /* 0: a default, not entered */

    int nb;                             /* sbx_prop_band_count() */
    uint8_t cell[MAXB][HOURS];          /* CELL_* per band per UTC hour */
    int cc;                             /* the next hour to compute; HOURS: done */
    int dirty;                          /* inputs changed: recompute and relabel */
    uint32_t base_day;                  /* UTC seconds of this day's 00:00 */
    int now_hour;                       /* -1 none */
    int have_time;

    char age_shown[24];
    int built;
} u;

/* the gui task's millisecond clock (FreeRTOS ticks), as the other page
 * apps use it; a steady "now" for the age and the rx_clock */
static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static const char *dest_grid(void)
{
    return u.ri == REG_CUSTOM ? u.custom : regions[u.ri].grid;
}

static const char *dest_name(void)
{
    return u.ri == REG_CUSTOM && u.custom[0] ? u.custom : tr_id(regions[u.ri].name);
}

static int inputs_ready(void)
{
    const char *d = dest_grid();
    return sbx_prop_grid_valid(u.from) && d[0] && sbx_prop_grid_valid(d);
}

/* an input changed: recompute the band table and relabel the keys */
static void recompute(void)
{
    u.cc = 0;
    u.dirty = 1;
    u.age_shown[0] = 0;
}

/* a 6-character grid out of typed text (letters/digits), empty if none */
static void take_grid(const char *t, char *out)
{
    int n = 0;

    for (; t[n] && n < 6; n++)
        out[n] = t[n];
    out[n] = 0;
}

/* the operator's grid, when it is still empty, from the GPS fix if there
 * is one (gps_grid gives "" without a fix); the operator can still type one */
static void from_gps_if_empty(void)
{
    char g[8] = "";

    if (u.from[0])
        return;
    gps_grid(g);
    if (sbx_prop_grid_valid(g)) {
        take_grid(g, u.from);
        recompute();
    }
}

/* ---- drawing the chart (one event callback, no per-cell objects) ---- */

static void draw_cell(lv_layer_t *l, int x, int y, int w, int h, uint32_t rgb)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };

    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    d.bg_color = ui_c(rgb);
    d.radius = 1;
    lv_draw_rect(l, &d, &a);
}

static void draw_text(lv_layer_t *l, int x, int y, uint32_t rgb, const char *t)
{
    lv_draw_label_dsc_t d;
    lv_area_t a = { x, y, x + 60, y + 14 };

    lv_draw_label_dsc_init(&d);
    d.color = ui_c(rgb);
    d.font = &ui_font_semi_10;
    d.text = t;
    lv_draw_label(l, &d, &a);
}

static uint32_t cell_colour(int v)
{
    switch (v) {
    case CELL_OPEN: return UI_GREEN;
    case CELL_ABSORBED: return UI_AMBER;
    case CELL_CLOSED: return UI_DIM;
    default: return CELL_DARK;
    }
}

static void on_chart_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t box;
    int ox, oy, h;

    lv_obj_get_coords(o, &box);
    ox = box.x1;
    oy = box.y1;
    h = u.nb * ROW_H;

    if (!inputs_ready()) {
        draw_text(l, ox + 6, oy + 20, UI_DIM, tr(STR_PROP_SET_GRIDS));
        return;
    }
    /* the cells: band 0 (160m) at the bottom, so frequency rises upward */
    for (int b = 0; b < u.nb; b++) {
        int row = u.nb - 1 - b;
        for (int c = 0; c < HOURS; c++)
            draw_cell(l, ox + c * COL_PITCH, oy + row * ROW_H + 1, COL_W, ROW_H - 1,
                      cell_colour(u.cell[b][c]));
    }
    /* the hour axis under the grid: 0, 6, 12, 18 */
    for (int c = 0; c <= HOURS; c += 6) {
        char t[4];
        int x = ox + c * COL_PITCH;
        lv_draw_line_dsc_t ld;

        lv_draw_line_dsc_init(&ld);
        ld.color = ui_c(UI_DIM);
        ld.width = 1;
        ld.p1.x = x;
        ld.p1.y = oy;
        ld.p2.x = x;
        ld.p2.y = oy + h;
        lv_draw_line(l, &ld);
        if (c < HOURS) {
            lv_snprintf(t, sizeof t, "%d", c);
            draw_text(l, x + 1, oy + h + 1, UI_DIM, t);
        }
    }
    draw_text(l, ox + HOURS * COL_PITCH - 26, oy + h + 1, UI_DIM, tr(STR_PROP_UTC));
    /* the "now" column: a cyan frame around it */
    if (u.now_hour >= 0 && u.now_hour < HOURS) {
        lv_draw_rect_dsc_t d;
        int x = ox + u.now_hour * COL_PITCH;
        lv_area_t a = { x - 1, oy - 1, x + COL_W, oy + h };

        lv_draw_rect_dsc_init(&d);
        d.bg_opa = LV_OPA_TRANSP;
        d.border_opa = LV_OPA_COVER;
        d.border_color = ui_c(UI_CYAN);
        d.border_width = 2;
        d.radius = 1;
        lv_draw_rect(l, &d, &a);
    }
}

/* ---- the keys ---- */

static lv_obj_t *make_key(int y, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(u.root, KEY_X, y, KEY_W, KEY_H);
    lv_obj_t *lbl;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    lbl = ui_text(k, &ui_font_semi_12, UI_FG, "");
    lv_obj_center(lbl);
    return lbl;                         /* the value label, to update */
}

static void set_key(lv_obj_t *lbl, const char *name, const char *val)
{
    char t[40];

    lv_snprintf(t, sizeof t, "%s\n%s", name, val);
    lv_label_set_text(lbl, t);
    lv_obj_center(lbl);
}

static void from_typed(const char *t)
{
    char g[8];

    take_grid(t, g);
    if (!sbx_prop_grid_valid(g)) {
        kit_note(tr(STR_PROP_BAD_GRID));
        return;
    }
    memcpy(u.from, g, sizeof g);
    recompute();
}

static void on_from(lv_event_t *e)
{
    (void)e;
    ui_entry_open(tr(STR_PROP_FROM_TITLE), UI_ENTRY_CALL, u.from, 6, from_typed);
    ui_entry_web_enter_ok();            /* its ENT sends nothing (entry.h) */
}

static void custom_typed(const char *t)
{
    char g[8];

    take_grid(t, g);
    if (!sbx_prop_grid_valid(g)) {
        kit_note(tr(STR_PROP_BAD_GRID));
        return;
    }
    memcpy(u.custom, g, sizeof g);
    u.ri = REG_CUSTOM;
    recompute();
}

static void set_region(int ri)
{
    u.ri = (ri % NREG + NREG) % NREG;
    if (u.ri == REG_CUSTOM) {
        ui_entry_open(tr(STR_PROP_TO_TITLE), UI_ENTRY_CALL, u.custom, 6, custom_typed);
        ui_entry_web_enter_ok();
    }
    recompute();
}

static void on_to(lv_event_t *e)
{
    (void)e;
    set_region(u.ri + 1);
}

static void sfi_typed(const char *t)
{
    int v = 0, n = 0;

    for (; t[n] >= '0' && t[n] <= '9' && n < 4; n++)
        v = v * 10 + (t[n] - '0');
    if (n == 0)
        return;
    if (v < 60)
        v = 60;
    if (v > 300)
        v = 300;
    u.sfi = v;
    u.sfi_set_ms = now_ms() | 1u;   /* non-zero: it was entered */
    recompute();
}

static void on_sfi(lv_event_t *e)
{
    char t[6];

    (void)e;
    lv_snprintf(t, sizeof t, "%d", u.sfi);
    ui_entry_open(tr(STR_PROP_SFI_TITLE), UI_ENTRY_DIGITS, t, 3, sfi_typed);
    ui_entry_web_enter_ok();
}

static void kp_typed(const char *t)
{
    if (t[0] < '0' || t[0] > '9')
        return;
    u.kp = t[0] - '0';
    u.kp_set_ms = now_ms() | 1u;
    recompute();
}

static void on_kp(lv_event_t *e)
{
    char t[4];

    (void)e;
    lv_snprintf(t, sizeof t, "%d", u.kp);
    ui_entry_open(tr(STR_PROP_KP_TITLE), UI_ENTRY_DIGITS, t, 1, kp_typed);
    ui_entry_web_enter_ok();
}

static void on_path(lv_event_t *e)
{
    (void)e;
    u.lp = !u.lp;
    recompute();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

/* ---- the legend: three colour swatches with a word each ---- */

static void swatch(int x, int y, uint32_t rgb, unsigned str)
{
    lv_obj_t *b = ui_box(u.root, x, y + 2, 10, 10);
    lv_obj_t *l;

    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, ui_c(rgb), 0);
    lv_obj_set_style_radius(b, 2, 0);
    l = ui_text(u.root, &ui_font_semi_10, UI_DIM, tr_id(str));
    lv_obj_set_pos(l, x + 14, y);
}

/* ---- build / update / close ---- */

void prop_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    struct settings s;
    struct handover h;
    lv_obj_t *key;
    int cy, ly, y, i;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.ri = 2;                           /* Europe: a common DX path */
    u.sfi = 130;                        /* a moderate default, until entered */
    u.kp = 2;
    u.nb = sbx_prop_band_count();
    if (u.nb > MAXB)
        u.nb = MAXB;
    u.now_hour = -1;

    settings_get(&s);
    if (sbx_prop_grid_valid(s.ft8_grid))
        take_grid(s.ft8_grid, u.from);
    from_gps_if_empty();

    rx_clock_start(&u.clk, handover_peek(HANDOVER, &h) ? h.utc : 0, now_ms());

    u.hdr = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.hdr, LABEL_X, top + 2);

    cy = top + 20;
    u.chart = ui_box(root, CHART_X, cy, HOURS * COL_PITCH, u.nb * ROW_H);
    lv_obj_add_event_cb(u.chart, on_chart_draw, LV_EVENT_DRAW_MAIN_END, 0);
    for (i = 0; i < u.nb; i++) {
        int row = u.nb - 1 - i;
        u.band_lbl[i] = ui_text(root, &ui_font_semi_10, UI_DIM, sbx_prop_band_name(i));
        lv_obj_set_pos(u.band_lbl[i], LABEL_X, cy + row * ROW_H);
    }

    ly = cy + u.nb * ROW_H + 18;
    u.sum = ui_text(root, &ui_font_semi_12, UI_FG, "");
    lv_obj_set_pos(u.sum, LABEL_X, ly);
    swatch(LABEL_X, ly + 16, UI_GREEN, STR_PROP_OPEN);
    swatch(LABEL_X + 90, ly + 16, UI_AMBER, STR_PROP_ABSORBED_L);
    swatch(LABEL_X + 200, ly + 16, UI_DIM, STR_PROP_CLOSED_L);
    u.note = ui_text(root, &ui_font_semi_10, UI_AMBER, "");
    lv_obj_set_pos(u.note, LABEL_X, ly + 32);

    y = top + 2;
    u.from_val = make_key(y, on_from);
    y += KEY_H + KEY_GAP;
    u.to_val = make_key(y, on_to);
    y += KEY_H + KEY_GAP;
    u.sfi_val = make_key(y, on_sfi);
    y += KEY_H + KEY_GAP;
    u.kp_val = make_key(y, on_kp);
    y += KEY_H + KEY_GAP;
    u.path_val = make_key(y, on_path);

    key = ui_box(root, KEY_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(key, UI_TILE_NORMAL);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(key);

    u.built = 1;
    recompute();
}

/* a few hours of the band table a pass, so the gui task is never held up */
#define COLS_PER_TICK 4

static void compute_step(void)
{
    const char *d = dest_grid();
    int did = 0;

    if (!inputs_ready()) {
        u.cc = HOURS;
        return;
    }
    for (int k = 0; k < COLS_PER_TICK && u.cc < HOURS; k++, u.cc++) {
        uint32_t t = u.base_day + (uint32_t)u.cc * 3600u;
        for (int b = 0; b < u.nb; b++) {
            int st = sbx_prop_band_state(u.from, d, (uint16_t)(u.sfi * 10),
                                         (uint16_t)(u.kp * 10), t, u.lp, b);
            u.cell[b][u.cc] = (uint8_t)(st >= 0 && st <= 2 ? st : CELL_CLOSED);
        }
        did = 1;
    }
    if (did)
        lv_obj_invalidate(u.chart);
}

static void relabel_keys(void)
{
    char v[16];

    set_key(u.from_val, tr(STR_PROP_FROM), u.from[0] ? u.from : "--");
    set_key(u.to_val, tr(STR_PROP_TO), dest_name());
    lv_snprintf(v, sizeof v, "%d", u.sfi);
    set_key(u.sfi_val, tr(STR_PROP_SFI), v);
    lv_snprintf(v, sizeof v, "%d", u.kp);
    set_key(u.kp_val, tr(STR_PROP_KP), v);
    set_key(u.path_val, tr(STR_PROP_PATH), tr_id(u.lp ? STR_PROP_LONG : STR_PROP_SHORT));
}

void prop_ui_update(void)
{
    uint64_t utc_ms = 0;
    uint32_t utc, bd;
    char a[24];
    int nh;

    if (!u.built)
        return;

    from_gps_if_empty();                /* once the GPS has a fix, if none was set */

    rx_clock_ms(&u.clk, &gps, now_ms(), &utc_ms);
    utc = (uint32_t)(utc_ms / 1000u);
    u.have_time = utc != 0;
    bd = u.have_time ? utc - utc % 86400u : 0;
    nh = u.have_time ? (int)(utc / 3600u % 24u) : -1;
    if (bd != u.base_day) {
        u.base_day = bd;
        recompute();
    }
    if (nh != u.now_hour) {
        u.now_hour = nh;
        lv_obj_invalidate(u.chart);
    }

    if (u.dirty) {
        u.dirty = 0;
        u.cc = 0;
        relabel_keys();
        {
            char t[64];
            lv_snprintf(t, sizeof t, "%s %s  %s %s  (%s)", tr(STR_PROP_FROM),
                        u.from[0] ? u.from : "--", tr(STR_PROP_TO), dest_name(),
                        tr(STR_PROP_ESTIMATE));
            lv_label_set_text(u.hdr, t);
        }
        lv_label_set_text(u.note, u.have_time ? "" : tr(STR_PROP_NO_TIME));
    }
    if (u.cc < HOURS)
        compute_step();

    /* the age (and, when it changes, the current estimate) */
    if (u.sfi_set_ms || u.kp_set_ms) {
        uint32_t newest = u.sfi_set_ms > u.kp_set_ms ? u.sfi_set_ms : u.kp_set_ms;
        lv_snprintf(a, sizeof a, tr(STR_PROP_AGE), (int)((now_ms() - newest) / 60000u));
    } else {
        lv_snprintf(a, sizeof a, "%s", tr(STR_PROP_DEFAULTS));
    }
    if (strcmp(a, u.age_shown)) {
        struct sbx_prop_est est;
        char line[96];

        memcpy(u.age_shown, a, sizeof u.age_shown);
        if (inputs_ready() && u.have_time &&
            sbx_prop_estimate(u.from, dest_grid(), (uint16_t)(u.sfi * 10),
                              (uint16_t)(u.kp * 10), utc, u.lp, &est) == 0)
            lv_snprintf(line, sizeof line, "SFI %d  Kp %d  (%s)   MUF %lu.%lu  LUF %lu.%lu MHz  %s",
                        u.sfi, u.kp, a,
                        (unsigned long)(est.muf_khz / 1000u), (unsigned long)(est.muf_khz / 100u % 10u),
                        (unsigned long)(est.luf_khz / 1000u), (unsigned long)(est.luf_khz / 100u % 10u),
                        tr_id(est.day ? STR_PROP_DAY : STR_PROP_NIGHT));
        else
            lv_snprintf(line, sizeof line, "SFI %d  Kp %d  (%s)", u.sfi, u.kp, a);
        lv_label_set_text(u.sum, line);
    }
}

void prop_ui_closed(void)
{
    u.built = 0;
}

void prop_ui_main_dial(int steps)
{
    if (steps)
        set_region(u.ri + steps);
}

void prop_ui_multi(int steps)
{
    int v = u.sfi + steps;

    if (v < 60)
        v = 60;
    if (v > 300)
        v = 300;
    if (v != u.sfi) {
        u.sfi = v;
        u.sfi_set_ms = now_ms() | 1u;
        recompute();
    }
}

void prop_ui_status(char *out, int size)
{
    struct sbx_prop_est est;
    uint64_t utc_ms = 0;
    uint32_t utc;

    rx_clock_ms(&u.clk, &gps, now_ms(), &utc_ms);
    utc = (uint32_t)(utc_ms / 1000u);
    if (!inputs_ready() || !utc ||
        sbx_prop_estimate(u.from, dest_grid(), (uint16_t)(u.sfi * 10),
                          (uint16_t)(u.kp * 10), utc, u.lp, &est) != 0) {
        lv_snprintf(out, size, "PROP: set the grids and the clock; estimate only, nothing sent");
        return;
    }
    lv_snprintf(out, size, "PROP %s->%s SFI %d Kp %d: MUF %lu LUF %lu kHz, %s (estimate, nothing sent)",
                u.from, dest_grid(), u.sfi, u.kp, (unsigned long)est.muf_khz,
                (unsigned long)est.luf_khz, est.day ? "day" : "night");
}
