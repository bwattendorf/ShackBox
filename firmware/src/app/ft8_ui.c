/* The FT8 page: see ft8_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "audio_spec.h"
#include "dig_cfg2.h"
#include "mode_cfg.h"
#include "ft8_slot.h"
#include "ft8_rx.h"
#include "ft8_tx.h"
#include "ft8_ui.h"
#include "ft8_view.h"
#include "gps.h"
#include "maiden.h"
#include "menu_ui.h"
#include "morse_play.h"
#include "page_mem.h"
#include "popup.h"
#include "needed.h"
#include "needed_who.h"
#include "qso_log.h"
#include "qso_entry.h"
#include "qso_needed.h"
#include "qso_time.h"
#include "shackbox_ft8q.h"
#include "radio.h"
#include "radio_ui.h"
#include "settings.h"
#include "stn_touch.h"
#include "theme.h"
#include "lang.h"

#define ROWS    8                       /* the most rows: the waterfall hidden */
#define ROWS_WF 7                       /* with it */
#define ROW_H   22
#define BAR_TAP 14                      /* the waterfall hidden: the bar to bring it back */
/* a tap on the waterfall: the nearest decode this near. 60 Hz (8 pixels)
 * missed most taps on the radio, between the signals [HW, 2026-12-15] */
#define PICK_HZ 250
#define KEYS_X  (LV_HOR_RES - 70)
#define BINS    96                      /* 0 to 3 kHz, 31.25 Hz each */
#define BIN_W   4
#define WF_X    10
#define WF_W    (BINS * BIN_W)
#define WF_H    36
#define WF_MS   100                     /* a row this often */
#define SEL_BG  UI_SELECT                /* the row picked, as MEMORY's */
#define ME_BG   0x8C2226                /* a row with our call in it: red */
#define CQ_BG   0x1B4A2B                /* a CQ: green */
#define KM_W    50                      /* the km, right of the message */
/* over the waterfall: the RX and TX brackets, the last slot's calls */
#define EDGE    2                       /* a bracket's sides, outside the signal's 50 Hz */
#define LABELS  16                      /* calls drawn, at most */
#define LAB_IN  32                      /* of the last slot's decodes, the newest this many */
#define LAB_H   13                      /* a row of calls; two of them */
#define LAB_SLOP 2                      /* a touch this far beside a call is on it (rows 3 apart) */
#define LAB_OLD 45                      /* s: older than the slot before last, gone */
#define LAB_OLD_JT65 125                /* JT65: decoded 52 s in, kept until the next minute's are */
/* the slot bar, under the rows: E/O, the 15 s, the countdown, the decodes, GPS */
#define SB_PAR_X   6
#define SB_TRACK_X 26
#define SB_TRACK_W 72
#define SB_INFO_X  104
#define SB_SYNC_X  172
#define SB_DECODE  0x8A94A4             /* the bar while decoding: grey */
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define WF_BYTES (WF_H * WF_W * sizeof(uint16_t))

/* the waterfall's pixels, from the heap while the page is open (page_mem.h);
 * 0 closed, or refused (the page goes on without them: a note in their place) */
static uint16_t *wf_px;
static uint16_t palette[256];
static int wf_hidden;                 /* a tap on the waterfall hides it, more rows; kept */

static struct {
    lv_obj_t *root, *row[ROWS], *time[ROWS], *snr[ROWS], *call[ROWS], *msg[ROWS], *km[ROWS];
    lv_obj_t *status, *tx_status, *freq, *mode, *wf, *mark, *scale[4], *bar, *scale_tap, *mode_key;
    lv_obj_t *over, *rx, *lab[LABELS];  /* over the waterfall: the brackets, the calls */
    lv_obj_t *sb_par, *sb_par_t, *sb_track, *sb_fill, *sb_info, *sb_sync;   /* the slot bar */
    int top;
    void (*exit)(void);
    uint32_t seq_shown;
    uint32_t marks_shown;               /* needed_gen() the rows' marks are of */
    uint32_t alerted;                   /* the decodes the needed alert has judged */
    uint32_t sel;                       /* the decode picked (its number); 0: none */
    int sel_shown, mark_shown;
    uint32_t lab_slot;                  /* the calls' slot (UTC s of the day); 0xFFFFFFFF none */
    uint32_t hz_shown;
    int mode_shown, page_mode_shown;
    TickType_t wf_at;
    int32_t floor10;                    /* the noise's level, tenths of a dB, 0 not yet */
    char status_shown[64], tx_shown[64], info_shown[24];
    int problem_shown, par_shown, fill_shown, colour_shown;
    int held;                           /* a row held (its station): its release is no touch */
} f;

/* the calls over the waterfall as labels() placed them (ft8_labels):
 * decode number, place and row (-1 not shown), for a tap on one */
#define LAB_N (LAB_IN + 1)              /* the last slot's, and the one picked from before */
static struct {
    char call[LAB_N][FT8_CALL_MAX + 1];
    int cx[LAB_N], w[LAB_N], rank[LAB_N], x[LAB_N], lane[LAB_N], kind[LAB_N];
    uint32_t num[LAB_N];
    int n;
} lab;

static uint32_t tuned_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static int rows(void)
{
    return wf_hidden ? ROWS : ROWS_WF;
}

/* row @r's decode number (newest first), 0 none */
static uint32_t row_seq(int r)
{
    uint32_t seq = ft8_rx_seq();

    return seq > (uint32_t)r ? seq - (uint32_t)r : 0;
}

