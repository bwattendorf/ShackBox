/* The FT8 page: see ft8_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "audio_spec.h"
#include "dig_cfg2.h"
#include "ft8_slot.h"
#include "ft8_rx.h"
#include "ft8_tx.h"
#include "ft8_ui.h"
#include "ft8_view.h"
#include "ft8_list.h"
#include "dxcc.h"
#include "flags.h"
#include "prefix.h"
#include "gps.h"
#include "maiden.h"
#include "menu_ui.h"
#include "morse_play.h"
#include "page_mem.h"
#include "popup.h"
#include "needed.h"
#include "needed_who.h"
#include "ontime_ui.h"
#include "qso_log.h"
#include "qso_entry.h"
#include "qso_needed.h"
#include "qso_time.h"
#include "shackbox_ft8q.h"
#include "radio.h"
#include "radio_ui.h"
#include "tx_guard.h"
#include "settings.h"
#include "stn_touch.h"
#include "theme.h"
#include "lang.h"

#define OPTS    8                       /* VIEW's choices, and the FLAGS key under them */
#define LIST_OLD 180                    /* s: sorted, a station not heard for longer is left out */
#define SCROLL_MS 20000                 /* scrolled down and MULTI let be this long: back to the top */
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
#define KM_W    55                      /* the km, right of the message */
/* with VIEW's FLAGS: the flag and the call after it, then the country */
#define CALL_X  78
#define FLAG_X  77
#define CALL_FX (FLAG_X + FLAG_W + 5)
#define GAP     6
#define LAND_FG 0xB4C2D2                /* read on the green and the red rows too */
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
    lv_obj_t *root, *row[ROWS], *time[ROWS], *snr[ROWS], *call[ROWS], *msg[ROWS], *km[ROWS], *flag[ROWS], *land[ROWS];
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
    lv_obj_t *pwr_t;                    /* PWR, the RF POWER in it */
    int pwr_shown;
    int mode_shown, page_mode_shown;
    TickType_t wf_at;
    int32_t floor10;                    /* the noise's level, tenths of a dB, 0 not yet */
    char status_shown[64], tx_shown[64], info_shown[24], sync_shown[24];
    int problem_shown, par_shown, fill_shown, colour_shown;
    int held;                           /* a row held (its station): its release is no touch */
    uint32_t down;                      /* the decode on the row the finger went down on */
    lv_obj_t *view_t, *panel, *opt[OPTS + 1], *count;       /* VIEW, its page and the choices on it */
    char sel_call[FT8_CALL_MAX + 1], view_shown[16];
    int first, first_shown;             /* the list's line on the top row */
    TickType_t dial_at, list_at;
    uint32_t list_seq, list_gen, list_sum;
    int list_dirty, list_wait;          /* build it again: a choice made; answers still to come */
} f;

/* the rows' flags, as they are drawn */
static uint16_t flag_px[ROWS][FLAG_W * FLAG_H];
static lv_image_dsc_t flag_img[ROWS];

/* the decodes as VIEW lists them (ft8_list.h), the top row's first; how many,
 * and of how many; and what is known of each decode kept, by its number */
static struct ft8_item list[FT8_LINES], known[FT8_LINES];
static int list_n, list_of;
static struct ft8_opt opt;              /* the choices in force */
static int paused;                      /* FILTERS PAUSED: all shown, the choices kept; not saved */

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

/* row @r's decode number, 0 none: as last drawn, never what came since */
static uint32_t row_seq(int r)
{
    return f.first + r < list_n ? list[f.first + r].num : 0;
}

/* the place of decode @num in the list, -1 not in it */
static int list_at(uint32_t num)
{
    for (int i = 0; num && i < list_n; i++)
        if (list[i].num == num)
            return i;
    return -1;
}

