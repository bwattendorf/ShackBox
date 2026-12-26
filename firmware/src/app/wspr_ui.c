/* The WSPR page: see wspr_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "audio_spec.h"
#include "ft8_rx.h"
#include "lanes.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "radio.h"
#include "stn_touch.h"
#include "radio_ui.h"
#include "theme.h"
#include "mode_cfg.h"
#include "wspr_rx.h"
#include "wspr_tx.h"
#include "wspr_ui.h"
#include "lang.h"

#define ROWS    7
#define ROW_H   22
#define KEYS_X  (LV_HOR_RES - 70)
#define BINS    96                      /* 0 to 3 kHz, 31.25 Hz each */
#define BIN_W   4
#define WF_X    10
#define WF_W    (BINS * BIN_W)
#define WF_H    36
#define WF_MS   100                     /* a row this often */
#define BAND_LO 1400                    /* WSPR's audio, USB on its dial frequency */
#define BAND_HI 1600
#define SEL_BG  UI_SELECT                /* the row picked, as MEMORY's */
/* over the waterfall: the last slot's calls, each at its signal, as the
 * FT8 page's; all of WSPR's 200 Hz is 26 pixels, so mostly two show */
#define LABELS  8                       /* calls drawn, at most */
#define LAB_IN  16                      /* of the last slot's spots, the newest this many */
#define LAB_H   13                      /* a row of calls; two of them */
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define WF_BYTES (WF_H * WF_W * sizeof(uint16_t))

/* the waterfall's pixels, from the heap while the page is open (page_mem.h);
 * 0 closed, or refused (the page goes on without them: a note in their place) */
static uint16_t *wf_px;
static uint16_t palette[256];

/* the WSPR dial frequencies, USB, one a band (the band keys' ranges pick) */
static const uint32_t wspr_hz[] = {
    1836600, 3568600, 5287200, 7038600, 10138700, 14095600, 18104600, 21094600,
    24924600, 28124600, 50293000, 144489000,
};

static struct {
    lv_obj_t *root, *row[ROWS], *time[ROWS], *snr[ROWS], *hz[ROWS], *call[ROWS], *grid[ROWS], *dbm[ROWS],
        *path[ROWS], *text[ROWS];
    lv_obj_t *status, *freq, *mode, *wf, *view, *view_key;
    int chat;                           /* the MarsChat view, not the spots */
    int chat_shown;                     /* the view the rows hold; -1 none yet */
    uint32_t mc_shown;                  /* wspr_rx_mc_changes() when the rows were drawn */
    uint32_t mc_sel;                    /* the message picked (its id); 0: none */
    lv_obj_t *over, *lab[LABELS];       /* over the waterfall: the calls */
    uint32_t lab_slot;                  /* the calls' slot (UTC s of the day); 0xFFFFFFFF none */
    void (*exit)(void);
    uint32_t seq_shown;
    uint32_t sel;                       /* the spot picked (its number + 1); 0: none */
    int sel_shown;
    uint32_t hz_shown;
    int mode_shown;
    TickType_t wf_at;
    int32_t floor10;                    /* the noise's level, tenths of a dB, 0 not yet */
    char status_shown[120];
} f;

static uint32_t tuned_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

/* row @r's spot number + 1 (newest first), 0 none */
static uint32_t row_seq(int r)
{
    uint32_t seq = wspr_rx_seq();

    return seq > (uint32_t)r ? seq - (uint32_t)r : 0;
}

/* receive tuning only: the band's WSPR dial frequency, USB */
static void on_tune(lv_event_t *e)
{
    uint32_t lo, hi, hz = 14095600;     /* outside the bands: 20 m, the busiest by day */
    char t[40];

    (void)e;
    if (radio_ui_band_edges(tuned_hz(), &lo, &hi))
        for (unsigned i = 0; i < sizeof wspr_hz / sizeof wspr_hz[0]; i++)
            if (wspr_hz[i] >= lo && wspr_hz[i] <= hi)
                hz = wspr_hz[i];
    if (!radio_can_tune(hz) || !radio_mode_ok(RADIO_USB, hz)) {
        menu_ui_note(tr(STR_WSPR_WSPR_CAN_T_TUNE));
        return;
    }
    radio_request(hz, RADIO_USB);
    lv_snprintf(t, sizeof t, tr(STR_WSPR_WSPR_MHZ_USB), (unsigned long)(hz / 1000000),
                (unsigned long)(hz / 100 % 10000));
    menu_ui_note(t);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (f.exit)
        f.exit();
}