/* the page's mode's name */
static const char *mode_name(int m)
{
    return m == FT8_M_FT4 ? tr(STR_FT8_FT4) : m == FT8_M_JT65 ? tr(STR_FT8_JT65) : tr(STR_FT8_FT8);
}

static void on_tune(lv_event_t *e)
{
    int m = ft8_rx_mode(), n;
    const uint32_t *tab = ft8_dials(m, &n);
    /* outside the bands: 40 m, the busiest at night */
    uint32_t lo, hi, hz = m == FT8_M_FT4 ? 7047500 : m == FT8_M_JT65 ? 7076000 : 7074000;
    char t[40];

    (void)e;
    if (radio_ui_band_edges(tuned_hz(), &lo, &hi))
        for (int i = 0; i < n; i++)
            if (tab[i] >= lo && tab[i] <= hi)
                hz = tab[i];
    if (!radio_can_tune(hz) || !radio_mode_ok(RADIO_USB, hz)) {
        menu_ui_note(m == FT8_M_FT4 ? tr(STR_FT8_FT4_CAN_T_TUNE) : m == FT8_M_JT65 ? tr(STR_FT8_JT65_CAN_T_TUNE)
                     : tr(STR_FT8_FT8_CAN_T_TUNE));
        return;
    }
    radio_request(hz, RADIO_USB);
    lv_snprintf(t, sizeof t, tr(STR_FT8_MHZ_USB), mode_name(m), (unsigned long)(hz / 1000000),
                (unsigned long)(hz / 100 % 10000));
    menu_ui_note(t);
}

_Static_assert(DIG_CFG2_FT8_OFF == FT8_TX_HZ_DEF, "dig_cfg2's FT8 offset default is ft8_tx's");
_Static_assert(DIG_CFG2_FT8_MODES == FT8_MODES, "dig_cfg2 keeps every FT8 page mode");

/* the TX offset and the page's mode as saved (dig_cfg2.h), put back once
 * a start, when the page first opens: until then FT8 in Background runs
 * FT8, as it always did. Only the offset and the mode: nothing starts or
 * transmits from them */
static int cfg_restored;

static void cfg_restore(void)
{
    struct dig_cfg2 c;

    if (cfg_restored)
        return;
    cfg_restored = 1;
    dig_cfg2_load(&c);
    ft8_tx_set_offset(c.ft8.offset);
    ft8_rx_set_mode(c.ft8.mode);
    {
        struct mode_cfg m;

        mode_cfg_load(&m);
        ft8_tx_set_slot(m.ft8_slot);
        ft8_tx_set_tries(m.ft8_tries);
    }
}

/* the offset (the page's or the console's "ft8 offset") and the mode now,
 * into the settings */
static void cfg_save(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    c.ft8.offset = ft8_tx_offset();
    c.ft8.mode = ft8_rx_mode();
    dig_cfg2_store(&c);
}

/* the key: FT8, FT4, JT65 in turn, from the next period. A contact stops:
   its timing is not the next mode's */
static void on_mode(lv_event_t *e)
{
    int m = ft8_rx_mode();

    (void)e;
    ft8_tx_stop();
    m = m == FT8_M_FT8 ? FT8_M_FT4 : m == FT8_M_FT4 ? FT8_M_JT65 : FT8_M_FT8;
    ft8_rx_set_mode(m);
    cfg_save();
    menu_ui_note(m == FT8_M_FT4 ? tr(STR_FT8_FT4_7_5_S) : m == FT8_M_JT65 ? tr(STR_FT8_JT65_60_S) : tr(STR_FT8_FT8));
}

static void on_cq(lv_event_t *e)
{
    (void)e;
    ft8_tx_cq();                        /* in the page's mode */
}

static void reply(void)
{
    struct ft8_line l;

    if (!f.sel || ft8_rx_line(f.sel - 1, &l)) {
        menu_ui_note(tr(STR_FT8_FT8_PICK_A_CALL));
        return;
    }
    ft8_tx_answer(&l);
}

static void on_reply(lv_event_t *e)
{
    (void)e;
    reply();
}

static void on_stop(lv_event_t *e)
{
    (void)e;
    ft8_tx_stop();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (f.exit)
        f.exit();
}

static void on_row(lv_event_t *e)
{
    uint32_t s = row_seq((int)(intptr_t)lv_event_get_user_data(e));

    if (f.held) {                       /* the release of a row held: the station page had it */
        f.held = 0;
        return;
    }
    if (s && s == f.sel)
        reply();                        /* a second touch: answer it */
    else if (s)
        f.sel = s;
}

/* a row pressed: not held yet */
static void on_row_down(lv_event_t *e)
{
    (void)e;
    f.held = 0;
}

/* a row held: the station page for who sent it (stn_touch.h). Its release
 * then picks nothing and answers nothing (on_row) */
static int pick_row(intptr_t r, struct stn_open *o)
{
    uint32_t s = row_seq((int)r);
    static const char *const modes[FT8_MODES] = { "FT8", "FT4", "JT65" };
    struct ft8_line l;

    f.held = 1;
    if (!s || ft8_rx_line(s - 1, &l) || ft8_sender(l.text, o->q.call, sizeof o->q.call))
        return 0;
    o->h.have = o->h.has_snr = 1;
    o->h.snr = l.snr_db;
    o->h.hz = l.dial_hz ? l.dial_hz + l.hz : 0;
    o->h.ago_s = stn_slot_ago(l.slot_s);
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", l.mode < FT8_MODES ? modes[l.mode] : "");
    return 1;
}

static void layout(void);

/* our locator for the distances: the GPS's (6 characters) with a fix,
 * else SET > My Station's (@s: 4); "" none */