/* the rows moved so that place @i is on one of them */
static void scroll_to(int i)
{
    if (i < f.first)
        f.first = i;
    else if (i >= f.first + rows())
        f.first = i - rows() + 1;
    f.dial_at = xTaskGetTickCount();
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
    if (m == FT8_M_FT8 && tx_guard_plan_60m(tuned_hz()))
        hz = FT8_60M_HZ;                /* Canada's plan; no band key */
    else if (radio_ui_band_edges(tuned_hz(), &lo, &hi))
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

static void panel_close(void)
{
    if (f.panel)
        lv_obj_delete_async(f.panel);   /* from a key's event too */
    f.panel = 0;
}

static void reply(void)
{
    struct ft8_line l;

    if (f.panel) {                      /* the list is under VIEW: seen first, answered next */
        panel_close();
        return;
    }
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

/* PWR: RF POWER and the transmit monitor, over the page */
static void on_power(lv_event_t *e)
{
    (void)e;
    radio_ui_power_popup();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (f.panel)
        panel_close();
    else if (f.exit)
        f.exit();
}

static void on_row(lv_event_t *e)
{
    uint32_t s = f.down;                /* the row may have another by now */

    (void)e;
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
    f.held = 0;
    f.down = row_seq((int)(intptr_t)lv_event_get_user_data(e));
}

/* a row held: the station page for who sent it (stn_touch.h). Its release
 * then picks nothing and answers nothing (on_row) */
static int pick_row(intptr_t r, struct stn_open *o)
{
    uint32_t s = f.down;
    static const char *const modes[FT8_MODES] = { "FT8", "FT4", "JT65" };
    struct ft8_line l;

    (void)r;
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

/* 1: worked_before's answer for @call is still to come from the card */
static int worked_wait(const char *call)
{
    return qso_worked_answer(call, sbx_logj_band_id(tuned_hz()), sbx_logj_mode_class("FT8", 0)) == QSO_WB_PENDING;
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
        int i = list_at(lab.num[k]);

        if (i >= 0) {
            f.sel = lab.num[k];
            scroll_to(i);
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

/* ---------------------------------------------------------------- VIEW */

/* the choice @k one on */
static int next_opt(struct settings *s, void *arg)
{
    struct ft8_opt o;
    int k = (int)(intptr_t)arg;

    ft8_opt_read(s->ft8_view, &o);
    switch (k) {
    case 0: o.sort = (o.sort + 1) % FT8_SORTS; break;
    case 1: o.who = (o.who + 1) % FT8_WHOS; break;
    case 2: o.where = (o.where + 1) % FT8_WHERES; break;
    case 3: o.worked = !o.worked; break;
    case 4: o.snr = (o.snr + 1) % FT8_SNR_STEPS; break;
    case OPTS: o.plain = !o.plain; break;
    case 5: o.km = (o.km + 1) % FT8_KM_STEPS; break;
    case 6: o.needed = !o.needed; break;
    }
    ft8_opt_write(&o, s->ft8_view);
    return 1;
}

/* the choices on VIEW's page as they are */
static void panel_show(void)
{
    static const uint16_t sort[FT8_SORTS] = { STR_FT8V_NEWEST, STR_FT8V_STRONGEST, STR_FT8V_FARTHEST, STR_FT8V_TONE,
                                              STR_FT8V_CALL };
    static const uint16_t who[FT8_WHOS] = { STR_FT8V_ALL, STR_FT8V_CQ, STR_FT8V_CQ_73 };
    static const uint16_t where[FT8_WHERES] = { STR_FT8V_ANYWHERE, STR_FT8V_COUNTRIES, STR_FT8V_CONTINENTS };
    struct ft8_opt o;
    uint8_t b[2];
    char t[64];

    if (!f.panel)
        return;
    SETTINGS_FIELD(ft8_view, &b);
    ft8_opt_read(b, &o);
    lv_label_set_text(f.opt[0], tr_id(sort[o.sort]));
    lv_label_set_text(f.opt[1], tr_id(who[o.who]));
    lv_label_set_text(f.opt[2], tr_id(where[o.where]));
    lv_label_set_text(f.opt[3], tr_id(o.worked ? STR_FT8V_HIDDEN : STR_FT8V_SHOWN));
    lv_snprintf(t, sizeof t, "%+d dB", ft8_list_snr(o.snr));
    lv_label_set_text(f.opt[4], o.snr ? t : tr(STR_FT8V_ANY));
    lv_snprintf(t, sizeof t, "%d km", ft8_list_km(o.km));
    lv_label_set_text(f.opt[5], o.km ? t : tr(STR_FT8V_ANY));
    lv_label_set_text(f.opt[6], tr_id(o.needed ? STR_FT8V_ONLY_THESE : STR_FT8V_ALL));
    lv_label_set_text(f.opt[7], tr_id(paused ? STR_FT8V_PAUSED : STR_FT8V_ON));
    lv_obj_set_style_text_color(f.opt[7], ui_c(paused ? UI_AMBER : UI_FG), 0);
    lv_obj_set_style_text_color(f.opt[OPTS], ui_c(o.plain ? UI_DIM : UI_CYAN), 0);
    lv_snprintf(t, sizeof t, tr(STR_FT8V_COUNT), list_n, list_of);
    if (strcmp(lv_label_get_text(f.count), t))
        lv_label_set_text(f.count, t);
}

static void on_opt(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k == 6 && !needed_is_on())
        menu_ui_note(tr(STR_FT8V_NEEDED_OFF));
    if (k == 7)
        paused = !paused;
    else
        settings_update(next_opt, (void *)(intptr_t)k);
    f.list_dirty = 1;
    f.first = 0;
    panel_show();
}

static void on_view(lv_event_t *e)
{
    static const uint16_t names[OPTS] = { STR_FT8V_SORT, STR_FT8V_SHOW, STR_FT8V_WHERE, STR_FT8V_WORKED,
                                          STR_FT8V_MIN_SNR, STR_FT8V_MIN_KM, STR_FT8V_NEEDED, STR_FT8V_FILTERS };
    int w = (KEYS_X - 6 - 5 * 6) / 4, h = 56;
    lv_obj_t *l;

    (void)e;
    if (f.panel) {
        panel_close();
        return;
    }
    f.panel = ui_box(f.root, 0, f.top, KEYS_X - 6, lv_obj_get_height(f.root) - f.top);
    lv_obj_set_style_bg_opa(f.panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f.panel, ui_c(UI_BG0), 0);
    lv_obj_add_flag(f.panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here; STOP stays beside it */
    for (int i = 0; i < OPTS; i++) {
        lv_obj_t *k = ui_box(f.panel, 6 + i % 4 * (w + 6), 6 + i / 4 * (h + 6), w, h);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_opt, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        l = ui_text(k, &ui_font_semi_12, UI_DIM, tr_id(names[i]));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 5);
        f.opt[i] = ui_text(k, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_style_text_align(f.opt[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(f.opt[i], LV_ALIGN_CENTER, 0, 9);
    }
    {                                   /* FLAGS: the flag and country, on or off; at the count's right */
        lv_obj_t *k = ui_box(f.panel, 6 + 3 * (w + 6), 6 + 2 * (h + 6), w, 26);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_opt, LV_EVENT_CLICKED, (void *)(intptr_t)OPTS);
        f.opt[OPTS] = ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_FT8V_FLAGS));
        lv_obj_center(f.opt[OPTS]);
    }
    f.count = ui_text(f.panel, &ui_font_bold_16, UI_CYAN, "");
    lv_obj_set_pos(f.count, 8, 6 + 2 * (h + 6) + 4);
    l = ui_text(f.panel, &ui_font_semi_12, UI_DIM, tr(STR_FT8V_HINT));
    lv_obj_set_pos(l, 8, 6 + 2 * (h + 6) + 28);
    lv_obj_set_width(l, KEYS_X - 6 - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    panel_show();
}

/* what the awards ask of @call in @l, for its mark and the alert */
static void needed_of(const struct ft8_line *l, const char *call, struct needed_result *nr)
{
    char g[5], us[3];
    struct needed_extra nx;

    memset(&nx, 0, sizeof nx);
    if (!ft8_msg_grid(l->text, g))
        nx.grid = g;
    needed_who(&nx, call, us);
    /* the band it was heard on; the dial moved in the slot: not known */
    needed_flag(call, l->dial_hz ? qso_needed_band(l->dial_hz + l->hz) : NULL,
                l->mode == FT8_M_FT4 ? "FT4" : l->mode == FT8_M_JT65 ? "JT65" : "FT8", NULL, NEEDED_PATH_DIRECT, &nx, nr);
}

/* decode @num, @l, as the list is made from: what does not change */
static void item_of(uint32_t num, const struct ft8_line *l, const char *me, const char *grid, struct ft8_item *x)
{
    struct dxcc_info his, ours;
    char g[5];
    const char *end = 0;
    int32_t la, lo, la2, lo2;

    memset(x, 0, sizeof *x);
    x->num = num;
    x->km = -1;
    x->snr = l->snr_db;
    x->hz = l->hz;
    x->cq = !strncmp(l->text, "CQ ", 3);
    x->me = ft8_kind(l->text, me) == FT8_ME;
    for (const char *c = l->text; *c; c++)
        end = *c == ' ' ? c : end;
    x->bye = end && (!strcmp(end, " RR73") || !strcmp(end, " 73") || !strcmp(end, " RRR"));
    if (ft8_sender(l->text, x->call, sizeof x->call)) {
        x->call[0] = 0;
        return;
    }
    if (ft8_msg_grid(l->text, g))
        g[0] = 0;
    if (grid[0] && g[0])
        x->km = maiden_km(grid, g);
    else if (grid[0] && !maiden_pos(grid, &la, &lo) && !prefix_pos(x->call, &la2, &lo2))
        x->km = (int32_t)maiden_geo_km(la, lo, la2, lo2);       /* no locator: its country's */
    /* a guess is no answer: "other" only what the call tells surely */
    if (me[0] && dxcc_of(me, grid[0] ? grid : NULL, &ours) && dxcc_of(x->call, g[0] ? g : NULL, &his) && his.sure) {
        x->dxcc = his.dxcc != ours.dxcc;
        x->cont = his.cont[0] && ours.cont[0] && strcmp(his.cont, ours.cont);
    }
}

/* the list again, when it may be another: 1 it is */
static int list_build(const struct settings *set, const char *me, const char *grid)
{
    static char me_was[FT8_CALL_MAX + 1], grid_was[8];
    uint32_t seq = ft8_rx_seq(), sum = 2166136261u, gen = needed_gen();
    TickType_t now = xTaskGetTickCount(), age = now - f.list_at;
    int32_t utc = ft8_rx_utc_ms();
    int n = 0;

    if (seq == f.list_seq && gen == f.list_gen && !f.list_dirty && !(f.list_wait && age >= pdMS_TO_TICKS(200)) &&
        !(opt.sort && age >= pdMS_TO_TICKS(5000)))
        return 0;
    if (strcmp(me, me_was) || strcmp(grid, grid_was)) {         /* what was worked out from these */
        memset(known, 0, sizeof known);
        lv_snprintf(me_was, sizeof me_was, "%s", me);
        lv_snprintf(grid_was, sizeof grid_was, "%s", grid);
    }
    f.list_seq = seq;
    f.list_gen = gen;
    f.list_at = now;
    f.list_dirty = f.list_wait = 0;
    ft8_opt_read(set->ft8_view, &opt);
    if (paused) {
        int sort = opt.sort;

        memset(&opt, 0, sizeof opt);
        opt.sort = sort;
    }
    if (!needed_is_on() || !needed_is_indexed())
        opt.needed = 0;                 /* no answers: nothing hidden for it */
    for (uint32_t i = seq > FT8_LINES ? seq - FT8_LINES : 0; i < seq; i++) {
        struct ft8_item *x = &known[i % FT8_LINES];
        struct ft8_line l;

        if (ft8_rx_line(i, &l))
            continue;
        if (opt.sort && ((utc >= 0 && (utc / 1000 - (int32_t)l.slot_s + 86400) % 86400 > LIST_OLD) ||
                         (l.dial_hz && l.dial_hz != tuned_hz())))
            continue;                   /* sorted: who is there now, on this dial */
        if (x->num != i + 1)
            item_of(i + 1, &l, me, grid, x);
        list[n] = *x;
        if (opt.worked && x->call[0]) {
            list[n].worked = (uint8_t)worked_before(x->call);
            f.list_wait |= worked_wait(x->call);
        }
        if (opt.needed && x->call[0]) {
            struct needed_result nr;

            needed_of(&l, x->call, &nr);
            list[n].needed = nr.on && nr.flag && (nr.shape == NEEDED_SHAPE_SOLID || nr.shape == NEEDED_SHAPE_HOLLOW);
        }
        n++;
    }
    list_n = ft8_list(&opt, list, n, &list_of);
    for (int i = 0; i < list_n; i++)
        sum = (sum ^ list[i].num) * 16777619u;
    n = sum != f.list_sum;
    f.list_sum = sum;
    return n;
}

/* the pick and the rows after the list changed or MULTI moved: the row of
 * the pick, -1 none */
static int list_place(void)
{
    int i = list_at(f.sel);

    if (i < 0 && f.sel && opt.sort)     /* sorted: the station picked, heard again */
        for (int k = 0; k < list_n && i < 0 && f.sel_call[0]; k++)
            if (!strcmp(list[k].call, f.sel_call))
                i = k;
    if (f.first && xTaskGetTickCount() - f.dial_at >= pdMS_TO_TICKS(SCROLL_MS))
        f.first = 0;
    if (f.first && i >= 0) {            /* scrolled down: the pick stays in sight */
        TickType_t at = f.dial_at;

        scroll_to(i);
        f.dial_at = at;
    }
    if (f.first > list_n - rows())
        f.first = list_n > rows() ? list_n - rows() : 0;
    if (i < f.first || i >= f.first + rows()) {
        f.sel = 0;                      /* gone off the bottom, or hidden */
        return -1;
    }
    f.sel = list[i].num;
    lv_snprintf(f.sel_call, sizeof f.sel_call, "%s", list[i].call);
    return i - f.first;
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
    f.list_dirty = 1;
    list_n = list_of = 0;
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
    l = ui_box(root, KEYS_X - 96, 2, 90, top - 4);              /* VIEW, on the title's line */
    ui_tile_style(l, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(l, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(l, on_view, LV_EVENT_CLICKED, 0);
    lv_obj_set_ext_click_area(l, 6);
    f.view_t = ui_text(l, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(f.view_t);
    l = ui_box(root, KEYS_X, 2, 64, top - 4);                   /* PWR, beside it */
    ui_tile_style(l, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(l, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(l, on_power, LV_EVENT_CLICKED, 0);
    f.pwr_t = ui_text(l, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_center(f.pwr_t);
    f.pwr_shown = -1;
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
        lv_obj_add_event_cb(b, on_row_down, LV_EVENT_PRESSED, (void *)(intptr_t)r);
        stn_touch(b, STN_HOLD, pick_row, r);
        f.row[r] = b;
        f.time[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(f.time[r], LV_ALIGN_LEFT_MID, 6, 0);
        f.snr[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(f.snr[r], LV_ALIGN_RIGHT_MID, -(w - 70), 0);
        f.call[r] = ui_text(b, &ui_font_bold_16, UI_CYAN, "");    /* who sent it, left */
        lv_obj_align(f.call[r], LV_ALIGN_LEFT_MID, CALL_X, 0);
        flag_img[r] = (lv_image_dsc_t) {
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = FLAG_W, .h = FLAG_H,
                        .stride = FLAG_W * 2 },
            .data_size = sizeof flag_px[r], .data = (const uint8_t *)flag_px[r],
        };
        f.flag[r] = lv_image_create(b);
        lv_image_set_src(f.flag[r], &flag_img[r]);
        lv_obj_align(f.flag[r], LV_ALIGN_LEFT_MID, FLAG_X, 0);
        lv_obj_add_flag(f.flag[r], LV_OBJ_FLAG_HIDDEN);
        f.land[r] = ui_text(b, &ui_font_semi_12, LAND_FG, "");     /* its country, after the call */
        lv_label_set_long_mode(f.land[r], LV_LABEL_LONG_DOT);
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
    f.sb_sync = ui_text(root, &ui_font_semi_12, UI_GREEN, "");   /* whose time the slots run on (slot_bar) */
    lv_obj_set_x(f.sb_sync, SB_SYNC_X);
    f.tx_status = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_align(f.tx_status, LV_ALIGN_TOP_RIGHT, -(LV_HOR_RES - w), top + strip + ROWS_WF * rh + 2);
    f.top = top;
    layout();
    key(top + 2, 32, on_cq, tr(STR_FT8_CQ), UI_FG);
    key(top + 38, 32, on_reply, tr(STR_FT8_REPLY), UI_FG);
    key(top + 74, 32, on_stop, tr(STR_FT8_STOP), UI_RED);
    key(top + 110, 32, on_tune, tr(STR_FT8_TUNE), UI_FG);
    f.mode_key = ui_text(key(top + 146, 32, on_mode, 0, 0), &ui_font_bold_16, UI_CYAN, "");    /* FT8 / FT4 / JT65 */
    lv_obj_center(f.mode_key);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));      /* where every page has it */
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
    else if (utc >= 0)
        return 0;
    else if (!ontime_old_words(t, size))    /* the PC's time too old: that, not "the GPS on" */
        lv_snprintf(t, size, tr(STR_FT8_NO_UTC_TIME_THE));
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
    int problem, pc;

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
    /* whose time the slots run on: "GPS", or amber "PC 12 min" (its age) */
    pc = ontime_pc_words(t, sizeof t, 1);
    if (!pc)
        lv_snprintf(t, sizeof t, "%s", tr(STR_FT8_GPS));
    if (strcmp(t, f.sync_shown)) {
        set_if(f.sb_sync, f.sync_shown, t);
        lv_obj_set_style_text_color(f.sb_sync, ui_c(pc ? UI_AMBER : UI_GREEN), 0);
    }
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

/* row @r's flag and country, and its message as they leave room: from
 * @call (NULL: neither, @text as it came; NULL too, no message), its
 * locator @grid (or NULL); @far: the km say where, so the locator may go */
static void show_place(int r, const char *call, const char *grid, const char *text, int far)
{
    struct call_place at;
    char t[40];
    int x, room, need, end = lv_obj_get_width(f.row[r]) - 6 - (far ? KM_W : 0);

    if (!call || !call_place(call, grid, &at)) {
        lv_obj_add_flag(f.flag[r], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(f.land[r], "");
        lv_obj_set_x(f.call[r], CALL_X);
        if (text)
            lv_label_set_text(f.msg[r], text);
        return;
    }
    flag_draw(at.flag, flag_px[r]);
    lv_obj_clear_flag(f.flag[r], LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(f.flag[r]);
    lv_obj_set_x(f.call[r], CALL_FX);
    x = lv_label_get_text(f.call[r]) ? CALL_FX + lv_text_get_width(lv_label_get_text(f.call[r]),
                                                                  strlen(lv_label_get_text(f.call[r])),
                                                                  &ui_font_bold_16, 0) + GAP : CALL_FX;
    lv_snprintf(t, sizeof t, at.sure ? "%s" : "%s?", at.name);
    need = lv_text_get_width(t, strlen(t), &ui_font_semi_12, 0) + 2;
    lv_label_set_text(f.land[r], t);
    ft8_rest(text, call, 1, t, sizeof t);
    room = end - x - GAP - lv_text_get_width(t, strlen(t), &ui_font_semi_14, 0);
    if (room < need && far) {
        ft8_rest(text, call, 0, t, sizeof t);
        room = end - x - GAP - lv_text_get_width(t, strlen(t), &ui_font_semi_14, 0);
    }
    lv_label_set_text(f.msg[r], t);
    if (room < 24)
        lv_label_set_text(f.land[r], "");       /* the flag alone */
    else
        lv_obj_set_size(f.land[r], room < need ? room : need, 15);
    lv_obj_align(f.land[r], LV_ALIGN_LEFT_MID, x, 1);
}

void ft8_ui_update(void)
{
    char t[64], me[FT8_CALL_MAX + 1], grid[8];
    struct settings set;
    uint32_t seq, prev_slot = 0xFFFFFFFFu;
    int sel_row, x, alert = NEEDED_SOUND_NONE, changed;

    if (!f.root)
        return;
    ft8_tx_poll();                      /* keys at our slot's start */
    ft8_log_done_poll();                /* a finished contact to the log or the card */
    x = tx_guard_power(radio_tx_power); /* as the MULTI popup shows it */
    if (x != f.pwr_shown) {
        f.pwr_shown = x;
        lv_snprintf(t, sizeof t, "PWR %d%%", x);
        lv_label_set_text(f.pwr_t, t);
    }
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
    settings_get(&set);
    memcpy(me, set.ft8_call, sizeof set.ft8_call);
    me[sizeof set.ft8_call - 1] = 0;
    my_grid(&set, grid);
    changed = list_build(&set, me, grid);
    sel_row = list_place();
    if (ft8_opt_filters(&opt))
        lv_snprintf(t, sizeof t, "%s %d/%d", tr(STR_FT8V_VIEW), list_n, list_of);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_FT8V_VIEW));
    if (strcmp(t, f.view_shown)) {      /* cyan with the count: some are hidden */
        lv_snprintf(f.view_shown, sizeof f.view_shown, "%s", t);
        lv_label_set_text(f.view_t, t);
        lv_obj_set_style_text_color(f.view_t, ui_c(ft8_opt_filters(&opt) ? UI_CYAN : UI_FG), 0);
    }
    panel_show();
    if (!changed && f.first == f.first_shown && seq == f.seq_shown && sel_row == f.sel_shown &&
        needed_gen() == f.marks_shown && !needed_who_due())
        return;
    f.first_shown = f.first;
    f.marks_shown = needed_gen();
    f.seq_shown = seq;
    f.sel_shown = sel_row;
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
            /* why there is nothing */
            lv_label_set_text(f.msg[r], !r && list_of ? tr(STR_FT8V_ALL_HIDDEN) : "");
            lv_label_set_text(f.km[r], "");
            show_place(r, NULL, NULL, NULL, 0);
            prev_slot = 0xFFFFFFFFu;
            continue;
        }
        kind = ft8_kind(l.text, me);
        have_call = !ft8_sender(l.text, call, sizeof call);
        lv_obj_set_style_bg_opa(f.row[r], r == sel_row || kind != FT8_PLAIN ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(f.row[r], ui_c(r == sel_row ? SEL_BG : kind == FT8_ME ? ME_BG : CQ_BG), 0);
        /* the slot's time once, on its first (newest) row; a line under its last */
        if (opt.sort || l.slot_s != prev_slot)
            lv_snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)(l.slot_s / 60 % 60),
                        (unsigned long)(l.slot_s % 60));
        else
            t[0] = 0;
        lv_label_set_text(f.time[r], t);
        prev_slot = l.slot_s;
        last = r == rows() - 1 || !row_seq(r + 1) || ft8_rx_line(row_seq(r + 1) - 1, &next) ||
               next.slot_s != l.slot_s;
        lv_obj_set_style_border_color(f.row[r], ui_c(last && !opt.sort && r < rows() - 1 ? UI_DIM : UI_EDGE), 0);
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
        } else {
            lv_label_set_text(f.call[r], "");
        }
        lv_obj_set_style_text_color(f.call[r], ui_c(have_call && worked_before(call) ? UI_DIM
                                                    : kind == FT8_ME ? UI_FG
                                                    : kind == FT8_CQ ? UI_GREEN : UI_CYAN), 0);
        if (grid[0] && !ft8_msg_grid(l.text, g))
            km = maiden_km(grid, g);
        if (km >= 0)
            lv_snprintf(t, sizeof t, "%ldkm", (long)km);
        else if ((opt.km || opt.sort == FT8_BY_KM) && (km = (int)list[f.first + r].km) >= 0)
            lv_snprintf(t, sizeof t, "~%d", km);        /* by its country, no locator sent */
        else
            t[0] = 0;
        lv_label_set_text(f.km[r], t);
        lv_obj_align(f.msg[r], LV_ALIGN_RIGHT_MID, km >= 0 ? -6 - KM_W : -6, 0);
        show_place(r, have_call && !opt.plain ? call : NULL, ft8_msg_grid(l.text, g) ? NULL : g, l.text, km >= 0);
    }
    /* the alert: every new one in the list, on a row or not (a slot's
     * decodes come together: the best one sounds); never one hidden */
    for (int i = 0; set.needed_sound == NEEDED_SAVED_ON && i < list_n; i++) {
        struct needed_result nr;
        struct ft8_line l;
        int k;

        if ((int32_t)(list[i].num - f.alerted) <= 0 || !list[i].call[0] || ft8_rx_line(list[i].num - 1, &l))
            continue;
        needed_of(&l, list[i].call, &nr);
        k = needed_sound(1, nr.flag, list[i].call, radio_tx.on, (uint32_t)xTaskGetTickCount());
        if (k == NEEDED_SOUND_NEW || (k && !alert))
            alert = k;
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

/* MULTI: the pick down (clockwise) or up the list, the rows with it */
void ft8_ui_dial(int steps)
{
    int i = list_at(f.sel);

    if (f.panel || !list_n)             /* VIEW over the list: nothing picked unseen */
        return;
    i = i < 0 ? (steps > 0 ? f.first : f.first + rows() - 1) : i + steps;
    i = i < 0 ? 0 : i > list_n - 1 ? list_n - 1 : i;
    f.sel = list[i].num;
    scroll_to(i);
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
