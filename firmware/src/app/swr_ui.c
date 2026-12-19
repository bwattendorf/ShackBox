/* The SWR page: see swr_ui.h. It reads the backend; START asks for the
 * antenna sweep (sweep_tx.h, locked until its bench check) and STOP ends
 * it; STEP and BAR are locked and call nothing but a note. */
#include "lib.h"
#include "gen_tx.h"
#include "settings.h"
#include "sweep_tx.h"
#include "tx_guard.h"
#include "menu_ui.h"
#include "meters.h"
#include "popup.h"
#include "radio.h"
#include "radio_ui.h"
#include "theme.h"
#include "swr_ui.h"
#include "lang.h"

#define COL_X   (LV_HOR_RES - 10 - UI_POPUP_RETURN_W)
#define G_X     44                      /* the graph */
#define G_W     324
#define G_H     100
#define MARK    7                       /* the last transmission's mark */
#define LOCKED  "locked: bench check first"
#define DOT     5                       /* a sweep step's mark */

static struct {
    lv_obj_t *root, *head, *swr, *po, *mark, *lo, *hi, *none;
    int g_y;
    int last_shown, mark_x, mark_y;
    uint32_t hz_shown, lo_shown, hi_shown;
    char swr_text[24], po_text[32], none_text[40];
    void (*exit)(void);
    /* the antenna sweep */
    lv_obj_t *start, *start_l, *locked_l, *sw_line, *sw_sum, *min_mark;
    lv_obj_t *dot[SWEEP_POINTS_MAX];
    int16_t dot_x[SWEEP_POINTS_MAX], dot_y[SWEEP_POINTS_MAX];
    uint8_t dot_m[SWEEP_POINTS_MAX];
    int sw_shown, min_x, min_y;
    char line_text[80], sum_text[80];
} s;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (s.exit)
        s.exit();
}

/* STEP, BAR, START: the sweep transmits, so they only say why not */
static void on_locked(lv_event_t *e)
{
    (void)e;
    menu_ui_note(LOCKED);
}

/* START: the antenna sweep (sweep_tx.h), its refusals as a note; STOP
 * while it runs */
static void on_start(lv_event_t *e)
{
    struct settings st;
    char c[sizeof st.ft8_call + 1];
    int why;

    (void)e;
    if (sweep_running()) {
        sweep_stop();
        return;
    }
    settings_get(&st);
    memcpy(c, st.ft8_call, sizeof st.ft8_call);
    c[sizeof st.ft8_call] = 0;
    why = sweep_start(c);
    if (why == TXG_OK)
        return;
    menu_ui_note(why == SWEEP_NO_CALL ? tr(STR_SWR_SWEEP_NO_CALL)
                 : why == TXG_OUT_OF_BAND ? tr(STR_SWR_SWEEP_NOT_BAND)
                 : why == TXG_LOCKED && gen_tx_locked(GEN_TX_SWEEP) ? tr(STR_SWR_SWEEP_LOCKED_NOTE)
                 : tx_guard_why_text(why));
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int locked)
{
    lv_obj_t *k = ui_box(s.root, x, y, w, h);

    ui_tile_style(k, locked ? UI_TILE_OFF : UI_TILE_NORMAL);
    if (!locked)
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

/* a line across the graph at SWR @name, position @pos on stock's scale */
static void grid(int pos, const char *name)
{
    int y = s.g_y + G_H - pos * G_H / METERS_FULL;
    lv_obj_t *l = ui_box(s.root, G_X, y, G_W, 1);

    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(pos ? UI_EDGE_DIM : UI_EDGE), 0);
    l = ui_text(s.root, &ui_font_semi_12, pos >= 333 ? UI_RED : UI_DIM, name);
    lv_obj_set_pos(l, 8, y - 7);
}

