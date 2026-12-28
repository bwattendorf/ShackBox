/* The spectrum scope and waterfall, in the stock IC-705's look (scope.h).
 *
 * The two pictures are LVGL canvases over our own RGB565 buffers, and this
 * file writes their pixels directly: a spectrum line is 480 columns, each a
 * vertical run of background or grid, then the fill, with the peak hold
 * over it; LVGL drawing that as polygons would cost far more. Things that
 * do not scroll with the waterfall (the marker over it, the labels, the
 * header) are LVGL objects on top.
 *
 * Colours from a photo of the stock screen (centre mode, 7 MHz): black
 * spectrum, grey grid, light grey fill, orange peak hold, blue waterfall
 * with light blue to white signals, white station line. */
#include "lanes.h"
#include "lib.h"
#include "scope.h"
#include "scope3d.h"
#include "scope_scale.h"
#include "scope_view.h"
#include "theme.h"
#include "lang.h"

#define W   480
#define HH  UI_SCOPE_HEAD_H
/* the header's middle (ui_scope_middle()): upstream's starts right of PEAK
 * (x 46); ShackBox's view chip (UI_SCOPE_VIEW_CHIP_X, "SP+WF" at its widest,
 * to about x 94) is there, so it starts after it and ends where upstream's
 * does, short of CENTER / FIX */
#define MID_X 100
#define MID_W 248
#define MAXR UI_SCOPE_ROWS_MAX
#define SH  (s->sh)                     /* the spectrum's rows now (0: not shown) */
#define WH  (s->wh)                     /* the waterfall's */
#define SY  HH                          /* the spectrum's top */
#define WY  (HH + SH)                   /* the waterfall's */
#define AY  (HH + SH + WH)              /* the axis' */
#define SPOT_H 14                       /* a row of spots (the font 10 px, a pixel above and under) */
#define SPOT_GAP 3                      /* pixels between two spots in a row */
#define COLS 10                         /* grid: 10 columns ... */
#define ROWS 6                          /* ... and 6 rows of 10 dB */

/* the peak hold: a column's highest level stays some lines (scope_look_hold:
 * 30 at first, about 3 s at 10 lines a second), then sinks PEAK_DECAY a line */
#define PEAK_DECAY 3

#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* the theme's (theme_set.h), Classic's in the comments */
#define C_BG     (ui_th[UIR_SCOPE_BG])      /* 0x000000 */
#define C_FRAME  (ui_th[UIR_SCOPE_FRAME])   /* 0x4A5058 the frame round the spectrum and waterfall */
#define C_GRID   (ui_th[UIR_SCOPE_GRID])    /* 0x404040 */
#define C_FILL   (ui_th[UIR_SCOPE_TRACE])   /* 0xCDCDDE the sweep */
#define C_TOP    (ui_th[UIR_SCOPE_TOP])     /* 0xF4F4FF its top pixel */
#define C_PEAK   (ui_th[UIR_SCOPE_PEAK])    /* 0xFF7028 the peak hold */
#define C_MARK   0xFFFFFF               /* the station, CENTER */
#define C_MARK_F 0x30D050               /* the station, FIX (stock: green, dashed) */
#define C_MARK_T 0xFF4040               /* the transmitter, SPLIT */
#define C_HEAD   0x1C1C20               /* the header strip */
#define C_PEAK3D 0xFFD820               /* the 3D view's peak trace (auto look) */

_Static_assert(UI_SCOPE_SHOWS == SCOPE_VIEWS, "the views' names for each view");

static uint16_t spec_px[W * MAXR] __attribute__((aligned(4)));
/* the waterfall's pixels: in the RAM under the program (app.ld .lowram,
 * not cleared at start), out of the 6 MB, which has no room for them;
 * ui_scope_create() fills them all before the canvas is first drawn */
static uint16_t wf_px[W * MAXR] __attribute__((section(".lowram"), aligned(4)));
/* the 3D view's sweeps (scope3d.h): kept in every view, so it starts with
 * a history; it draws into spec_px */
static struct scope3d hist3d;

struct scope {
    lv_obj_t *spec, *wf, *frame, *note, *marker_wf, *spot[UI_SCOPE_SPOTS], *flag;
    lv_obj_t *title, *middle;            /* "SPECTRUM SCOPE"; the room round it */
    lv_obj_t *mode, *grid, *edge[2], *axis[COLS - 1], *tick[COLS - 1];
    void (*mode_cb)(void);
    void (*grid_cb)(void);
    void (*auto_cb)(void);
    void (*view_cb)(void);
    void (*spot_cb)(int tap);
    lv_obj_t *view_chip;                /* the view's name; a touch: the view popup */
    lv_obj_t *peak_chip;                /* PEAK; AUTO in 3D with the auto look */
    bool auto3d;                        /* the 3D view's auto look (ui_scope_set_auto) */
    int ref, db_row;                    /* the scale (ui_scope_set_scale) */
    int adjusting;                      /* UI_SCOPE_ADJ_* */
    uint32_t centre, span, tuned;
    int64_t shift_rest;                 /* the 3D history's part column (scope3d_shift_cols) */
    int pb_lo, pb_hi;                   /* the receive passband, Hz from the station (ui_scope_set_passband) */
    char pb_name[8];                    /* its filter, for the flag */
    bool fixed;
    uint32_t spot_hz[UI_SCOPE_SPOTS];
    int spot_w[UI_SCOPE_SPOTS], spot_rank[UI_SCOPE_SPOTS], spot_tap[UI_SCOPE_SPOTS];
    int nspots;
    struct scope_look look;             /* SCOPE SET's choices */
    lv_obj_t *marker_tx, *off[2];       /* SPLIT's line in the waterfall; the arrows at the edges */
    uint32_t tx;                        /* the transmitter's, SPLIT; 0 none */
    bool full;                          /* over the soft keys */
    int64_t wf_rest;                    /* the waterfall's part column when tuning (scope3d_shift_cols' way) */
    uint8_t wf_line[W];                 /* the waterfall's next row: the highest of ... */
    int wf_lines;                       /* ... this many lines so far */
    uint16_t avg[W];                    /* the spectrum's average, 8.8 */
    uint8_t last[W];                    /* the newest line, resampled, averaged */
    uint8_t peak[W], hold[W];           /* the peak hold; lines left before it sinks */
    int have_data;
    uint16_t lut[256];                  /* waterfall: level -> colour */
    uint16_t lut3d[256];                /* ... dark near the floor: the 3D view's auto look */
    int sh, wh;                         /* the pictures' rows now */
    int y, h, expd_y;                   /* the geometry (ui_scope_set_geometry) */
    bool expd;
    enum ui_scope_show show;
};