/* row @r's MarsChat message id (newest first), 0 none */
static uint32_t row_mc(int r)
{
    struct sbx_marschat_msg m;

    return wspr_rx_mc_msg(r, &m) ? 0 : m.id;
}

/* a spot held (a touch picks it): its station. MarsChat's messages carry
 * no callsign: nothing there */
static int pick_row(intptr_t r, struct stn_open *o)
{
    uint32_t s = f.chat ? 0 : row_seq((int)r);
    struct wspr_spot x;

    if (!s || wspr_rx_spot(s - 1, &x))
        return 0;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", x.call);
    lv_snprintf(o->q.grid, sizeof o->q.grid, "%s", x.grid);
    lv_snprintf(o->h.mode, sizeof o->h.mode, "WSPR");
    o->h.have = o->h.has_snr = 1;
    o->h.snr = x.snr_db;
    o->h.hz = x.dial_hz ? x.dial_hz + (uint32_t)(x.freq_dhz / 10) : 0;
    o->h.ago_s = stn_slot_ago(x.slot_s);
    return 1;
}

static void on_row(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);

    if (f.chat) {
        uint32_t id = row_mc(r);

        f.mc_sel = id && id == f.mc_sel ? 0 : id;
        return;
    }
    {
        uint32_t s = row_seq(r);

        f.sel = s && s == f.sel ? 0 : s;    /* a second touch: unpicked */
    }
}

/* MARS / WSPR: the MarsChat messages or the spots in the list */
/* TX: one WSPR transmission at the next even minute (wspr_tx.h: locked
 * until its bench check, Transmit OFF and the rest refuse; the status
 * line says why); pressed again, stopped */
static void on_tx(lv_event_t *e)
{
    (void)e;
    wspr_tx_request();
}