void swr_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[3] = { STR_SWR_STEP, STR_SWR_BAR, STR_SWR_START };
    lv_obj_t *k, *l;

    s.root = root;
    s.exit = exit;
    s.g_y = top + 72;
    s.last_shown = -1;
    s.hz_shown = s.lo_shown = s.hi_shown = 0xFFFFFFFFu;
    s.mark_x = s.mark_y = -1;
    s.swr_text[0] = s.po_text[0] = s.none_text[0] = 0;

    s.head = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(s.head, 10, top + 6);
    s.swr = ui_text(root, &ui_font_bold_28, UI_FG, "");
    lv_obj_set_pos(s.swr, 10, top + 26);
    s.po = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(s.po, 170, top + 36);

    /* the graph: SWR up stock's scale (ui/meter.c), the band across */
    l = ui_box(root, G_X, s.g_y, 1, G_H + 1);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(UI_EDGE), 0);
    grid(0, "1");
    grid(200, "1.5");
    grid(333, "2");
    grid(500, "3");
    grid(METERS_FULL, tr(STR_SWR_INF));
    s.lo = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(s.lo, G_X, s.g_y + G_H + 3);
    s.hi = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(s.hi, LV_ALIGN_TOP_RIGHT, -(LV_HOR_RES - G_X - G_W), s.g_y + G_H + 3);
    s.none = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_align(s.none, LV_ALIGN_TOP_MID, G_X + G_W / 2 - LV_HOR_RES / 2, s.g_y + G_H / 2 - 30);
    s.mark = ui_box(root, 0, 0, MARK, MARK);
    lv_obj_set_style_bg_opa(s.mark, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s.mark, ui_c(UI_AMBER), 0);
    lv_obj_set_style_radius(s.mark, MARK / 2, 0);
    lv_obj_add_flag(s.mark, LV_OBJ_FLAG_HIDDEN);
    /* the antenna sweep: a dot a step, red at the top over 5:1; the
       lowest ringed; its state and what it found under the graph */
    for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
        s.dot[i] = ui_box(root, 0, 0, DOT, DOT);
        lv_obj_set_style_bg_opa(s.dot[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s.dot[i], DOT / 2, 0);
        lv_obj_add_flag(s.dot[i], LV_OBJ_FLAG_HIDDEN);
        s.dot_x[i] = s.dot_y[i] = -1;
        s.dot_m[i] = 0xFF;
    }
    s.min_mark = ui_box(root, 0, 0, MARK + 4, MARK + 4);
    lv_obj_set_style_bg_opa(s.min_mark, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s.min_mark, 2, 0);
    lv_obj_set_style_border_color(s.min_mark, ui_c(UI_AMBER), 0);
    lv_obj_set_style_radius(s.min_mark, (MARK + 4) / 2, 0);
    lv_obj_add_flag(s.min_mark, LV_OBJ_FLAG_HIDDEN);
    s.min_x = s.min_y = -1;
    s.sw_shown = -1;
    s.line_text[0] = s.sum_text[0] = 0;
    s.sw_line = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_set_pos(s.sw_line, 10, s.g_y + G_H + 20);
    s.sw_sum = ui_text(root, &ui_font_semi_12, UI_FG, "");
    lv_obj_set_pos(s.sw_sum, 10, s.g_y + G_H + 36);

    /* the keys: STEP and BAR locked; START the sweep (locked until its
       bench check: then it says so), STOP while it runs */
    for (int i = 0; i < 3; i++) {
        int sweep = i == 2;

        k = key(COL_X, top + 6 + i * 42, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, sweep ? on_start : on_locked,
                !sweep || gen_tx_locked(GEN_TX_SWEEP));
        l = ui_text(k, &ui_font_bold_16, sweep && !gen_tx_locked(GEN_TX_SWEEP) ? UI_FG : UI_FAINT, tr_id(names[i]));
        lv_obj_center(l);
        if (sweep) {
            s.start = k;
            s.start_l = l;
        }
    }
    s.locked_l = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_SWR_LOCKED_BENCH_CHECK_FIRST));
    lv_obj_set_pos(s.locked_l, COL_X + 4, top + 132);
    if (!gen_tx_locked(GEN_TX_SWEEP))
        lv_obj_add_flag(s.locked_l, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(root);
    k = key(COL_X, lv_obj_get_height(root) - UI_POPUP_RETURN_H - 4, UI_POPUP_RETURN_W,
            UI_POPUP_RETURN_H, on_return, 0);
    ui_return_icon(k);
    swr_ui_update();
}