/* ------------------------------------------------------------ colours */

static uint32_t blend(uint32_t a, uint32_t b, int alpha)   /* @a over @b, 0..255 */
{
    uint32_t c = 0;

    for (int sh = 0; sh <= 16; sh += 8)
        c |= (((a >> sh & 0xFF) * (uint32_t)alpha + (b >> sh & 0xFF) * (uint32_t)(255 - alpha)) / 255)
             << sh;
    return c;
}

static uint16_t to565(uint32_t c)
{
    return RGB565(c >> 16 & 0xFF, c >> 8 & 0xFF, c & 0xFF);
}

/* waterfall: the theme's palette (theme_set.h; Classic's: the noise blue,
 * signals light blue, cyan, white). The levels: noise about 25..100 on
 * the radio, strong stations up to 255 (scope_rx.c) */
static void make_lut(struct scope *s)
{
    int n;
    const struct ui_wf_stop *stops = ui_wf_stops(scope_look_palette(&s->look) >= 0 ? scope_look_palette(&s->look) : ui_th_wf, &n);

    (void)n;                            /* (the last stop is at 255) */
    for (int j = 0; j < 256; j++) {
        int k = 0, i = scope_look_level(j, (int8_t)s->look.v[SLK_STRENGTH]);

        while (stops[k + 1].at < i)
            k++;
        s->lut[j] = to565(blend(stops[k + 1].c, stops[k].c,
                                (i - stops[k].at) * 255 / (stops[k + 1].at - stops[k].at)));
    }
    scope3d_auto_lut(s->lut, s->lut3d);
}

/* ------------------------------------------------------------ geometry */

/* x of @hz in the window; may be outside 0..W-1 */
static int x_of(const struct scope *s, uint32_t hz)
{
    int64_t d = (int64_t)hz - ((int64_t)s->centre - s->span / 2);

    if (!s->span)
        return -1;
    return (int)(d * W / (int64_t)s->span);
}

/* the row of a level 0..255: 0 the bottom row, 255 the top (in 3D: the
 * front sweep's) */
static int y_of(const struct scope *s, int level)
{
    if (s->show == UI_SCOPE_3D)
        return scope3d_front_y(SH, level);
    return SH - 1 - level * (SH - 1) / 255;
}

/* --------------------------------------------------------------- drawing */

/* a thin line from row @a to row @b in column @x (inclusive, any order) */
static void column(const struct scope *s, int x, int a, int b, uint16_t c)
{
    if (a > b) {
        int t = a;

        a = b, b = t;
    }
    for (int y = a; y <= b && y < SH; y++)
        if (y >= 0)
            spec_px[y * W + x] = c;
}

static void draw_spectrum(struct scope *s)
{
    uint16_t bg = to565(C_BG), grid = to565(C_GRID), fill = to565(C_FILL), top = to565(C_TOP);
    uint16_t peak = to565(C_PEAK), mark = to565(s->fixed ? C_MARK_F : C_MARK);
    int mx = x_of(s, s->tuned), tx = s->tx ? x_of(s, s->tx) : -1, prev = -1;
    int line = s->look.v[SLK_TRACE] == SLK_TRACE_LINE;

    if (s->look.v[SLK_TRACE] == SLK_TRACE_FILL)
        top = fill;

    if (s->show == UI_SCOPE_3D) {       /* the 3D view takes the spectrum's place */
        struct scope3d_marks m = { mx >= 0 && mx < W ? mx : -1, mark, 0, 0, 0, to565(C_PEAK3D) };

        if (!scope3d_lane(mx, s->pb_lo, s->pb_hi, s->span, W, &m.pb_x0, &m.pb_x1))
            m.pb_x0 = m.pb_x1 = 0;
        if (s->auto3d) {                /* the peak trace: where it stands out of the floor */
            m.peak_min = scope_scale(S3D_FLOOR_BASE + S3D_PEAK_OVER, s->ref, s->db_row);
            if (m.peak_min < 1)
                m.peak_min = 1;
        }
        scope3d_draw_marks(&hist3d, spec_px, W, W, SH, s->auto3d ? s->lut3d : s->lut, bg, &m);
        lv_obj_invalidate(s->spec);
        return;
    }
    for (int x = 0; x < W; x++) {
        int t = s->have_data ? y_of(s, s->last[x]) : SH;
        int gx = x && x % (W / COLS) == 0;
        uint16_t *p = &spec_px[x];

        for (int y = 0; y < SH; y++, p += W) {
            if (y > t && !line)
                *p = fill;
            else if (y == t)
                *p = top;
            else if (gx || (y && (y * ROWS) % SH < ROWS))
                *p = grid;
            else
                *p = bg;
        }
    }
    if (line && s->have_data)           /* the line alone, joined from column to column */
        for (int x = 0; x < W; x++) {
            int y = y_of(s, s->last[x]);

            column(s, x, prev < 0 ? y : prev, y, top);
            prev = y;
        }
    prev = -1;
    if (tx >= 0 && tx < W)
        column(s, tx, 0, SH - 1, to565(C_MARK_T));
    /* the station: a line, dashed in FIX */
    if (mx >= 0 && mx < W)
        for (int y = 0; y < SH; y++)
            if (!s->fixed || y % 6 < 4)
                spec_px[y * W + mx] = mark;
    /* the peak hold over it all, joined from column to column */
    if (s->have_data && scope_look_hold(&s->look))
        for (int x = 0; x < W; x++) {
            int y = y_of(s, s->peak[x]);

            column(s, x, prev < 0 ? y : prev, y, peak);
            prev = y;
        }
    lv_obj_invalidate(s->spec);
}