static void my_grid(const struct settings *s, char *g)
{
    gps_grid(g);
    if (g[0])
        return;
    memcpy(g, s->ft8_grid, sizeof s->ft8_grid);
    g[sizeof s->ft8_grid - 1] = 0;
}

/* worked before: the one whole-radio logbook's read side (qso_log.h): ask
 * once, then the answer comes from CALLS.IDX through the card's own task, so
 * the gui never waits. A call worked on this band and mode class is drawn
 * dim. FT8/FT4/JT65 are all the data mode class. */
static int worked_before(const char *call)
{
    int band = sbx_logj_band_id(tuned_hz());
    int cls = sbx_logj_mode_class("FT8", 0);

    qso_worked_ask(call, band, cls);
    return qso_worked_answer(call, band, cls) == QSO_WB_WORKED;
}

/* held on the waterfall: hidden; a tap on the bar left: shown again */
static void on_wf_toggle(lv_event_t *e)
{
    (void)e;
    wf_hidden = !wf_hidden;
    layout();
    f.seq_shown = ft8_rx_seq() + 1;     /* the rows drawn again */
}

/* the audio Hz under the touch on @o (the waterfall, or its scale) */
static int touched_hz(lv_obj_t *o)
{
    lv_point_t p;
    lv_area_t a;

    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(o, &a);
    return (int)(p.x - a.x1) * 3000 / WF_W;
}

/* a tap on the waterfall: on a call drawn over it, that decode picked
 * (as a touch on its row); elsewhere the decode there (of those shown,
 * the one whose 50 Hz is nearest, within PICK_HZ; the newest of equals) */
static void on_wf_pick(lv_event_t *e)
{
    int hz = touched_hz(f.wf), best = PICK_HZ + 1, k;
    uint32_t pick = 0;
    lv_point_t p;
    lv_area_t a;

    (void)e;
    /* on a call over it: that decode, as a touch on its row */
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(f.wf, &a);
    k = ft8_label_at(lab.n, lab.x, lab.w, lab.lane, LAB_H, LAB_SLOP, p.x - a.x1, p.y - a.y1);
    if (k >= 0) {
        if (ft8_rx_seq() - lab.num[k] < (uint32_t)rows()) {
            f.sel = lab.num[k];
        } else {
            char t[40];

            lv_snprintf(t, sizeof t, tr(STR_FT8_FT8_IS_OFF_THE), lab.call[k]);
            menu_ui_note(t);
        }
        return;
    }
    for (int r = 0; r < rows(); r++) {
        struct ft8_line l;
        uint32_t s = row_seq(r);
        int d;

        if (!s || ft8_rx_line(s - 1, &l))
            continue;
        d = hz - (l.hz + 25);           /* its middle: the 8 tones span 50 Hz */
        d = d < 0 ? -d : d;
        if (d < best) {
            best = d;
            pick = s;
        }
    }
    if (pick)
        f.sel = pick;
    else
        menu_ui_note(tr(STR_FT8_FT8_NO_DECODE_THERE));
}

/* a tap on the waterfall's scale: the TX offset there */
static void on_scale(lv_event_t *e)
{
    char t[32];

    (void)e;
    ft8_tx_set_offset(touched_hz(lv_event_get_target_obj(e)));
    cfg_save();
    lv_snprintf(t, sizeof t, tr(STR_FT8_FT8_TX_AT_HZ), ft8_tx_offset());
    menu_ui_note(t);
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, uint32_t color)
{
    lv_obj_t *k = ui_box(f.root, KEYS_X, y, 64, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_bold_16, color, name));
    return k;
}