void swr_ui_closed(void)
{
    s.root = 0;
    sweep_stop();                       /* the page closing ends a sweep */
}

static void set_text(lv_obj_t *l, char *shown, int size, const char *text)
{
    if (strcmp(text, shown)) {
        format(shown, size, "%s", text);
        lv_label_set_text(l, text);
    }
}

/* "145.5000" */
static void mhz(char *t, int size, uint32_t hz)
{
    format(t, size, "%lu.%04lu", (unsigned long)(hz / 1000000), (unsigned long)(hz / 100 % 10000));
}

/* the antenna sweep's text for how it ended */
static const char *end_text(char *t, int size)
{
    switch (sweep_end()) {
    case SWEEP_END_DONE:    return tr(STR_SWR_SWEEP_DONE);
    case SWEEP_END_STOPPED: return tr(STR_SWR_END_STOPPED);
    case SWEEP_END_TX_OFF:  return tr(STR_SWR_END_TX_OFF);
    case SWEEP_END_LOCKED:  return tr(STR_SWR_END_LOCKED);
    case SWEEP_END_REFUSED:
        format(t, size, tr(STR_SWR_END_REFUSED), tx_guard_why_text(sweep_guard_why()));
        return t;
    case SWEEP_END_CUT:     return tr(STR_SWR_END_CUT);
    case SWEEP_END_FAULT:   return tr(STR_SWR_END_FAULT);
    case SWEEP_END_NO_CAL:  return tr(STR_SWR_END_NO_CAL);
    case SWEEP_END_LOW:     return tr(STR_SWR_END_LOW);
    case SWEEP_END_TUNE:    return tr(STR_SWR_END_TUNE);
    case SWEEP_END_BUSY:    return tr(STR_SWR_END_BUSY);
    case SWEEP_END_ID:      return tr(STR_SWR_END_ID);
    case SWEEP_END_NO_ID:   return tr(STR_SWR_END_NO_ID);
    }
    return "";
}

/* the sweep's dots, its line and its summary; 1 if a sweep is shown
 * (its steps across the graph instead of the band's edges) */