static void on_view(lv_event_t *e)
{
    (void)e;
    f.chat = !f.chat;
    f.sel = 0;
    f.mc_sel = 0;
    lv_label_set_text(f.view_key, f.chat ? tr(STR_WSPR_WSPR) : tr(STR_WSPR_MARS));
    lv_label_set_text(f.view, f.chat ? tr(STR_WSPR_MARSCHAT) : "");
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

/* dark blue, blue, cyan, yellow, white (as FT8's) */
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

    wspr_rx_audio(x, AUDIO_SPEC_N);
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

/* the calls of the last slot's spots over the waterfall, each at its
 * signal, and the one picked (@picked, its number + 1) from an earlier
 * slot too; where they would overlap, two rows, then the others left
 * out: the one picked first (teal), then the newest. A call heard in
 * one slot only is dim, as in its row. */
static void labels(uint32_t picked)
{
    static struct wspr_spot x[LAB_IN + 1];
    static int cx[LAB_IN + 1], w[LAB_IN + 1], rank[LAB_IN + 1], lx[LAB_IN + 1], lane[LAB_IN + 1];
    static uint32_t num[LAB_IN + 1];
    uint32_t seq = wspr_rx_seq(), slot = 0xFFFFFFFFu;
    int n = 0, shown = 0, have_picked = 0;

    for (uint32_t i = seq; i > 0 && seq - i < LAB_IN; i--) {
        if (wspr_rx_spot(i - 1, &x[n]) || (slot != 0xFFFFFFFFu && x[n].slot_s != slot))
            break;
        slot = x[n].slot_s;
        num[n] = i;
        have_picked |= i == picked;
        n++;
    }
    if (picked && !have_picked && !wspr_rx_spot(picked - 1, &x[n]))
        num[n++] = picked;
    for (int i = 0; i < n; i++) {
        cx[i] = wspr_spot_hz(&x[i]) * WF_W / 3000;
        w[i] = lv_text_get_width(x[i].call, strlen(x[i].call), &ui_font_semi_12, 0) + 2;
        rank[i] = num[i] == picked ? 1000 : -(int)(seq - num[i]);     /* the newest first */
    }
    ui_lanes(n, cx, w, rank, WF_W, 2, 3, lx, lane);
    for (int i = 0; i < n && shown < LABELS; i++) {
        lv_obj_t *o = f.lab[shown];

        if (lane[i] < 0)
            continue;
        lv_label_set_text(o, x[i].call);
        lv_obj_set_pos(o, lx[i], lane[i] * LAB_H);
        lv_obj_set_style_text_color(o, ui_c(num[i] == picked || x[i].heard > 1 ? UI_FG : UI_DIM), 0);
        lv_obj_set_style_bg_color(o, num[i] == picked ? ui_c(SEL_BG) : lv_color_black(), 0);
        lv_obj_set_style_bg_opa(o, num[i] == picked ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        shown++;
    }
    for (int i = shown; i < LABELS; i++)
        lv_obj_add_flag(f.lab[i], LV_OBJ_FLAG_HIDDEN);
    f.lab_slot = n ? slot : 0xFFFFFFFFu;
}

/* the calls gone once their slot is old (wspr_recent: decoding stopped) */
static void labels_age(void)
{
    if (f.lab_slot == 0xFFFFFFFFu || wspr_recent(f.lab_slot, ft8_rx_utc_ms()))
        return;
    for (int i = 0; i < LABELS; i++)
        lv_obj_add_flag(f.lab[i], LV_OBJ_FLAG_HIDDEN);
    f.lab_slot = 0xFFFFFFFFu;
}

static lv_obj_t *cell(lv_obj_t *b, const lv_font_t *font, uint32_t color, lv_align_t align, int x)
{
    lv_obj_t *l = ui_text(b, font, color, "");

    lv_obj_align(l, align, x, 0);
    return l;
}

void wspr_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1 kHz", "2 kHz", "3 kHz" };
    int strip = 2 + WF_H + 14;          /* the waterfall and its scale */
    int w = KEYS_X - 6;
    lv_obj_t *l;

    {
        struct mode_cfg m;              /* the saved TX offset back (job 02); keys nothing */

        mode_cfg_load(&m);
        wspr_tx_set_offset(m.wspr_offset);
    }
    memset(&f, 0, sizeof f);
    f.root = root;
    f.exit = exit;
    f.seq_shown = wspr_rx_seq() + 1;    /* draw at once */
    f.mode_shown = -1;
    f.sel_shown = -1;
    f.chat_shown = -1;
    f.lab_slot = 0xFFFFFFFFu;
    if (!palette[255])
        make_palette();
    if (!wf_px)
        wf_px = page_mem_take(WF_BYTES, "WSPR waterfall");
    /* the frequency on the title's line, as FT8's */
    f.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(f.freq, 8, 2);
    f.mode = ui_text(root, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(f.mode, 92, 2);
    f.view = ui_text(root, &ui_font_bold_16, UI_VIOLET, "");   /* "MarsChat" in that view */
    lv_obj_set_pos(f.view, 136, 2);
    if (wf_px) {
        memset(wf_px, 0, WF_BYTES);
        f.wf = lv_canvas_create(root);
        lv_canvas_set_buffer(f.wf, wf_px, WF_W, WF_H, LV_COLOR_FORMAT_RGB565);
    } else {                            /* the place kept: the calls over it */
        f.wf = ui_box(root, 0, 0, WF_W, WF_H);
        lv_obj_center(ui_text(f.wf, &ui_font_semi_12, UI_RED, tr(STR_WSPR_NOT_ENOUGH_MEMORY_FOR)));
    }
    lv_obj_set_pos(f.wf, WF_X, top + 2);
    for (int i = 0; i < 4; i++) {       /* under it, each at its place: 0, 1, 2, 3 kHz */
        int x = WF_X + i * WF_W / 3, lw = lv_text_get_width(scale[i], strlen(scale[i]), &ui_font_semi_12, 0);

        l = ui_text(root, &ui_font_semi_12, UI_DIM, scale[i]);
        lv_obj_set_pos(l, i == 0 ? x : i == 3 ? x - lw : x - lw / 2, top + 2 + WF_H);
    }
    l = ui_box(root, WF_X + BAND_LO * WF_W / 3000, top + 2 + WF_H, (BAND_HI - BAND_LO) * WF_W / 3000, 3);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);           /* WSPR's 200 Hz, green */
    lv_obj_set_style_bg_color(l, ui_c(UI_GREEN), 0);
    f.over = ui_box(root, WF_X, top + 2, WF_W, WF_H);      /* the calls; not touched */
    for (int i = 0; i < LABELS; i++) {
        l = ui_text(f.over, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_style_bg_color(l, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_50, 0);
        lv_obj_set_style_pad_hor(l, 1, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        f.lab[i] = l;
    }
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b = ui_box(root, 0, top + strip + r * ROW_H, w, ROW_H);

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        stn_touch(b, STN_HOLD, pick_row, r);
        f.row[r] = b;
        f.time[r] = cell(b, &ui_font_semi_12, UI_DIM, LV_ALIGN_LEFT_MID, 6);           /* UTC hh:mm */
        f.snr[r] = cell(b, &ui_font_semi_12, UI_DIM, LV_ALIGN_RIGHT_MID, -(w - 78));   /* "-23 dB" */
        f.hz[r] = cell(b, &ui_font_semi_12, UI_DIM, LV_ALIGN_RIGHT_MID, -(w - 114));   /* audio Hz */
        f.call[r] = cell(b, &ui_font_bold_16, UI_CYAN, LV_ALIGN_LEFT_MID, 122);
        f.grid[r] = cell(b, &ui_font_semi_14, UI_FG, LV_ALIGN_LEFT_MID, 194);
        f.dbm[r] = cell(b, &ui_font_semi_12, UI_DIM, LV_ALIGN_LEFT_MID, 236);           /* "37 dBm" */
        f.path[r] = cell(b, &ui_font_semi_12, UI_FG, LV_ALIGN_RIGHT_MID, -6);          /* km, bearing */
        f.text[r] = cell(b, &ui_font_semi_14, UI_FG, LV_ALIGN_LEFT_MID, 156);          /* MarsChat text */
        lv_obj_set_width(f.text[r], w - 162);
        lv_label_set_long_mode(f.text[r], LV_LABEL_LONG_DOT);
        lv_obj_add_flag(f.text[r], LV_OBJ_FLAG_HIDDEN);
    }
    f.status = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(f.status, 8, top + strip + ROWS * ROW_H + 2);
    key(top + 2, 36, on_tune, tr(STR_WSPR_TUNE), UI_FG);
    f.view_key = ui_text(key(top + 44, 36, on_view, 0, 0), &ui_font_bold_16, UI_VIOLET, tr(STR_WSPR_MARS));
    lv_obj_center(f.view_key);
    key(top + 86, 36, on_tx, tr(STR_WSPR_TX), UI_RED);
    ui_return_icon(key(top + 172, UI_POPUP_RETURN_H, on_return, 0, 0));
    wspr_rx_on(1);
}

static void status_text(char *t, int size)
{
    struct wspr_rx_status s;
    char last[40] = "";
    unsigned long hh, mm;

    if (wspr_tx_status(t, size))
        return;                         /* transmitting, waiting to, or what became of it */
    wspr_rx_status(&s);
    hh = (unsigned long)(s.slot_s / 3600), mm = (unsigned long)(s.slot_s / 60 % 60);
    if (s.last_n >= 0 && s.last_mc > 0)
        lv_snprintf(last, sizeof last, tr(STR_WSPR_LAST_MARSCHAT_IN_S), s.last_n, s.last_mc,
                    (unsigned long)(s.last_ms / 1000), (unsigned long)(s.last_ms / 100 % 10));
    else if (s.last_n >= 0)
        lv_snprintf(last, sizeof last, tr(STR_WSPR_LAST_IN_S), s.last_n, (unsigned long)(s.last_ms / 1000),
                    (unsigned long)(s.last_ms / 100 % 10));
    if (s.state == WSPR_RX_BUSY && ft8_rx_background())
        lv_snprintf(t, size, tr(STR_WSPR_FT8_IN_BACKGROUND_GIVING));  /* its slot's decode ending */
    else if (s.state == WSPR_RX_BUSY)
        lv_snprintf(t, size, tr(STR_WSPR_FT8_IS_RUNNING_CLOSE));
    else if (radio.mode != RADIO_USB && radio.mode != RADIO_LSB)
        lv_snprintf(t, size, tr(STR_WSPR_WSPR_IS_USB_PRESS));
    else if (!radio.squelch_open)
        lv_snprintf(t, size, tr(STR_WSPR_THE_SQUELCH_IS_CLOSED));
    else if (s.state == WSPR_RX_NO_TASK)
        lv_snprintf(t, size, "%s", HEAP_NO_ROOM);
    else if (s.state == WSPR_RX_NO_TIME)
        lv_snprintf(t, size, tr(STR_WSPR_NO_UTC_TIME_THE));
    else if (s.state == WSPR_RX_WAITING)
        lv_snprintf(t, size, tr(STR_WSPR_NEXT_SLOT_IN_S), s.wait_s, last);
    else if (s.state == WSPR_RX_DECODING)
        lv_snprintf(t, size, tr(STR_WSPR_DECODING), hh, mm, last);
    else if (s.state == WSPR_RX_LISTENING)
        lv_snprintf(t, size, tr(STR_WSPR_OF_120_S), hh, mm, (unsigned long)s.heard_s, last);
    else
        t[0] = 0;
    if (s.lost && (int)strlen(t) < size - 16)
        lv_snprintf(t + strlen(t), size - (int)strlen(t), tr(STR_WSPR_MISSED), (unsigned long)s.lost);
}

/* the spot picked: its RF frequency (the signal's centre), time, slots */
static void sel_text(char *t, int size, const struct wspr_spot *x)
{
    uint32_t hz = x->dial_hz + (uint32_t)wspr_spot_hz(x);
    int dt = x->dt_ds < 0 ? -x->dt_ds : x->dt_ds;

    char n[24] = "once (unconfirmed)";

    if (x->heard > 1)
        lv_snprintf(n, sizeof n, tr(STR_WSPR_IN_SLOTS), x->heard);
    lv_snprintf(t, size, tr(STR_WSPR_MHZ_DT_S), x->call, x->grid, (unsigned long)(hz / 1000000),
                (unsigned long)(hz % 1000000), x->dt_ds < 0 ? '-' : '+', dt / 10, dt % 10, n);
}

static void show_status(const char *t, int picked)
{
    if (strcmp(t, f.status_shown)) {
        lv_snprintf(f.status_shown, sizeof f.status_shown, "%s", t);
        lv_label_set_text(f.status, t);
        lv_obj_set_style_text_color(f.status, ui_c(picked ? UI_FG : UI_DIM), 0);
    }
}

/* the message picked: its station (frequency and slots), frames, and the
 * station's last report of the other side */
static void mc_sel_text(char *t, int size, const struct sbx_marschat_msg *m)
{
    struct sbx_marschat_station s;
    char rep[24] = "";
    const char *half = "";

    if (!wspr_rx_mc_station(m->station, &s)) {
        half = s.halves == 1 ? tr(STR_WSPR_EVEN) : s.halves == 2 ? tr(STR_WSPR_ODD) : "";
        if (s.flags & SBX_MARSCHAT_REPORT)
            lv_snprintf(rep, sizeof rep, tr(STR_WSPR_HEARS_DB), s.rep_snr_db);
    }
    lv_snprintf(t, size, tr(STR_WSPR_HZ_FRAME_LOST), m->station, half, (int)(m->freq_dhz + 22) / 10,
                m->frames, m->frames == 1 ? "" : "s", m->lost,
                (m->flags & SBX_MARSCHAT_DONE) ? "" : tr(STR_WSPR_MORE_TO_COME), rep);
}

/* the MarsChat view: the messages, the newest first: UTC of the newest
 * frame, SNR, Hz, the station's label and the text (the one picked
 * scrolls to show all of it). A message still coming is amber, one with
 * frames lost dim; control frames violet. */
static void chat_update(void)
{
    struct sbx_marschat_msg m;
    char t[120];
    uint32_t ch = wspr_rx_mc_changes();
    int sel_row = -1, any = !wspr_rx_mc_msg(0, &m);

    for (int r = 0; r < ROWS; r++)
        if (f.mc_sel && row_mc(r) == f.mc_sel)
            sel_row = r;
    if (f.mc_sel && sel_row < 0)
        f.mc_sel = 0;                   /* gone off the bottom */
    if (f.mc_sel && !wspr_rx_mc_msg(sel_row, &m))
        mc_sel_text(t, sizeof t, &m);
    else
        status_text(t, sizeof t);
    show_status(t, f.mc_sel != 0);
    if (f.chat_shown == 1 && ch == f.mc_shown && sel_row == f.sel_shown)
        return;
    f.chat_shown = 1;
    f.mc_shown = ch;
    f.sel_shown = sel_row;
    for (int r = 0; r < ROWS; r++) {
        uint32_t c = UI_FG;

        lv_obj_set_style_bg_opa(f.row[r], r == sel_row ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_label_set_text(f.grid[r], "");
        lv_label_set_text(f.dbm[r], "");
        lv_label_set_text(f.path[r], "");
        lv_obj_clear_flag(f.text[r], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_long_mode(f.text[r], r == sel_row ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
        if (wspr_rx_mc_msg(r, &m)) {
            lv_label_set_text(f.time[r], "");
            lv_label_set_text(f.snr[r], "");
            lv_label_set_text(f.hz[r], "");
            lv_label_set_text(f.call[r], "");
            lv_label_set_text(f.text[r], !any && r == 0 ? tr(STR_WSPR_NO_MARSCHAT_HEARD_YET) : "");
            lv_obj_set_style_text_color(f.text[r], ui_c(UI_DIM), 0);
            continue;
        }
        lv_snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)(m.last_s / 3600), (unsigned long)(m.last_s / 60 % 60));
        lv_label_set_text(f.time[r], t);
        lv_snprintf(t, sizeof t, "%+d dB", m.snr_db);
        lv_label_set_text(f.snr[r], t);
        lv_snprintf(t, sizeof t, "%d", (int)(m.freq_dhz + 22) / 10);     /* the centre */
        lv_label_set_text(f.hz[r], t);
        lv_snprintf(t, sizeof t, "#%u", m.station);
        lv_label_set_text(f.call[r], t);
        lv_obj_set_style_text_color(f.call[r], ui_c(UI_CYAN), 0);
        if (m.what == SBX_MARSCHAT_ENCRYPTED)
            lv_snprintf(t, sizeof t, tr(STR_WSPR_ENCRYPTED_NOT_SHOWN));
        else
            lv_snprintf(t, sizeof t, "%s%s", (m.flags & SBX_MARSCHAT_CYRILLIC) ? tr(STR_WSPR_CYR) : "", m.text);
        if (m.what != SBX_MARSCHAT_TEXT)
            c = UI_VIOLET;
        else if (!(m.flags & SBX_MARSCHAT_DONE))
            c = UI_AMBER;
        else if (m.lost)
            c = UI_DIM;
        lv_label_set_text(f.text[r], t);
        lv_obj_set_style_text_color(f.text[r], ui_c(c), 0);
    }
}

void wspr_ui_update(void)
{
    char t[80];
    uint32_t seq;
    int sel_row = -1;

    wspr_tx_poll();                     /* the even minute's start, the end */
    if (!f.root)
        return;
    if (tuned_hz() != f.hz_shown) {
        uint32_t hz = f.hz_shown = tuned_hz();

        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(f.freq, t);
    }
    if (radio.mode != f.mode_shown) {
        f.mode_shown = radio.mode;
        lv_label_set_text(f.mode, radio.mode == RADIO_USB ? "USB" : radio.mode == RADIO_LSB ? "LSB" : "");
    }
    if (xTaskGetTickCount() - f.wf_at >= pdMS_TO_TICKS(WF_MS)) {
        f.wf_at = xTaskGetTickCount();
        waterfall_row();
    }
    labels_age();
    if (f.chat) {
        chat_update();
        return;
    }
    seq = wspr_rx_seq();
    if (f.chat_shown) {                 /* back from the MarsChat view: the spots drawn afresh */
        f.chat_shown = 0;
        f.seq_shown = seq + 1;
        for (int r = 0; r < ROWS; r++)
            lv_obj_add_flag(f.text[r], LV_OBJ_FLAG_HIDDEN);
    }
    for (int r = 0; r < ROWS; r++)
        if (f.sel && row_seq(r) == f.sel)
            sel_row = r;
    if (f.sel && sel_row < 0)
        f.sel = 0;                      /* gone off the bottom */
    {
        struct wspr_spot x;

        if (f.sel && !wspr_rx_spot(f.sel - 1, &x))
            sel_text(t, sizeof t, &x);
        else
            status_text(t, sizeof t);
        show_status(t, f.sel != 0);
    }
    if (seq == f.seq_shown && sel_row == f.sel_shown)
        return;
    f.seq_shown = seq;
    f.sel_shown = sel_row;
    for (int r = 0; r < ROWS; r++) {    /* the newest first */
        struct wspr_spot x;
        uint32_t s = row_seq(r);

        lv_obj_set_style_bg_opa(f.row[r], r == sel_row ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        if (!s || wspr_rx_spot(s - 1, &x)) {
            lv_label_set_text(f.time[r], "");
            lv_label_set_text(f.snr[r], "");
            lv_label_set_text(f.hz[r], "");
            lv_label_set_text(f.call[r], "");
            lv_label_set_text(f.grid[r], "");
            lv_label_set_text(f.dbm[r], "");
            lv_label_set_text(f.path[r], "");
            continue;
        }
        lv_snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)(x.slot_s / 3600),
                    (unsigned long)(x.slot_s / 60 % 60));
        lv_label_set_text(f.time[r], t);
        lv_snprintf(t, sizeof t, "%+d dB", x.snr_db);
        lv_label_set_text(f.snr[r], t);
        lv_snprintf(t, sizeof t, "%d", wspr_spot_hz(&x));      /* the centre */
        lv_label_set_text(f.hz[r], t);
        lv_label_set_text(f.call[r], x.call);
        lv_obj_set_style_text_color(f.call[r], ui_c(x.heard > 1 ? UI_CYAN : UI_DIM), 0);
        lv_label_set_text(f.grid[r], x.grid);
        lv_snprintf(t, sizeof t, "%d dBm", x.dbm);
        lv_label_set_text(f.dbm[r], t);
        if (x.km >= 0)
            lv_snprintf(t, sizeof t, "%ld km %d\xC2\xB0", (long)x.km, x.deg);
        else
            t[0] = 0;
        lv_label_set_text(f.path[r], t);
    }
    labels(f.sel);
}

void wspr_ui_dial(int steps)
{
    uint32_t seq = wspr_rx_seq(), (*row)(int) = f.chat ? row_mc : row_seq, *sel = f.chat ? &f.mc_sel : &f.sel;
    int r = -1;

    for (int i = 0; i < ROWS; i++)
        if (*sel && row(i) == *sel)
            r = i;
    r = r < 0 ? (steps > 0 ? 0 : ROWS - 1) : r + steps;     /* clockwise: down the list */
    if (r < 0)
        r = 0;
    if (r > ROWS - 1)
        r = ROWS - 1;
    while (r > 0 && !row(r))
        r--;
    *sel = f.chat || seq ? row(r) : 0;
}

void wspr_ui_closed(void)
{
    f.root = 0;
    wspr_tx_cancel();                   /* nobody left to see it: stopped */
    wspr_rx_on(0);
    vPortFree(wf_px);                   /* the canvas, gone with the root, no longer draws it */
    wf_px = 0;
}