/* a bracket over the waterfall, sides and foot in @colour, placed later */
static lv_obj_t *bracket(uint32_t colour)
{
    lv_obj_t *b = ui_box(f.over, 0, 0, 2 * EDGE + 6, WF_H);

    lv_obj_set_style_border_width(b, EDGE, 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(b, ui_c(colour), 0);
    return b;
}

/* the bracket @b round the signal at @hz */
static void bracket_at(lv_obj_t *b, int hz)
{
    int x, w;

    ft8_bracket(hz, WF_W, EDGE, &x, &w);
    lv_obj_set_pos(b, x, 0);
    lv_obj_set_width(b, w);
}

/* decode @i (its number) as label @n of labels(), 0; -1 no call in it */
static int label_add(uint32_t i, uint32_t picked, const char *me, int n, const struct ft8_line *l)
{
    if (ft8_sender(l->text, lab.call[n], sizeof lab.call[n]))
        return -1;
    lab.kind[n] = ft8_kind(l->text, me);
    lab.num[n] = i;
    lab.cx[n] = ft8_hz_x(l->hz + FT8_SIG_HZ / 2, WF_W);
    lab.w[n] = lv_text_get_width(lab.call[n], strlen(lab.call[n]), &ui_font_semi_12, 0) + 2;
    lab.rank[n] = ft8_label_rank(i == picked, lab.kind[n], (int)(ft8_rx_seq() - i));
    return 0;
}

/* the calls of the last slot's decodes over the waterfall, each at its
 * signal, and the one picked (@picked) from the slot before too; where
 * they would overlap, two rows, then the others left out: the one picked
 * first (teal), then those with our call @me in them (red), then the
 * CQs (green), then the rest, the newest first in each */
static void labels(uint32_t picked, const char *me)
{
    uint32_t seq = ft8_rx_seq(), slot = 0xFFFFFFFFu;
    int n = 0, shown = 0, have_picked = 0;

    for (uint32_t i = seq; i > 0 && seq - i < LAB_IN; i--) {
        struct ft8_line l;

        if (ft8_rx_line(i - 1, &l) || (slot != 0xFFFFFFFFu && l.slot_s != slot))
            break;
        slot = l.slot_s;
        if (!label_add(i, picked, me, n, &l)) {
            have_picked |= i == picked;
            n++;
        }
    }
    if (picked && !have_picked && n < LAB_N) {
        struct ft8_line l;

        if (!ft8_rx_line(picked - 1, &l) && !label_add(picked, picked, me, n, &l))
            n++;
    }
    ft8_labels(n, lab.cx, lab.w, lab.rank, WF_W, 2, 3, lab.x, lab.lane);
    lab.n = n;
    for (int i = 0; i < n; i++)
        if (shown >= LABELS)
            lab.lane[i] = -1;           /* no object left for it */
        else if (lab.lane[i] >= 0)
            shown++;
    shown = 0;
    for (int i = 0; i < n; i++) {
        lv_obj_t *o = f.lab[shown];

        if (lab.lane[i] < 0)
            continue;
        lv_label_set_text(o, lab.call[i]);
        lv_obj_set_pos(o, lab.x[i], lab.lane[i] * LAB_H);
        lv_obj_set_style_text_color(o, ui_c(lab.num[i] == picked ? UI_FG : lab.kind[i] == FT8_ME ? UI_RED
                                            : lab.kind[i] == FT8_CQ ? UI_GREEN : UI_FG), 0);
        lv_obj_set_style_bg_color(o, lab.num[i] == picked ? ui_c(SEL_BG) : lv_color_black(), 0);
        lv_obj_set_style_bg_opa(o, lab.num[i] == picked ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        shown++;
    }
    for (int i = shown; i < LABELS; i++)
        lv_obj_add_flag(f.lab[i], LV_OBJ_FLAG_HIDDEN);
    f.lab_slot = n ? slot : 0xFFFFFFFFu;
}

/* the calls gone once their slot is old (decoding stopped) */
static void labels_age(void)
{
    int32_t utc = ft8_rx_utc_ms();

    if (f.lab_slot == 0xFFFFFFFFu)
        return;
    if (utc >= 0 && ((uint32_t)utc / 1000u + 86400u - f.lab_slot) % 86400u <=
                        (ft8_rx_mode() == FT8_M_JT65 ? LAB_OLD_JT65 : LAB_OLD))
        return;
    for (int i = 0; i < LABELS; i++)
        lv_obj_add_flag(f.lab[i], LV_OBJ_FLAG_HIDDEN);
    f.lab_slot = 0xFFFFFFFFu;
    lab.n = 0;
}

/* dark blue, blue, cyan, yellow, white */
static void make_palette(void)
{
    static const uint8_t stop[5][3] = { { 0, 0, 24 }, { 0, 40, 170 }, { 0, 200, 220 }, { 250, 220, 0 },
                                        { 255, 255, 255 } };

    for (int i = 0; i < 256; i++) {
        int s = i * 4 / 256, t = i * 4 % 256;
        const uint8_t *a = stop[s], *b = stop[s + 1];

        palette[i] = RGB565(a[0] + (b[0] - a[0]) * t / 256, a[1] + (b[1] - a[1]) * t / 256,
                            a[2] + (b[2] - a[2]) * t / 256);
    }
}

/* a new row on top of the waterfall, the others down one */
static void waterfall_row(void)
{
    static int16_t x[AUDIO_SPEC_N];
    int16_t db[BINS];
    int32_t sum = 0;

    ft8_rx_audio(x, AUDIO_SPEC_N);
    audio_spec(x, db, BINS);
    for (int k = 2; k < BINS; k++)      /* not the lowest two: DC and hum */
        sum += db[k];
    sum /= BINS - 2;                    /* this row's mean: the floor follows it slowly */
    f.floor10 = f.floor10 ? f.floor10 + (sum - f.floor10) / 8 : sum;
    if (!wf_px)
        return;
    memmove(wf_px + WF_W, wf_px, WF_BYTES - WF_W * sizeof wf_px[0]);
    for (int k = 0; k < BINS; k++) {
        int v = (db[k] - f.floor10 + 30) * 255 / 300;  /* 3 dB under the floor to 27 over */
        uint16_t c = palette[v < 0 ? 0 : v > 255 ? 255 : v];

        for (int i = 0; i < BIN_W; i++)
            wf_px[k * BIN_W + i] = c;
    }
    lv_obj_invalidate(f.wf);
}

/* the waterfall shown (and ROWS_WF rows under it) or only its bar (and ROWS) */
static void layout(void)
{
    int strip = wf_hidden ? BAR_TAP : 2 + WF_H + 14, y0 = f.top + strip;
    lv_obj_t *hide_wf[7] = { f.wf, f.over, f.scale[0], f.scale[1], f.scale[2], f.scale[3], f.scale_tap };

    for (int i = 0; i < 7; i++)
        if (wf_hidden)
            lv_obj_add_flag(hide_wf[i], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_clear_flag(hide_wf[i], LV_OBJ_FLAG_HIDDEN);
    if (wf_hidden)
        lv_obj_clear_flag(f.bar, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(f.bar, LV_OBJ_FLAG_HIDDEN);
    for (int r = 0; r < ROWS; r++) {
        lv_obj_set_y(f.row[r], y0 + r * ROW_H);
        if (r < rows())
            lv_obj_clear_flag(f.row[r], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(f.row[r], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_y(f.status, y0 + rows() * ROW_H + 2);
    lv_obj_set_y(f.sb_par, y0 + rows() * ROW_H + 2);
    lv_obj_set_y(f.sb_track, y0 + rows() * ROW_H + 6);
    lv_obj_set_y(f.sb_info, y0 + rows() * ROW_H + 2);
    lv_obj_set_y(f.sb_sync, y0 + rows() * ROW_H + 2);
    lv_obj_set_y(f.tx_status, y0 + rows() * ROW_H + 2);
    /* all of it drawn again: the rows moving left old pixels behind on the
     * radio (two rows over each other until the next decodes) [HW, 2026-12-15] */
    lv_obj_invalidate(f.root);
}

void ft8_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1 kHz", "2 kHz", "3 kHz" };
    int strip = 2 + WF_H + 14;          /* the waterfall and its scale */
    int rh = ROW_H, w = KEYS_X - 6;
    lv_obj_t *l;

    memset(&f, 0, sizeof f);
    lab.n = 0;
    cfg_restore();                      /* before anything reads the mode */
    f.root = root;
    f.exit = exit;
    f.seq_shown = ft8_rx_seq() + 1;     /* draw at once */
    f.alerted = ft8_rx_seq();           /* no alert for what was there before */
    f.mode_shown = -1;
    f.page_mode_shown = -1;
    f.sel_shown = -1;
    f.mark_shown = -1;
    f.lab_slot = 0xFFFFFFFFu;
    f.problem_shown = -1;
    f.par_shown = -2;
    f.fill_shown = -1;
    f.colour_shown = -1;
    if (!palette[255])
        make_palette();
    if (!wf_px)
        wf_px = page_mem_take(WF_BYTES, "FT8 waterfall");
    /* the frequency on the title's line, left of "FT8" */
    f.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(f.freq, 8, 2);
    f.mode = ui_text(root, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(f.mode, 92, 2);
    if (wf_px) {
        memset(wf_px, 0, WF_BYTES);
        f.wf = lv_canvas_create(root);
        lv_canvas_set_buffer(f.wf, wf_px, WF_W, WF_H, LV_COLOR_FORMAT_RGB565);
    } else {                            /* the place kept: its taps, the calls over it */
        f.wf = ui_box(root, 0, 0, WF_W, WF_H);
        lv_obj_center(ui_text(f.wf, &ui_font_semi_12, UI_RED, tr(STR_FT8_NOT_ENOUGH_MEMORY_FOR)));
    }
    lv_obj_set_pos(f.wf, WF_X, top + 2);
    lv_obj_add_flag(f.wf, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(f.wf, on_wf_pick, LV_EVENT_SHORT_CLICKED, 0);     /* a tap: who is there */
    lv_obj_add_event_cb(f.wf, on_wf_toggle, LV_EVENT_LONG_PRESSED, 0);    /* held: hidden */
    f.bar = ui_box(root, WF_X, top + 1, WF_W, BAR_TAP - 2);
    lv_obj_set_style_bg_opa(f.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.bar, ui_c(0x1C2A3A), 0);
    lv_obj_set_style_radius(f.bar, 3, 0);
    lv_obj_add_flag(f.bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(f.bar, on_wf_toggle, LV_EVENT_CLICKED, 0);
    lv_obj_set_ext_click_area(f.bar, 6);
    lv_obj_center(ui_text(f.bar, &ui_font_semi_12, UI_DIM, tr(STR_FT8_WATERFALL)));
    for (int i = 0; i < 4; i++) {       /* under it, each at its place: 0, 1, 2, 3 kHz */
        int x = WF_X + i * WF_W / 3, lw = lv_text_get_width(scale[i], strlen(scale[i]), &ui_font_semi_12, 0);

        l = ui_text(root, &ui_font_semi_12, UI_DIM, scale[i]);
        lv_obj_set_pos(l, i == 0 ? x : i == 3 ? x - lw : x - lw / 2, top + 2 + WF_H);
        f.scale[i] = l;
    }
    f.scale_tap = ui_box(root, WF_X, top + 2 + WF_H, WF_W, 14);   /* a tap: the TX offset */
    lv_obj_add_flag(f.scale_tap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(f.scale_tap, on_scale, LV_EVENT_CLICKED, 0);
    /* over the waterfall, none of it touched (the waterfall's taps go through) */
    f.over = ui_box(root, WF_X, top + 2, WF_W, WF_H);
    f.rx = bracket(UI_GREEN);           /* the decode picked */
    lv_obj_add_flag(f.rx, LV_OBJ_FLAG_HIDDEN);
    f.mark = bracket(UI_RED);           /* the TX offset */
    for (int i = 0; i < LABELS; i++) {
        l = ui_text(f.over, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_style_bg_color(l, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_50, 0);
        lv_obj_set_style_pad_hor(l, 1, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        f.lab[i] = l;
    }
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b = ui_box(root, 0, 0, w, rh);    /* placed by layout() */

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        lv_obj_add_event_cb(b, on_row_down, LV_EVENT_PRESSED, 0);
        stn_touch(b, STN_HOLD, pick_row, r);
        f.row[r] = b;
        f.time[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(f.time[r], LV_ALIGN_LEFT_MID, 6, 0);
        f.snr[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(f.snr[r], LV_ALIGN_RIGHT_MID, -(w - 70), 0);
        f.call[r] = ui_text(b, &ui_font_bold_16, UI_CYAN, "");    /* who sent it, left */
        lv_obj_align(f.call[r], LV_ALIGN_LEFT_MID, 78, 0);
        f.msg[r] = ui_text(b, &ui_font_semi_14, UI_FG, "");       /* the message, right */
        lv_obj_align(f.msg[r], LV_ALIGN_RIGHT_MID, -6, 0);
        f.km[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");       /* how far, at its end */
        lv_obj_align(f.km[r], LV_ALIGN_RIGHT_MID, -6, 0);
    }
    f.status = ui_text(root, &ui_font_semi_12, UI_AMBER, "");   /* why nothing is decoded */
    lv_obj_align(f.status, LV_ALIGN_TOP_LEFT, 8, top + strip + ROWS_WF * rh + 2);
    /* the slot bar in its place, when decoding can go: placed by layout() */
    f.sb_par = ui_box(root, SB_PAR_X, 0, 16, 15);
    lv_obj_set_style_bg_opa(f.sb_par, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.sb_par, ui_c(UI_EDGE), 0);
    lv_obj_set_style_radius(f.sb_par, 3, 0);
    f.sb_par_t = ui_text(f.sb_par, &ui_font_semi_12, UI_FG, "");
    lv_obj_center(f.sb_par_t);
    f.sb_track = ui_box(root, SB_TRACK_X, 0, SB_TRACK_W, 8);
    lv_obj_set_style_bg_opa(f.sb_track, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.sb_track, ui_c(UI_KEY), 0);
    lv_obj_set_style_border_width(f.sb_track, 1, 0);
    lv_obj_set_style_border_color(f.sb_track, ui_c(UI_EDGE), 0);
    lv_obj_set_style_radius(f.sb_track, 2, 0);
    f.sb_fill = ui_box(f.sb_track, 0, 0, 0, 8);
    lv_obj_set_style_bg_opa(f.sb_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(f.sb_fill, 2, 0);
    f.sb_info = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_x(f.sb_info, SB_INFO_X);
    f.sb_sync = ui_text(root, &ui_font_semi_12, UI_GREEN, tr(STR_FT8_GPS));   /* the slots timed by the GPS */
    lv_obj_set_x(f.sb_sync, SB_SYNC_X);
    f.tx_status = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_align(f.tx_status, LV_ALIGN_TOP_RIGHT, -(LV_HOR_RES - w), top + strip + ROWS_WF * rh + 2);
    f.top = top;
    layout();
    key(top + 2, 36, on_cq, tr(STR_FT8_CQ), UI_FG);
    key(top + 42, 36, on_reply, tr(STR_FT8_REPLY), UI_FG);
    key(top + 82, 36, on_stop, tr(STR_FT8_STOP), UI_RED);
    key(top + 122, 36, on_tune, tr(STR_FT8_TUNE), UI_FG);
    ui_return_icon(key(top + 172, UI_POPUP_RETURN_H, on_return, 0, 0));
    f.mode_key = ui_text(key(top + 212, 36, on_mode, 0, 0), &ui_font_bold_16, UI_CYAN, "");    /* FT8 / FT4 / JT65 */
    lv_obj_center(f.mode_key);
    ft8_rx_on(1);
}

static void set_if(lv_obj_t *o, char *shown, const char *t)
{
    if (strcmp(t, shown)) {
        strcpy(shown, t);
        lv_label_set_text(o, t);
    }
}

/* why nothing can be decoded into @t, 1; or 0: the slot bar */
static int problem_text(char *t, int size, int32_t utc, int rx_state)
{
    if (radio.mode != RADIO_USB && radio.mode != RADIO_LSB)
        lv_snprintf(t, size, tr(STR_FT8_IS_USB_PRESS_TUNE), mode_name(ft8_rx_mode()));
    else if (!radio.squelch_open && !ft8_tx_on_air())
        lv_snprintf(t, size, tr(STR_FT8_THE_SQUELCH_IS_CLOSED));
    else if (rx_state == FT8_RX_BUSY)
        lv_snprintf(t, size, tr(STR_FT8_WSPR_IS_RUNNING_CLOSE));
    else if (utc < 0)
        lv_snprintf(t, size, tr(STR_FT8_NO_UTC_TIME_THE));
    else
        return 0;
    return 1;
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* the slot bar (or, in its place, why there is none) */
static void slot_bar(void)
{
    const uint32_t colour[] = { UI_FAINT, UI_GREEN, SB_DECODE, UI_RED };   /* FT8_BAR_* */
    struct ft8_rx_status s;
    struct ft8_bar b;
    int32_t utc = ft8_rx_utc_ms();
    char t[64];
    int problem;

    ft8_rx_status(&s);
    problem = problem_text(t, sizeof t, utc, s.state);
    if (problem != f.problem_shown) {
        f.problem_shown = problem;
        show(f.status, problem);
        show(f.sb_par, !problem);
        show(f.sb_track, !problem);
        show(f.sb_info, !problem);
        show(f.sb_sync, !problem);
    }
    if (problem) {
        set_if(f.status, f.status_shown, t);
        return;
    }
    ft8_bar_ms(utc, ft8_mode_slot_ms(ft8_rx_mode()), s.state, ft8_tx_on_air(), SB_TRACK_W, &b);
    if (b.parity != f.par_shown) {
        f.par_shown = b.parity;
        lv_label_set_text(f.sb_par_t, b.parity < 0 ? "-" : b.parity ? "O" : "E");
    }
    if (b.fill != f.fill_shown) {
        f.fill_shown = b.fill;
        lv_obj_set_width(f.sb_fill, b.fill);
    }
    if (b.colour != f.colour_shown) {
        f.colour_shown = b.colour;
        lv_obj_set_style_bg_color(f.sb_fill, ui_c(colour[b.colour]), 0);
    }
    if (s.last_n >= 0)
        lv_snprintf(t, sizeof t, tr(STR_FT8_S_DEC), b.left_s, s.last_n);
    else
        lv_snprintf(t, sizeof t, tr(STR_FT8_S_DEC_2), b.left_s);
    set_if(f.sb_info, f.info_shown, t);
}

/* the ADIF mode for the page's mode (ft8_rx_mode): FT8, FT4 or JT65 */
static const char *ft8_adif_mode(int m)
{
    return m == FT8_M_FT4 ? "FT4" : m == FT8_M_JT65 ? "JT65" : "FT8";
}

/* A finished FT8/FT4 contact (the sequencer reached 73): offer it on the
 * one-touch entry card, or, when SET > Function "log FT8 without asking" is
 * on, log it at once. Keys nothing. The GUI task's (ft8_ui_update). */
static void ft8_log_done_poll(void)
{
    struct settings s;
    uint32_t date = 0, time = 0, freq;
    char src = 'M';

    if (!sbx_ft8q_done_waiting() || qso_entry_is_open())
        return;                         /* nothing finished, or the card is still up */
    freq = tuned_hz() + (uint32_t)ft8_tx_offset();
    qso_time_now(&date, &time, &src);
    settings_get(&s);
    if (s.ft8_log_ask) {                /* "without asking": straight to the log */
        sbx_ft8q_log_done(date, time, freq);    /* kept pending if the log is busy */
        return;
    }
    {                                   /* ask: the card, filled from the contact */
        struct qso_draft d;
        char call[16], grid[8], sent[8], rcvd[8];

        if (!sbx_ft8q_result(call, sizeof call, grid, sizeof grid, sent, rcvd))
            return;
        qso_draft_init(&d);
        d.hz = freq;
        lv_snprintf(d.adif_mode, sizeof d.adif_mode, "%s", ft8_adif_mode(ft8_rx_mode()));
        lv_snprintf(d.call, sizeof d.call, "%s", call);
        lv_snprintf(d.grid, sizeof d.grid, "%s", grid);
        lv_snprintf(d.rst_sent, sizeof d.rst_sent, "%s", sent);
        lv_snprintf(d.rst_rcvd, sizeof d.rst_rcvd, "%s", rcvd);
        qso_offer(&d);
        sbx_ft8q_done_drop();           /* the card has it now: not offered again */
    }
}

/* the needed alert (needed_sound's @kind): on the speaker only, in place of
 * the receive audio for a moment (the decoder's feed is taken before it),
 * and never while transmitting (morse_play.h, the start-up greeting's way) */
static void needed_alert(int kind)
{
    struct morse_tone t;

    lv_memzero(&t, sizeof t);
    t.wpm = 20;
    t.weight = 50;
    t.pitch = radio_key.pitch;
    t.volume = 5;
    t.rise_ms = 5;
    morse_play_greet(kind == NEEDED_SOUND_NEW ? "A" : "E", &t);    /* di-dah a new one, a dit new on the band or mode */
}

void ft8_ui_update(void)
{
    char t[64], me[FT8_CALL_MAX + 1], grid[8];
    struct settings set;
    uint32_t seq, prev_slot = 0xFFFFFFFFu;
    int sel_row = -1, x, alert = NEEDED_SOUND_NONE;

    if (!f.root)
        return;
    ft8_tx_poll();                      /* keys at our slot's start */
    ft8_log_done_poll();                /* a finished contact to the log or the card */
    if (tuned_hz() != f.hz_shown) {
        uint32_t hz = f.hz_shown = tuned_hz();

        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(f.freq, t);
    }
    if (radio.mode != f.mode_shown || ft8_rx_mode() != f.page_mode_shown) {
        const char *sb = radio.mode == RADIO_USB ? "USB" : radio.mode == RADIO_LSB ? "LSB" : "";
        int m;

        f.mode_shown = radio.mode;
        m = f.page_mode_shown = ft8_rx_mode();
        if (m == FT8_M_FT8)             /* FT8: the sideband alone, as before */
            lv_snprintf(t, sizeof t, "%s", sb);
        else
            lv_snprintf(t, sizeof t, sb[0] ? "%s  %s" : "%s%s", sb, mode_name(m));
        lv_label_set_text(f.mode, t);
        lv_label_set_text(f.mode_key, mode_name(m));
    }
    if (xTaskGetTickCount() - f.wf_at >= pdMS_TO_TICKS(WF_MS)) {
        f.wf_at = xTaskGetTickCount();
        waterfall_row();
    }
    x = ft8_tx_offset();
    if (x != f.mark_shown) {
        f.mark_shown = x;
        bracket_at(f.mark, x);
    }
    labels_age();
    slot_bar();
    ft8_tx_status(t, sizeof t);
    set_if(f.tx_status, f.tx_shown, t);
    seq = ft8_rx_seq();
    for (int r = 0; r < rows(); r++)
        if (f.sel && row_seq(r) == f.sel)
            sel_row = r;
    if (f.sel && sel_row < 0 && seq - f.sel >= (uint32_t)rows())
        f.sel = 0;                      /* gone off the bottom */
    if (seq == f.seq_shown && sel_row == f.sel_shown && needed_gen() == f.marks_shown && !needed_who_due())
        return;
    f.marks_shown = needed_gen();
    f.seq_shown = seq;
    f.sel_shown = sel_row;
    settings_get(&set);
    memcpy(me, set.ft8_call, sizeof set.ft8_call);
    me[sizeof set.ft8_call - 1] = 0;
    my_grid(&set, grid);
    for (int r = 0; r < rows(); r++) {    /* the newest first */
        struct ft8_line l, next;
        uint32_t s = row_seq(r);
        char call[FT8_CALL_MAX + 1], g[5];
        int kind, have_call, km = -1, last;

        if (!s || ft8_rx_line(s - 1, &l)) {
            lv_obj_set_style_bg_opa(f.row[r], r == sel_row ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(f.row[r], ui_c(UI_EDGE), 0);
            lv_label_set_text(f.time[r], "");
            lv_label_set_text(f.snr[r], "");
            lv_label_set_text(f.call[r], "");
            lv_label_set_text(f.msg[r], "");
            lv_label_set_text(f.km[r], "");
            prev_slot = 0xFFFFFFFFu;
            continue;
        }
        kind = ft8_kind(l.text, me);
        have_call = !ft8_sender(l.text, call, sizeof call);
        lv_obj_set_style_bg_opa(f.row[r], r == sel_row || kind != FT8_PLAIN ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(f.row[r], ui_c(r == sel_row ? SEL_BG : kind == FT8_ME ? ME_BG : CQ_BG), 0);
        /* the slot's time once, on its first (newest) row; a line under its last */
        if (l.slot_s != prev_slot)
            lv_snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)(l.slot_s / 60 % 60),
                        (unsigned long)(l.slot_s % 60));
        else
            t[0] = 0;
        lv_label_set_text(f.time[r], t);
        prev_slot = l.slot_s;
        last = r == rows() - 1 || !row_seq(r + 1) || ft8_rx_line(row_seq(r + 1) - 1, &next) ||
               next.slot_s != l.slot_s;
        lv_obj_set_style_border_color(f.row[r], ui_c(last && r < rows() - 1 ? UI_DIM : UI_EDGE), 0);
        lv_snprintf(t, sizeof t, "%+d", l.snr_db);
        lv_label_set_text(f.snr[r], t);
        if (have_call) {                  /* a NEEDED mark before the call (needed.h) */
            char mk[8], sg[5], us[3], disp[FT8_CALL_MAX + 9];
            struct needed_extra nx;
            memset(&nx, 0, sizeof nx);
            if (!ft8_msg_grid(l.text, sg))
                nx.grid = sg;
            needed_who(&nx, call, us);
            const char *amode = l.mode == FT8_M_FT4 ? "FT4" : l.mode == FT8_M_JT65 ? "JT65" : "FT8";
            /* the band it was heard on; the dial moved in the slot: not known, no mark */
            const char *band = l.dial_hz ? qso_needed_band(l.dial_hz + l.hz) : NULL;
            needed_mark(call, band, amode, NULL, NEEDED_PATH_DIRECT, &nx, mk, sizeof mk);
            lv_snprintf(disp, sizeof disp, "%s%s", mk, call);
            lv_label_set_text(f.call[r], disp);
            if (set.needed_sound == NEEDED_SAVED_ON && (int32_t)(s - f.alerted) > 0) {
                struct needed_result nr;    /* a slot's decodes come together: the best one sounds */
                int k;

                needed_flag(call, band, amode, NULL, NEEDED_PATH_DIRECT, &nx, &nr);
                k = needed_sound(1, nr.flag, call, radio_tx.on, (uint32_t)xTaskGetTickCount());
                if (k == NEEDED_SOUND_NEW || (k && !alert))
                    alert = k;
            }
        } else {
            lv_label_set_text(f.call[r], "");
        }
        lv_obj_set_style_text_color(f.call[r], ui_c(have_call && worked_before(call) ? UI_DIM
                                                    : kind == FT8_ME ? UI_FG
                                                    : kind == FT8_CQ ? UI_GREEN : UI_CYAN), 0);
        lv_label_set_text(f.msg[r], l.text);
        if (grid[0] && !ft8_msg_grid(l.text, g))
            km = maiden_km(grid, g);
        if (km >= 0)
            lv_snprintf(t, sizeof t, "%ldkm", (long)km);
        else
            t[0] = 0;
        lv_label_set_text(f.km[r], t);
        lv_obj_align(f.msg[r], LV_ALIGN_RIGHT_MID, km >= 0 ? -6 - KM_W : -6, 0);
    }
    f.alerted = seq;
    if (alert)
        needed_alert(alert);
    {                                   /* the RX bracket on the decode picked */
        struct ft8_line l;

        if (sel_row >= 0 && !ft8_rx_line(f.sel - 1, &l)) {
            bracket_at(f.rx, l.hz);
            lv_obj_clear_flag(f.rx, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(f.rx, LV_OBJ_FLAG_HIDDEN);
        }
    }
    labels(sel_row >= 0 ? f.sel : 0, me);
}

void ft8_ui_dial(int steps)
{
    uint32_t seq = ft8_rx_seq();
    int r = -1;

    for (int i = 0; i < rows(); i++)
        if (f.sel && row_seq(i) == f.sel)
            r = i;
    r = r < 0 ? (steps > 0 ? 0 : rows() - 1) : r + steps;     /* clockwise: down the list */
    if (r < 0)
        r = 0;
    if (r > rows() - 1)
        r = rows() - 1;
    while (r > 0 && !row_seq(r))
        r--;
    f.sel = seq ? row_seq(r) : 0;
}

void ft8_ui_push(void)
{
    reply();
}

void ft8_ui_closed(void)
{
    stn_ui_close();                     /* the station page goes with the page it was opened from */
    f.root = 0;
    cfg_save();                         /* a console "ft8 offset" while it was open too */
    ft8_tx_stop();                      /* no transmitting with the page gone */
    ft8_rx_on(0);
    vPortFree(wf_px);                   /* the canvas, gone with the root, no longer draws it */
    wf_px = 0;
}