static int sweep_update(void)
{
    int n = sweep_count(), running = sweep_running();
    uint32_t lo = n ? sweep_point(0)->hz : 0, hi = n ? sweep_point(n - 1)->hz : 0;
    char t[80], a[16], b[16], c[48];
    struct sweep_point p[SWEEP_POINTS_MAX];
    struct sweep_summary sum;
    int mx = -1, my = -1;

    if (running != s.sw_shown) {
        s.sw_shown = running;
        lv_label_set_text(s.start_l, tr_id(running ? STR_SWR_STOP : STR_SWR_START));
    }
    for (int i = 0; i < n && i < SWEEP_POINTS_MAX; i++)
        p[i] = *sweep_point(i);
    for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
        int x = -1, y = -1, m = i < n ? p[i].mark : SWEEP_MARK_NONE;

        if (m == SWEEP_MARK_OK || m == SWEEP_MARK_UNSTEADY || m == SWEEP_MARK_OVER5) {
            x = meters_graph_x(p[i].hz, lo, hi, G_W);
            y = s.g_y + G_H - (m == SWEEP_MARK_OVER5 ? METERS_FULL
                               : meters_swr_pos(tx_guard_gamma_of(p[i].swr_x10))) * G_H / METERS_FULL;
        }
        if (x == s.dot_x[i] && y == s.dot_y[i] && m == s.dot_m[i])
            continue;
        s.dot_x[i] = (int16_t)x;
        s.dot_y[i] = (int16_t)y;
        s.dot_m[i] = (uint8_t)m;
        if (x < 0) {
            lv_obj_add_flag(s.dot[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_set_style_bg_color(s.dot[i], ui_c(m == SWEEP_MARK_OVER5 ? UI_RED : m == SWEEP_MARK_OK ? UI_FG : UI_DIM), 0);
        lv_obj_set_pos(s.dot[i], G_X + x - DOT / 2, y - DOT / 2);
        lv_obj_remove_flag(s.dot[i], LV_OBJ_FLAG_HIDDEN);
    }
    /* its state */
    if (gen_tx_locked(GEN_TX_SWEEP) && !running)
        format(t, sizeof t, "%s", tr(STR_SWR_SWEEP_LOCKED));
    else if (running)
        format(t, sizeof t, tr(STR_SWR_SWEEPING), sweep_done() + (sweep_done() < n), n);
    else if (sweep_end() != SWEEP_END_NONE)
        format(t, sizeof t, "%s", end_text(c, sizeof c));
    else
        format(t, sizeof t, "%s", tr(STR_SWR_SWEEP_READY));
    if (strcmp(t, s.line_text)) {
        format(s.line_text, sizeof s.line_text, "%s", t);
        lv_label_set_text(s.sw_line, t);
    }
    /* what it found: the lowest, the 2:1 bandwidth, the steps over 5:1 */
    t[0] = 0;
    if (n && sweep_summarize(p, n, &sum) == 0) {
        meters_swr_text(a, sizeof a, sum.min_swr_x10);
        mhz(b, sizeof b, sum.min_hz);
        format(t, sizeof t, tr(STR_SWR_SWEEP_MIN), a, b);
        if (sum.bw2_hi > sum.bw2_lo || sum.bw2_lo)
            format(c, sizeof c, tr(STR_SWR_SWEEP_BW2), sum.bw2_lo_clip || sum.bw2_hi_clip ? ">" : "",
                   (int)((sum.bw2_hi - sum.bw2_lo) / 1000));
        else
            format(c, sizeof c, "%s", tr(STR_SWR_SWEEP_BW2_NONE));
        format(t + strlen(t), sizeof t - strlen(t), "   %s", c);
        if (sum.over5) {
            format(c, sizeof c, tr(STR_SWR_SWEEP_OVER5), sum.over5);
            format(t + strlen(t), sizeof t - strlen(t), "   %s", c);
        }
        mx = meters_graph_x(sum.min_hz, lo, hi, G_W);
        if (mx >= 0)
            my = s.g_y + G_H - meters_swr_pos(tx_guard_gamma_of(sum.min_swr_x10)) * G_H / METERS_FULL;
    } else if (n && sweep_summarize(p, n, &sum) < 0 && sum.over5) {
        format(t, sizeof t, tr(STR_SWR_SWEEP_OVER5), sum.over5);
    }
    if (strcmp(t, s.sum_text)) {
        format(s.sum_text, sizeof s.sum_text, "%s", t);
        lv_label_set_text(s.sw_sum, t);
    }
    if (mx != s.min_x || my != s.min_y) {
        s.min_x = mx;
        s.min_y = my;
        if (mx < 0 || my < 0) {
            lv_obj_add_flag(s.min_mark, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_pos(s.min_mark, G_X + mx - (MARK + 4) / 2, my - (MARK + 4) / 2);
            lv_obj_remove_flag(s.min_mark, LV_OBJ_FLAG_HIDDEN);
        }
    }
    return n > 0;
}

void swr_ui_update(void)
{
    char t[48], f[16], v[16];
    int on = radio_tx.on != 0;
    int band = on ? radio.band : radio_tx.band;
    uint32_t hz = on ? radio.hz : radio_tx.hz, lo = 0, hi = 0;
    int forl = radio_tx.now[0], g = radio_tx_gamma(band, forl, radio_tx.now[1]);
    enum meters_last last = meters_last(on, hz, forl, g);
    int x = -1, y = -1;

    int swept;

    if (!s.root)
        return;
    swept = sweep_update();
    if ((int)last != s.last_shown || hz != s.hz_shown) {
        s.last_shown = (int)last;
        s.hz_shown = hz;
        mhz(f, sizeof f, hz);
        if (last == METERS_LAST_NONE)
            format(t, sizeof t, tr(STR_SWR_NO_TRANSMISSION_SINCE_POWE));
        else
            format(t, sizeof t, "%s  %s MHz", on ? tr(STR_SWR_TRANSMITTING_LIVE) : tr(STR_SWR_LAST_TRANSMISSION), f);
        lv_label_set_text(s.head, t);
        lv_obj_set_style_text_color(s.head, ui_c(on ? UI_RED : UI_DIM), 0);
    }

    /* its SWR and power, from the same readings */
    switch (last) {
    case METERS_LAST_NONE:
        set_text(s.swr, s.swr_text, sizeof s.swr_text, tr(STR_SWR_SWR));
        set_text(s.po, s.po_text, sizeof s.po_text, tr(STR_SWR_NOTHING_MEASURED_YET));
        break;
    case METERS_LAST_NOCAL:
        set_text(s.swr, s.swr_text, sizeof s.swr_text, tr(STR_SWR_SWR));
        set_text(s.po, s.po_text, sizeof s.po_text, tr(STR_SWR_NO_SWR_CALIBRATION_THERE));
        break;
    case METERS_LAST_LOW:
        set_text(s.swr, s.swr_text, sizeof s.swr_text, tr(STR_SWR_SWR));
        set_text(s.po, s.po_text, sizeof s.po_text, tr(STR_SWR_TOO_LITTLE_POWER_AT));
        break;
    default:
        format(t, sizeof t, tr(STR_SWR_SWR_2), meters_swr_text(v, sizeof v, radio_tx_swr_x10(g)));
        set_text(s.swr, s.swr_text, sizeof s.swr_text, forl > METERS_FORL_MIN || !on ? t : tr(STR_SWR_SWR));
        format(t, sizeof t, tr(STR_SWR_PO), meters_milli_text(v, sizeof v, radio_tx_po_mw(band, forl), 2, "W"),
               on ? tr(STR_SWR_NOW) : tr(STR_SWR_AT_ITS_END));
        set_text(s.po, s.po_text, sizeof s.po_text, t);
        break;
    }

    /* the graph: the sweep's steps, else the band the radio is on now */
    if (swept) {
        lo = sweep_point(0)->hz;
        hi = sweep_point(sweep_count() - 1)->hz;
    } else if (!radio_ui_band_edges(radio_want_hz ? radio_want_hz : radio.hz, &lo, &hi)) {
        lo = hi = 0;
    }
    if (lo != s.lo_shown || hi != s.hi_shown) {
        s.lo_shown = lo;
        s.hi_shown = hi;
        mhz(f, sizeof f, lo);
        lv_label_set_text(s.lo, hi ? f : "");
        mhz(f, sizeof f, hi);
        lv_label_set_text(s.hi, hi ? f : "");
    }
    if (!swept && (last == METERS_LAST_OK || last == METERS_LAST_LIVE) && g >= 0 && forl > METERS_FORL_MIN) {
        x = meters_graph_x(hz, lo, hi, G_W);
        if (x >= 0)
            y = s.g_y + G_H - meters_swr_pos(g) * G_H / METERS_FULL;
    }
    set_text(s.none, s.none_text, sizeof s.none_text,
             swept ? ""
             : !hi ? tr(STR_SWR_GENE_NO_BAND_HERE)
             : (last == METERS_LAST_OK || last == METERS_LAST_LIVE) && x < 0 ? tr(STR_SWR_NOT_ON_THIS_BAND)
             : "");
    if (x != s.mark_x || y != s.mark_y) {
        s.mark_x = x;
        s.mark_y = y;
        if (x < 0)
            lv_obj_add_flag(s.mark, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_set_pos(s.mark, G_X + x - MARK / 2, y - MARK / 2);
            lv_obj_remove_flag(s.mark, LV_OBJ_FLAG_HIDDEN);
        }
    }
}