/* the peak hold after a new line */
static void hold_peaks(struct scope *s)
{
    int lines = scope_look_hold(&s->look);

    for (int x = 0; x < W; x++) {
        if (s->last[x] >= s->peak[x]) {
            s->peak[x] = s->last[x];
            s->hold[x] = (uint8_t)(lines > 0 ? lines : 0);
        } else if (lines < 0) {
            ;                           /* for ever */
        } else if (s->hold[x]) {
            s->hold[x]--;
        } else {
            int v = s->peak[x] - PEAK_DECAY;

            s->peak[x] = (uint8_t)(v > s->last[x] ? v : s->last[x]);
        }
    }
}

/* the 3D view's filter flag: at the front, just left of the passband's
 * lane (right of it when there is no room), on the bottom rows */
static void place_flag(struct scope *s)
{
    int x0, x1, w, h, x;

    if (s->show != UI_SCOPE_3D || !s->pb_name[0] ||
        !scope3d_lane(x_of(s, s->tuned), s->pb_lo, s->pb_hi, s->span, W, &x0, &x1) ||
        x1 <= 0 || x0 >= W) {
        lv_obj_add_flag(s->flag, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_update_layout(s->flag);
    w = lv_obj_get_width(s->flag);
    h = lv_obj_get_height(s->flag);
    x = x0 - 2 - w >= 0 ? x0 - 2 - w : x1 + 2;
    lv_obj_set_pos(s->flag, x > W - w ? W - w : x, SY + SH - h);
    lv_obj_remove_flag(s->flag, LV_OBJ_FLAG_HIDDEN);
}

/* SPLIT's line, and an arrow at the edge a marker is beyond */
static void place_tx(struct scope *s, int mx)
{
    int tx = s->tx ? x_of(s, s->tx) : 0;

    if (s->tx && tx >= 0 && tx < W) {
        lv_obj_set_x(s->marker_tx, tx);
        lv_obj_remove_flag(s->marker_tx, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s->marker_tx, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 2; i++) {
        int rx_out = s->span && (i ? mx >= W : mx < 0), tx_out = s->span && s->tx && (i ? tx >= W : tx < 0);
        const char *who = rx_out && tx_out ? "RX TX" : rx_out ? "RX" : "TX";

        if (rx_out || tx_out) {
            lv_label_set_text_fmt(s->off[i], i ? "%s >" : "< %s", who);
            lv_obj_set_style_text_color(s->off[i], ui_c(tx_out ? C_MARK_T : C_MARK_F), 0);
            lv_obj_align(s->off[i], i ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, i ? -3 : 3, SY + 13);
            lv_obj_remove_flag(s->off[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s->off[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void place_marker(struct scope *s)
{
    int mx = x_of(s, s->tuned);

    place_flag(s);
    lv_obj_set_style_bg_color(s->marker_wf, ui_c(s->fixed ? C_MARK_F : C_MARK), 0);
    if (mx >= 0 && mx < W) {
        lv_obj_set_x(s->marker_wf, mx);
        lv_obj_remove_flag(s->marker_wf, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s->marker_wf, LV_OBJ_FLAG_HIDDEN);
    }
    place_tx(s, mx);
}

/* the spots in rows (ui_lanes): along the top of the spectrum, or of
 * the waterfall when it is alone; in 3D over the front sweep's
 * full-scale height, the first row lowest */
static void place_spots(struct scope *s)
{
    int cx[UI_SCOPE_SPOTS], w[UI_SCOPE_SPOTS], rank[UI_SCOPE_SPOTS], x[UI_SCOPE_SPOTS], lane[UI_SCOPE_SPOTS];
    int idx[UI_SCOPE_SPOTS], n = 0, lanes = (SH ? SH : WH) / 2 / SPOT_H;

    if (lanes > 3)
        lanes = 3;
    if (lanes < 1)
        lanes = 1;
    for (int i = 0; i < s->nspots; i++) {
        int c = x_of(s, s->spot_hz[i]);

        if (c < 0 || c >= W)
            continue;                   /* off the window */
        idx[n] = i;
        cx[n] = c;
        w[n] = s->spot_w[i];
        rank[n] = s->spot_rank[i];
        n++;
    }
    ui_lanes(n, cx, w, rank, W, lanes, SPOT_GAP, x, lane);
    for (int i = 0; i < UI_SCOPE_SPOTS; i++)
        lv_obj_add_flag(s->spot[i], LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < n; k++) {
        int y;

        if (lane[k] < 0)
            continue;
        if (s->show == UI_SCOPE_3D) {
            y = SY + scope3d_front_y(SH, 255) - (lane[k] + 1) * SPOT_H;
            if (y < SY + 1)
                y = SY + 1;
        } else {
            y = (SH ? SY : WY) + 1 + lane[k] * SPOT_H;
        }
        lv_obj_set_pos(s->spot[idx[k]], x[k], y);
        lv_obj_remove_flag(s->spot[idx[k]], LV_OBJ_FLAG_HIDDEN);
    }
}

/* "3.2M", "16M", "50k", "2.5k", "500" */
static void khz_text(char *buf, int size, uint32_t hz)
{
    if (hz >= 1000000 && hz % 1000000)
        lv_snprintf(buf, size, "%lu.%luM", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz % 1000000 / 100000));
    else if (hz >= 1000000)
        lv_snprintf(buf, size, "%luM", (unsigned long)(hz / 1000000));
    else if (hz >= 1000 && hz % 1000)
        lv_snprintf(buf, size, "%lu.%luk", (unsigned long)(hz / 1000), (unsigned long)(hz % 1000 / 100));
    else if (hz >= 1000)
        lv_snprintf(buf, size, "%luk", (unsigned long)(hz / 1000));
    else
        lv_snprintf(buf, size, "%lu", (unsigned long)hz);
}

/* @hz in MHz with @d decimals (rounded), "7.150" */
static void mhz_text(char *buf, int size, uint32_t hz, int d)
{
    uint32_t unit = 1, v;

    for (int i = d; i < 6; i++)
        unit *= 10;
    v = (hz + unit / 2) / unit;
    if (!d) {
        lv_snprintf(buf, size, "%lu", (unsigned long)v);
        return;
    }
    {
        uint32_t p = 1;

        for (int i = 0; i < d; i++)
            p *= 10;
        lv_snprintf(buf, size, "%lu.%0*lu", (unsigned long)(v / p), d, (unsigned long)(v % p));
    }
}

/* the header's chip and grid text, the corners, the axis */
static void place_labels(struct scope *s)
{
    uint32_t step = s->span / COLS, lo = s->centre - s->span / 2;
    int d = step >= 1000000 ? 1 : step >= 10000 ? 2 : step >= 1000 ? 3 : 4;
    /* CENTER, but the window pushed off the station by the edge of what
     * the ADC sees (0 .. 32.256 MHz, drivers/radio.c): the station's side
     * shown by an arrow, the corners the edges' frequencies as in FIX */
    bool pushed = !s->fixed && s->span && s->tuned != s->centre;
    char a[16], b[24];

    lv_label_set_text(s->mode, s->fixed ? tr(STR_SCOPE_FIX) : !pushed ? tr(STR_SCOPE_CENTER)
                      : s->tuned < s->centre ? tr(STR_SCOPE_CENTER_2) : tr(STR_SCOPE_CENTER_3));
    khz_text(a, sizeof a, step);
    if (s->adjusting == UI_SCOPE_ADJ_REF)
        lv_snprintf(b, sizeof b, tr(STR_SCOPE_REF_DB), s->ref > 0 ? "+" : "", s->ref);
    else if (s->adjusting == UI_SCOPE_ADJ_ROW)
        lv_snprintf(b, sizeof b, tr(STR_SCOPE_GRID_DB), a, s->db_row);
    else if (s->ref)            /* without "Grid": the FIX chip and the title still fit */
        lv_snprintf(b, sizeof b, tr(STR_SCOPE_DB_REF), a, s->db_row, s->ref > 0 ? "+" : "", s->ref);
    else
        lv_snprintf(b, sizeof b, tr(STR_SCOPE_GRID_DB_2), a, s->db_row);
    lv_label_set_text(s->grid, s->span || s->adjusting ? b : "");
    /* the setting the knob is on: dark text on the peak colour */
    lv_obj_set_style_bg_opa(s->grid, s->adjusting ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(s->grid, ui_c(s->adjusting ? 0x101014 : UI_FG), 0);
    lv_obj_update_layout(s->grid);              /* the chip just left of the grid text */
    lv_obj_align_to(s->mode, s->grid, LV_ALIGN_OUT_LEFT_MID, -8, 0);

    if (!s->span) {
        lv_label_set_text(s->edge[0], "");
        lv_label_set_text(s->edge[1], "");
    } else if (s->fixed || pushed) {            /* the edges, as stock in FIX */
        mhz_text(a, sizeof a, lo, 3);
        lv_label_set_text(s->edge[0], a);
        mhz_text(a, sizeof a, lo + s->span, 3);
        lv_label_set_text(s->edge[1], a);
    } else {                                    /* half the span either side */
        khz_text(a, sizeof a, s->span / 2);
        lv_label_set_text_fmt(s->edge[0], "-%s", a);
        lv_label_set_text_fmt(s->edge[1], "+%s", a);
    }

    for (int k = 0; k < COLS - 1; k++) {
        int x = W * (k + 1) / COLS;

        if (!s->span) {
            lv_label_set_text(s->axis[k], "");
            continue;
        }
        mhz_text(a, sizeof a, lo + step * (uint32_t)(k + 1), d);
        lv_label_set_text(s->axis[k], a);
        lv_obj_update_layout(s->axis[k]);
        lv_obj_set_x(s->axis[k], x - lv_obj_get_width(s->axis[k]) / 2);
    }
}

/* ---------------------------------------------------------------- public */

static void on_delete(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

static void on_mode(lv_event_t *e)
{
    struct scope *s = lv_event_get_user_data(e);

    if (s->mode_cb)
        s->mode_cb();
}

/* the header's left chip: PEAK, or AUTO in the 3D view with the auto look */
static void show_peak_chip(struct scope *s)
{
    int a = s->show == UI_SCOPE_3D && s->auto3d;

    lv_label_set_text(s->peak_chip, a ? tr(STR_SCOPE_AUTO) : tr(STR_SCOPE_PEAK));
    lv_obj_set_style_text_color(s->peak_chip, ui_c(a ? C_PEAK3D : C_PEAK), 0);
}

static void on_auto(lv_event_t *e)
{
    struct scope *s = lv_event_get_user_data(e);

    if (s->show == UI_SCOPE_3D && s->auto_cb)
        s->auto_cb();
}

/* a touch on a label with a tap number (ui_scope_on_spot_tap) */
static void on_spot(lv_event_t *e)
{
    struct scope *s = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_target(e);

    for (int i = 0; i < s->nspots; i++)
        if (s->spot[i] == t && s->spot_tap[i] && s->spot_cb)
            s->spot_cb(s->spot_tap[i]);
}

static void on_view(lv_event_t *e)
{
    struct scope *s = lv_event_get_user_data(e);

    if (s->view_cb)
        s->view_cb();
}

static void on_grid(lv_event_t *e)
{
    struct scope *s = lv_event_get_user_data(e);

    if (s->grid_cb)
        s->grid_cb();
}

static lv_obj_t *canvas(lv_obj_t *parent, int y, uint16_t *px, int h)
{
    lv_obj_t *c = lv_canvas_create(parent);

    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, px, W, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c, 0, y);
    return c;
}

static lv_obj_t *label(lv_obj_t *parent, uint32_t colour, const char *text)
{
    return ui_text(parent, &ui_font_semi_10, colour, text);   /* small, as stock's */
}

/* Size and place everything for s->y/h/expd_y, s->expd and s->show: the
 * rows between the header and the axis go to the spectrum and the
 * waterfall (both: the spectrum a little more, as before: 50 to 37), or
 * all to one of them */
static void relayout(lv_obj_t *o, struct scope *s)
{
    int top = s->expd && s->expd_y ? s->expd_y : s->y;
    int h = (s->expd && s->full ? LV_VER_RES - 1 : s->y + s->h) - top, rows = h - HH - UI_SCOPE_AXIS_H;

    if (rows > 2 * MAXR)
        rows = 2 * MAXR;
    if (rows < 2)
        rows = 2;
    s->sh = s->show == UI_SCOPE_WATERFALL ? 0
            : s->show == UI_SCOPE_SPECTRUM || s->show == UI_SCOPE_3D ? rows : rows * scope_look_share(&s->look) / 100;
    s->wh = rows - s->sh;
    if (s->sh > MAXR)
        s->sh = MAXR;
    if (s->wh > MAXR)
        s->wh = MAXR;
    lv_obj_set_pos(o, 0, top);
    lv_obj_set_size(o, W, HH + SH + WH + UI_SCOPE_AXIS_H);

    /* the canvases keep their buffers' stride, W: a new height only shows
     * more or fewer of the same rows (the waterfall keeps its history) */
    lv_canvas_set_buffer(s->spec, spec_px, W, SH ? SH : 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_y(s->spec, SY);
    if (SH)
        lv_obj_remove_flag(s->spec, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s->spec, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(s->wf, wf_px, W, WH ? WH : 1, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_y(s->wf, WY);
    if (WH)
        lv_obj_remove_flag(s->wf, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s->wf, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(s->marker_wf, WY);
    lv_obj_set_height(s->marker_wf, WH ? WH : 1);
    lv_obj_set_y(s->marker_tx, WY);
    lv_obj_set_height(s->marker_tx, WH ? WH : 1);
    lv_obj_set_pos(s->frame, 0, 0);     /* round it all: the header, the pictures, the frequencies */
    lv_obj_set_height(s->frame, HH + SH + WH + UI_SCOPE_AXIS_H);
    lv_obj_set_y(s->edge[0], SY);
    lv_obj_align(s->edge[1], LV_ALIGN_TOP_RIGHT, -3, SY);
    for (int k = 0; k < COLS - 1; k++) {
        lv_obj_set_y(s->tick[k], AY);
        lv_obj_set_y(s->axis[k], AY + 2);
    }
    lv_obj_align(s->note, LV_ALIGN_TOP_MID, 0, HH + (SH + WH) / 2 - 8);
    show_peak_chip(s);
    lv_label_set_text(s->view_chip, scope_view_name(s->show));
    place_marker(s);
    place_spots(s);
    draw_spectrum(s);
}

lv_obj_t *ui_scope_create(lv_obj_t *parent, int y)
{
    lv_obj_t *o = ui_box(parent, 0, y, W, UI_SCOPE_HEIGHT);
    struct scope *s = lv_malloc_zeroed(sizeof *s);
    lv_obj_t *h, *l;

    lv_obj_set_user_data(o, s);
    lv_obj_add_event_cb(o, on_delete, LV_EVENT_DELETE, s);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, ui_c(C_BG), 0);
    make_lut(s);

    /* the header: PEAK, the title, CENTER / FIX (a touch switches), the grid */
    h = ui_box(o, 0, 0, W, HH);
    lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(h, ui_c(C_HEAD), 0);
    /* PEAK: in the 3D view a touch switches the auto look (AUTO) */
    l = s->peak_chip = label(h, C_PEAK, tr(STR_SCOPE_PEAK));
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(0x3A3A40), 0);
    lv_obj_set_style_radius(l, 2, 0);
    lv_obj_set_style_pad_hor(l, 4, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
    lv_obj_set_ext_click_area(l, 8);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(l, on_auto, LV_EVENT_CLICKED, s);
    /* the view: a touch opens the view popup (ui_scope_on_view_tap); its
     * touch area clear of PEAK's */
    l = s->view_chip = label(h, UI_FG, scope_view_name(UI_SCOPE_BOTH));
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(0x3A3A40), 0);
    lv_obj_set_style_radius(l, 2, 0);
    lv_obj_set_style_pad_hor(l, 4, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, UI_SCOPE_VIEW_CHIP_X, 0);
    lv_obj_set_ext_click_area(l, 6);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(l, on_view, LV_EVENT_CLICKED, s);
    s->title = label(h, UI_FG, tr(STR_SCOPE_SPECTRUM_SCOPE));
    lv_obj_align(s->title, LV_ALIGN_CENTER, 0, 0);
    /* between the view chip and the CENTER / FIX chip (which starts near
     * x 355 at its widest): room for others' text, in place of the title */
    s->middle = ui_box(h, MID_X, 0, MID_W, HH);
    lv_obj_remove_flag(s->middle, LV_OBJ_FLAG_CLICKABLE);
    s->mode = label(h, 0xDCEBFF, tr(STR_SCOPE_CENTER));
    lv_obj_set_style_bg_opa(s->mode, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s->mode, ui_c(0x1E508C), 0);
    lv_obj_set_style_radius(s->mode, 3, 0);
    lv_obj_set_style_pad_hor(s->mode, 6, 0);
    lv_obj_set_ext_click_area(s->mode, 8);
    lv_obj_add_flag(s->mode, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->mode, on_mode, LV_EVENT_CLICKED, s);
    s->grid = label(h, UI_FG, "");
    lv_obj_align(s->grid, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_bg_color(s->grid, ui_c(C_PEAK), 0);
    lv_obj_set_style_radius(s->grid, 3, 0);
    lv_obj_set_style_pad_hor(s->grid, 4, 0);
    lv_obj_set_ext_click_area(s->grid, 8);
    lv_obj_add_flag(s->grid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->grid, on_grid, LV_EVENT_CLICKED, s);
    s->db_row = SCOPE_DB_ROW_DEFAULT;

    s->y = y, s->h = UI_SCOPE_HEIGHT;
    s->sh = s->wh = 1;                  /* until relayout() */
    s->spec = canvas(o, SY, spec_px, 1);
    s->wf = canvas(o, WY, wf_px, 1);
    s->edge[0] = label(o, UI_FG, "");
    lv_obj_set_pos(s->edge[0], 3, SY);
    s->edge[1] = label(o, UI_FG, "");
    lv_obj_align(s->edge[1], LV_ALIGN_TOP_RIGHT, -3, SY);
    /* a frame round the whole scope (header, spectrum, waterfall, the
     * frequencies under them), as stock's */
    s->frame = ui_box(o, 0, SY, W, 1);
    lv_obj_set_style_border_width(s->frame, 1, 0);
    lv_obj_set_style_border_color(s->frame, ui_c(C_FRAME), 0);
    lv_obj_remove_flag(s->frame, LV_OBJ_FLAG_CLICKABLE);
    {                                   /* ... and a line between the header and the spectrum */
        lv_obj_t *l = ui_box(o, 0, SY - 1, W, 1);

        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(l, ui_c(C_FRAME), 0);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    s->marker_wf = ui_box(o, 0, WY, 1, WH);
    lv_obj_set_style_bg_opa(s->marker_wf, LV_OPA_COVER, 0);
    lv_obj_add_flag(s->marker_wf, LV_OBJ_FLAG_HIDDEN);

    s->marker_tx = ui_box(o, 0, WY, 1, WH);
    lv_obj_set_style_bg_opa(s->marker_tx, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s->marker_tx, ui_c(C_MARK_T), 0);
    lv_obj_add_flag(s->marker_tx, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) {
        s->off[i] = label(o, C_MARK_F, "");
        lv_obj_add_flag(s->off[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* the axis: a tick and a frequency under each grid line */
    for (int k = 0; k < COLS - 1; k++) {
        lv_obj_t *t = s->tick[k] = ui_box(o, W * (k + 1) / COLS, AY, 1, 3);

        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(t, ui_c(0xA0A0A0), 0);
        s->axis[k] = label(o, 0xDCDCDC, "");
        lv_obj_set_y(s->axis[k], AY + 2);
    }
    for (int i = 0; i < UI_SCOPE_SPOTS; i++) {
        s->spot[i] = label(o, UI_BG0, "");
        lv_obj_set_style_bg_opa(s->spot[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s->spot[i], 2, 0);
        lv_obj_set_style_pad_hor(s->spot[i], 3, 0);
        lv_obj_set_style_pad_ver(s->spot[i], 1, 0);
        lv_obj_add_flag(s->spot[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_ext_click_area(s->spot[i], 4);
        lv_obj_add_event_cb(s->spot[i], on_spot, LV_EVENT_CLICKED, s);     /* clickable only with a tap */
    }
    /* the 3D view's filter flag (place_flag): dark on the lane's tint */
    s->flag = label(o, 0x101830, "");
    lv_obj_set_style_bg_opa(s->flag, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s->flag, ui_c(0xC8D0F0), 0);
    lv_obj_set_style_radius(s->flag, 2, 0);
    lv_obj_set_style_pad_hor(s->flag, 3, 0);
    lv_obj_add_flag(s->flag, LV_OBJ_FLAG_HIDDEN);
    s->note = ui_text(o, &ui_font_semi_12, 0xB4C8FF, "");
    for (int i = 0; i < W * MAXR; i++)
        wf_px[i] = s->lut[0];
    place_labels(s);
    relayout(o, s);
    ui_scope_clear(o, 0);
    return o;
}

void ui_scope_set_geometry(lv_obj_t *o, int y, int h, int expd_y)
{
    struct scope *s = lv_obj_get_user_data(o);

    s->y = y, s->h = h, s->expd_y = expd_y;
    relayout(o, s);
}

void ui_scope_set_view(lv_obj_t *o, bool expd, enum ui_scope_show show)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (expd == s->expd && show == s->show)
        return;
    s->expd = expd, s->show = show < UI_SCOPE_SHOWS ? show : UI_SCOPE_BOTH;
    relayout(o, s);
}

void ui_scope_set_full(lv_obj_t *o, bool full)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (full == s->full)
        return;
    s->full = full;
    if (full)
        lv_obj_move_foreground(o);      /* over the soft keys */
    relayout(o, s);
}

void ui_scope_set_look(lv_obj_t *o, const struct scope_look *look)
{
    struct scope *s = lv_obj_get_user_data(o);
    struct scope_look l = *look;
    int share = scope_look_share(&s->look);

    scope_look_valid(&l);
    if (!memcmp(&l, &s->look, sizeof l))
        return;
    s->look = l;
    make_lut(s);
    if (share != scope_look_share(&l))
        relayout(o, s);
    else
        draw_spectrum(s);
}

void ui_scope_set_tx(lv_obj_t *o, uint32_t hz)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (hz == s->tx)
        return;
    s->tx = hz;
    place_marker(s);
    draw_spectrum(s);
}

/* the waterfall moved with the window, as stock's: what was at column c is
 * now at c - @cols; the columns that come in are empty */
static void shift_waterfall(struct scope *s, int cols)
{
    int n = cols < 0 ? -cols : cols, keep = W - n;

    if (!cols)
        return;
    for (int y = 0; y < MAXR; y++) {
        uint16_t *p = &wf_px[y * W];

        if (keep > 0)
            memmove(cols > 0 ? p : p + n, cols > 0 ? p + n : p, (size_t)keep * sizeof *p);
        for (int x = 0; x < (keep > 0 ? n : W); x++)
            p[cols > 0 && keep > 0 ? keep + x : x] = s->lut[0];
    }
    s->wf_lines = 0;                    /* a row not finished was of the old window */
    lv_obj_invalidate(s->wf);
}

void ui_scope_set_span(lv_obj_t *o, uint32_t centre, uint32_t span, bool fixed)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (centre == s->centre && span == s->span && fixed == s->fixed)
        return;
    if (!fixed && !s->fixed && span == s->span && s->centre) {
        /* CENTER, a new station: the 3D view's sweeps move with the
         * window, whole columns at a time, so a station stays in its
         * lane rather than smearing across (far: they start again) */
        scope3d_shift(&hist3d, scope3d_shift_cols(&s->shift_rest, (int64_t)centre - s->centre, span));
        {                               /* the waterfall the same way, in its own columns */
            int64_t cols;

            s->wf_rest += ((int64_t)centre - s->centre) * W;
            cols = s->wf_rest / (int64_t)span;
            s->wf_rest -= cols * (int64_t)span;
            shift_waterfall(s, (int)(cols > W ? W : cols < -W ? -W : cols));
        }
    } else {
        scope3d_clear(&hist3d);                 /* the old sweeps were of another window */
        s->shift_rest = s->wf_rest = 0;
    }
    s->centre = centre, s->span = span, s->fixed = fixed;
    memset(s->peak, 0, sizeof s->peak);         /* the old peaks were elsewhere */
    memset(s->hold, 0, sizeof s->hold);
    place_labels(s);
    place_marker(s);
    place_spots(s);
    draw_spectrum(s);
}

void ui_scope_set_tuning(lv_obj_t *o, uint32_t hz)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (hz == s->tuned)
        return;
    s->tuned = hz;
    place_marker(s);
    place_labels(s);                    /* CENTER: pushed or not */
    draw_spectrum(s);
}

void ui_scope_set_passband(lv_obj_t *o, int lo_hz, int hi_hz, const char *name)
{
    struct scope *s = lv_obj_get_user_data(o);
    char n[sizeof s->pb_name];

    if (lo_hz >= hi_hz)
        lo_hz = hi_hz = 0, name = 0;
    lv_snprintf(n, sizeof n, "%s", name ? name : "");
    if (lo_hz == s->pb_lo && hi_hz == s->pb_hi && !memcmp(n, s->pb_name, sizeof n))
        return;
    s->pb_lo = lo_hz, s->pb_hi = hi_hz;
    memcpy(s->pb_name, n, sizeof n);
    lv_label_set_text(s->flag, n);
    place_flag(s);
    if (s->show == UI_SCOPE_3D)
        draw_spectrum(s);
}

void ui_scope_set_spots(lv_obj_t *o, const struct ui_spot *spots, int n)
{
    struct scope *s = lv_obj_get_user_data(o);

    s->nspots = n > UI_SCOPE_SPOTS ? UI_SCOPE_SPOTS : n;
    for (int i = 0; i < s->nspots; i++) {
        s->spot_hz[i] = spots[i].hz;
        s->spot_rank[i] = spots[i].rank;
        lv_label_set_text(s->spot[i], spots[i].text);
        lv_obj_set_style_bg_color(s->spot[i], ui_c(spots[i].colour), 0);
        s->spot_tap[i] = spots[i].tap > 0 ? spots[i].tap : 0;
        if (s->spot_tap[i])
            lv_obj_add_flag(s->spot[i], LV_OBJ_FLAG_CLICKABLE);
        else
            lv_obj_remove_flag(s->spot[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_update_layout(s->spot[i]);
        s->spot_w[i] = lv_obj_get_width(s->spot[i]);
    }
    place_spots(s);
}

void ui_scope_on_spot_tap(lv_obj_t *o, void (*cb)(int tap))
{
    struct scope *s = lv_obj_get_user_data(o);

    s->spot_cb = cb;
}

void ui_scope_on_mode_tap(lv_obj_t *o, void (*cb)(void))
{
    struct scope *s = lv_obj_get_user_data(o);

    s->mode_cb = cb;
}

void ui_scope_on_view_tap(lv_obj_t *o, void (*cb)(void))
{
    struct scope *s = lv_obj_get_user_data(o);

    s->view_cb = cb;
}

void ui_scope_on_grid_tap(lv_obj_t *o, void (*cb)(void))
{
    struct scope *s = lv_obj_get_user_data(o);

    s->grid_cb = cb;
}

void ui_scope_set_scale(lv_obj_t *o, int ref_db, int db_row)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (db_row <= 0)
        db_row = SCOPE_DB_ROW_DEFAULT;
    if (s->ref == ref_db && s->db_row == db_row)
        return;
    s->ref = ref_db, s->db_row = db_row;
    place_labels(s);
}

void ui_scope_set_auto(lv_obj_t *o, bool on)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (s->auto3d == on)
        return;
    s->auto3d = on;
    scope3d_clear(&hist3d);             /* its sweeps were on the other scale */
    show_peak_chip(s);
    draw_spectrum(s);
}

void ui_scope_on_auto_tap(lv_obj_t *o, void (*cb)(void))
{
    struct scope *s = lv_obj_get_user_data(o);

    s->auto_cb = cb;
}

void ui_scope_set_adjusting(lv_obj_t *o, int what)
{
    struct scope *s = lv_obj_get_user_data(o);

    if (s->adjusting == what)
        return;
    s->adjusting = what;
    place_labels(s);
}

void ui_scope_push(lv_obj_t *o, const uint8_t *levels, int n)
{
    struct scope *s = lv_obj_get_user_data(o);
    uint8_t raw[W];

    if (n <= 0)
        return;
    /* on the scale; the 3D view takes the same line (W at least n: every
     * one of the DSP's bins is in it) */
    for (int x = 0; x < W; x++) {
        raw[x] = scope_scale(levels[x * n / W], s->ref, s->db_row);
        s->last[x] = scope_look_average(&s->look, &s->avg[x], raw[x]);
    }
    if (s->auto3d) {                    /* the 3D view's auto look: over the line's floor */
        uint8_t rel[W];
        int f = scope3d_auto_floor(&hist3d, levels, n);

        for (int x = 0; x < W; x++)
            rel[x] = scope_scale(scope3d_auto_level(levels[x * n / W], f), s->ref, s->db_row);
        scope3d_push(&hist3d, rel, W);
    } else {
        scope3d_push(&hist3d, raw, W);
    }
    if (!s->have_data) {
        s->have_data = 1;
        lv_obj_add_flag(s->note, LV_OBJ_FLAG_HIDDEN);
    }
    hold_peaks(s);
    draw_spectrum(s);
    /* the waterfall one line down, the new line on top: every row the
     * buffer has, so a taller waterfall later shows its history. Slower
     * (SCOPE SET), a row is the highest of its lines: nothing short is lost */
    for (int x = 0; x < W; x++)
        if (!s->wf_lines || raw[x] > s->wf_line[x])
            s->wf_line[x] = raw[x];
    if (++s->wf_lines < scope_look_every(&s->look))
        return;
    s->wf_lines = 0;
    memmove(&wf_px[W], wf_px, sizeof wf_px - W * sizeof wf_px[0]);
    for (int x = 0; x < W; x++)
        wf_px[x] = s->lut[s->wf_line[x]];
    lv_obj_invalidate(s->wf);
}

void ui_scope_clear(lv_obj_t *o, const char *note)
{
    struct scope *s = lv_obj_get_user_data(o);

    s->have_data = 0;
    s->wf_lines = 0;
    memset(s->peak, 0, sizeof s->peak);
    memset(s->hold, 0, sizeof s->hold);
    scope3d_clear(&hist3d);
    for (int i = 0; i < W * MAXR; i++)
        wf_px[i] = s->lut[0];
    lv_obj_invalidate(s->wf);
    draw_spectrum(s);
    lv_label_set_text(s->note, note ? note : tr(STR_SCOPE_NO_SCOPE_DATA));
    lv_obj_remove_flag(s->note, LV_OBJ_FLAG_HIDDEN);
    place_spots(s);
}

lv_obj_t *ui_scope_middle(lv_obj_t *scope)
{
    struct scope *s = lv_obj_get_user_data(scope);

    return s->middle;
}

void ui_scope_show_title(lv_obj_t *scope, bool on)
{
    struct scope *s = lv_obj_get_user_data(scope);

    if (on == lv_obj_has_flag(s->title, LV_OBJ_FLAG_HIDDEN)) {
        if (on)
            lv_obj_remove_flag(s->title, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(s->title, LV_OBJ_FLAG_HIDDEN);
    }
}
