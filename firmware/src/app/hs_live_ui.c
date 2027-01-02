/* DV GW > LIVE: see hs_live_ui.h. It reads the hotspot's state and turns its
 * switches; it has no way to the transmitter (tools/test_tx_paths.py). */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cfg_file.h"
#include "cp_tune.h"
#include "heap_room.h"
#include "hotspot.h"
#include "hotspot_tx.h"
#include "hotspot_ui.h"
#include "hs_air.h"
#include "hs_live.h"
#include "hs_live_ui.h"
#include "hs_net.h"
#include "hs_save.h"
#include "hs_save_ui.h"
#include "hs_set.h"
#include "ids.h"
#include "lang.h"
#include "lib.h"
#include "mem_extra.h"
#include "menu_ui.h"
#include "net_audio.h"
#include "nt.h"
#include "popup.h"
#include "prefix.h"
#include "radio.h"
#include "rptdir_ui.h"
#include "scout_run.h"
#include "sd_paths.h"
#include "settings.h"
#include "station.h"
#include "stn_touch.h"
#include "theme.h"
#include "tx_guard.h"
#include "utc_clock.h"
#include "world_draw.h"
#include "world_file.h"

/* STR_HSL_TEXTS, a line each (one text: ShackBox's own table is full) */
enum { T_LIVE, T_TERMINAL, T_START, T_NONE, T_GAPS, T_HOW };

#define FAVS     5                      /* the saved setups on the page; SAVED has them all */
#define FAV_W    78
#define MAP_Y    26
#define MAP_TOP  14                     /* the map's first row shown: 76 N */
#define MAP_H    124                    /* ... to 48 S */
#define SIDE_X   (WMAP_W + 4)
#define SIDE_W   (LV_HOR_RES - SIDE_X - 2)
#define SIDE_END 164                    /* the last calls end here */
#define LAST_H   20
#define LASTS    4
#define WHO_X    184
#define CALL_RED 0xFF5A6E               /* as CLOCK's digital voice dots */

struct named {                          /* an ID looked up (ids.h) */
    uint32_t id;
    char call[HS_CALL_LEN], name[HS_NAME_LEN], place[32];
};

struct live {
    lv_obj_t *root, *panel, *map, *note, *fav[FAVS], *fav_t[FAVS], *none;
    lv_obj_t *utc, *local, *net_t[3], *last[LASTS], *last_t[LASTS];
    lv_obj_t *status, *call, *who, *more, *mode_k[3];
    lv_obj_t *ask, *rpt, *saved;       /* over it: START's question, RPT DIR, SAVED */
    char asked[HSL_ASKED];              /* what the question shows (hsl_asked) */
    int top, h;
    struct hs_saved fav_v[HS_SAVED_MAX];
    int fav_n;
    char *buf;                          /* lent to cfg_file.h while it reads */
    struct hs_status s;
    struct hotspot_nets nets;
    struct hsl_row row[HSL_ROWS], sel;
    int n, have_sel, on;                /* @on: the newest call was on, as last looked at */
    uint32_t on_since;
    struct named named[HSL_ROWS];
    int named_next;
    struct ids_info id;
    uint32_t shown, heard_seq, second;
    int file_state;
};
static struct live *u;

/* where the radio was before START took it to the hotspot's frequency: kept
 * when the page closes. have 0: nothing to put back */
static struct {
    uint8_t have, due;                  /* due: HOTSPOT was left */
    uint8_t mode, hot_mode;             /* RADIO_* */
    uint32_t hz, hot_hz;
    struct mem_extra_vfo extra, put;    /* @put: as START left them, to see what is changed by hand since */
} before;

static const char *text(int i, char *out, int size)
{
    return hsl_line(tr(STR_HSL_TEXTS), i, out, size);
}

const char *hs_live_ui_name(void)
{
    static char t[24];

    return text(T_LIVE, t, sizeof t);
}

static uint32_t now_s(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 1000;
}

/* --------------------------------------------------------- the mode key */

static int takes(int mode, uint32_t hz)
{
    return radio_can_tune(hz) && radio_mode_ok(mode, hz);
}

/* @hz in @mode as the band plan and the licence class go: TXG_OK (0), or why
 * not. Asked only, to say it before START: every key-up asks for itself */
static int shut(int mode, uint32_t hz)
{
    return tx_guard_freq(hz, mode, 0);
}

/* what START needs: HSL_OK, or the reason into @t */
static int missing(const struct settings *s, char *t, int size)
{
    static const uint16_t id[HSM_N] = { STR_MENU_MY_CALL, STR_MENU_DMR_ID, STR_MENU_MY_CALL, STR_MENU_P25_ID,
                                        STR_MENU_NXDN_ID, STR_MENU_MY_CALL };       /* HSM_* */
    char call[STATION_CALL_MAX + 1], f[16];
    struct hsl_radio r;
    int sub, n;

    memset(&r, 0, sizeof r);
    r.enabled = tx_guard_enabled() == TXG_ENABLE_ON;
    r.unlocked = hotspot_tx_unlocked() == 1;
    r.fm_unlocked = hotspot_fm_unlocked() == 1;
    r.started = u->s.started == 1;
    r.scout = scout_run_running() != 0;
    r.ptt_taken = na_owner() != NA_NONE;
    r.call_ok = !station_call(s->ft8_call, call, sizeof call);
    r.lacks = (uint8_t)(hs_air_lacks(s->my_call, s->dmr_id, s->nxdn_id, s->p25_id) | (r.call_ok ? 0 : HSM_BIT(HSM_FM)));
    r.n96 = radio.mode == RADIO_NXDN96;
    r.takes = takes;
    r.shut = shut;
    n = hsl_need(s, &r, &sub);
    t[0] = 0;
    switch (n) {
    case HSL_N_TASK:   lv_snprintf(t, (unsigned)size, "%s", tr(STR_HOTSPOT_COULD_NOT_START_NO)); break;
    case HSL_N_SCOUT:  lv_snprintf(t, (unsigned)size, "%s", tr(STR_HOTSPOT_SCOUT_IS_RUNNING)); break;
    case HSL_N_PTT:    lv_snprintf(t, (unsigned)size, "%s", nt_why_text(NTW_PTT_TAKEN)); break;
    case HSL_N_CALL:   lv_snprintf(t, (unsigned)size, "%s", tr(STR_HOTSPOT_SET_MY_CALL_FIRST)); break;
    case HSL_N_ROUTE:
        lv_snprintf(t, (unsigned)size, "%s", sub == HSW_TX_LOCKED ? tr(STR_HOTSPOT_TX_LOCKED_BENCH_CHECK) : hs_why_text(sub));
        break;
    case HSL_N_TX_OFF: lv_snprintf(t, (unsigned)size, "%s", tr(STR_HOTSPOT_RFW_TX_OFF)); break;
    case HSL_N_FREQ:   lv_snprintf(t, (unsigned)size, "%s", tr(STR_HOTSPOT_RFW_NO_FREQ)); break;
    case HSL_N_BAND:
        lv_snprintf(t, (unsigned)size, "%s", sub == TXG_OUT_OF_BAND ? tr(STR_HOTSPOT_RFW_BAND) : tx_guard_why_text(sub));
        break;
    case HSL_N_ID:
        lv_snprintf(t, (unsigned)size, tr(STR_RADIO_NO_SET_DV_MY), tr_id(id[sub < HSM_N ? sub : 0]));
        break;
    case HSL_N_TUNE:
        hs_set_text(s, HSF_FREQ, f, sizeof f);
        lv_snprintf(t, (unsigned)size, tr(STR_RPTDIR_CANNOT_TUNE), f);
        break;
    }
    return n;
}

static int put_switches(struct settings *s, void *arg)
{
    (void)arg;
    return hsl_air_off(s);
}

/* RELAY and RF TX off, START's and SETUP's saved ones: 0, or -1 when the
 * settings did not take it (a loaded copy waits for the restart) */
static int air_off(void)
{
    uint8_t relay, rf_tx;

    hotspot_live_stop(HS_LIVE_BOTH);
    settings_update(put_switches, 0);
    SETTINGS_FIELD(hsx_relay, &relay);
    SETTINGS_FIELD(hsx_rf_tx, &rf_tx);
    return relay || rf_tx ? -1 : 0;
}

static uint32_t asked_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;    /* where it goes, if it is not there yet */
}

/* START's channel: no shift, no split, no tone */
static struct mem_ch hot_ch(uint32_t hz, int mode)
{
    struct mem_ch c;

    memset(&c, 0, sizeof c);
    c.hz = hz;
    c.mode = (int8_t)mode;
    return c;
}

/* the radio to the hotspot's FREQ in its TX MODE, simplex, as RPT DIR tunes
 * to a repeater: 0, or -1 with why not said. Receiving: nothing is asked of
 * the transmitter */
static int tune_hotspot(const struct settings *s)
{
    struct mem_ch c, was;
    char t[80], f[16];
    uint32_t hz = asked_hz();
    int mode = radio.mode, on_channel = cp_tune_channel() != 0;

    c = hot_ch(s->hsx_rx_hz, hsl_radio_mode(s, mode == RADIO_NXDN96));
    if (mem_extra_busy()) {
        menu_ui_note(tr(STR_CP_TRANSMITTING));
        return -1;
    }
    if (!takes(c.mode, c.hz) || cp_tune_leave(c.hz, c.mode)) {
        hs_set_text(s, HSF_FREQ, f, sizeof f);
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_CANNOT_TUNE), f);
        menu_ui_note(t);
        return -1;
    }
    before.due = 0;
    if (on_channel || !hz) {
        before.have = 0;                /* a code plug channel: picked again by hand */
    } else if (!before.have || hz != before.hot_hz) {
        mem_extra_vfo_save(&before.extra, &c);  /* also on FREQ already: its shift, SPLIT and tone go */
        before.hz = hz;
        before.mode = (uint8_t)mode;
        before.have = 1;
    } else {                            /* START again, there since the last one */
        was = hot_ch(before.hot_hz, before.hot_mode);
        mem_extra_vfo_keep(&before.extra, &before.put, &was);
    }
    before.hot_hz = c.hz;
    before.hot_mode = (uint8_t)c.mode;
    radio_request(c.hz, c.mode);
    radio_cp_hand = 1;
    mem_extra_apply(&c);
    mem_extra_vfo_save(&before.put, &c);
    return 0;
}

/* HOTSPOT left: the frequency and mode of before, once nothing transmits;
 * not when the operator has tuned elsewhere since, and nothing over a shift,
 * tone or route he changed since. With RF MODE AUTO and the radio on FREQ
 * already at START, it was AUTO that had put it there, and AUTO takes it home:
 * a request from here it would take for the operator's (hs_tune.h), and stay */
static void give_back(void)
{
    struct mem_ch c;
    uint8_t rf_auto;
    int by_auto;

    if (!before.due || mem_extra_busy() || hotspot_air_busy())
        return;
    before.due = 0;
    if (!before.have)
        return;
    before.have = 0;
    SETTINGS_FIELD(hsx_rf_auto, &rf_auto);
    by_auto = before.hz == before.hot_hz && rf_auto == HSX_RF_AUTO;
    if (cp_tune_channel())
        return;
    if (!by_auto && (asked_hz() != before.hot_hz || !takes(before.mode, before.hz) || cp_tune_leave(before.hz, before.mode)))
        return;
    c = hot_ch(before.hot_hz, before.hot_mode);
    mem_extra_vfo_keep(&before.extra, &before.put, &c);
    if (!by_auto) {
        radio_request(before.hz, before.mode);
        radio_cp_hand = 1;
    }
    mem_extra_vfo_back(&before.extra);
}

static void ask_close(void)
{
    if (u->ask)
        lv_obj_delete_async(u->ask);
    u->ask = 0;
}

static void ask_open(void);

static int mode_now(void)
{
    struct settings s;
    int m;

    settings_get(&s);
    m = hsl_mode_of(&s, hotspot_live_on(), u->s.link_on, nt_is_on());
    memset(&s, 0, sizeof s);            /* the password in it */
    return m;
}

static void go_radio(void)
{
    nt_set_on(0);
    hotspot_link(0);
    air_off();
    before.due = 1;
    give_back();
}

static void go_terminal(void)
{
    struct nt_status n;

    if (!u->s.link_on && scout_run_running()) {
        menu_ui_note(tr(STR_HOTSPOT_SCOUT_IS_RUNNING));
        return;
    }
    if (air_off()) {                    /* first: nothing goes on the air from here */
        menu_ui_note(tr(STR_HSP_NOT_SAVED));
        return;
    }
    before.due = 1;
    give_back();
    nt_set_on(1);
    if (!nt_is_on()) {
        nt_status(&n);
        menu_ui_note(nt_why_text(n.why));
        return;
    }
    hotspot_link(1);
}

/* START touched: looked at again, then the radio there, then LINK with RELAY
 * and RF TX, for now: nothing of it is saved */
static void on_start(lv_event_t *e)
{
    struct settings s;
    char t[HSL_ASKED];
    int r;

    (void)e;
    settings_get(&s);
    hsl_asked(&s, t, sizeof t);
    if (strcmp(t, u->asked)) {          /* changed since it was shown (the web page, the console): shown again */
        memset(&s, 0, sizeof s);
        ask_open();
        return;
    }
    r = missing(&s, t, sizeof t);
    if (r == HSL_OK)
        r = tune_hotspot(&s) ? -1 : 0;
    else
        menu_ui_note(t);
    memset(&s, 0, sizeof s);            /* the password in it */
    if (r)
        return;
    ask_close();
    nt_set_on(0);                       /* the PTT is the transmitter's again */
    if (hotspot_live_start())
        menu_ui_note(tr(STR_HOTSPOT_COULD_NOT_START_NO));
    u->shown = 0;
}

static void on_cancel(lv_event_t *e)
{
    (void)e;
    ask_close();
}

static lv_obj_t *key(lv_obj_t *on, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const lv_font_t *f,
                     const char *t, lv_obj_t **txt)
{
    lv_obj_t *b = ui_box(on, x, y, w, h), *l;
    lv_point_t size;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)id);
    lv_text_get_size(&size, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    l = ui_text(b, size.x > w - 6 ? &ui_font_semi_12 : f, UI_FG, t);    /* (Japanese names are wider) */
    lv_obj_center(l);
    if (txt)
        *txt = l;
    return b;
}

static lv_obj_t *label(lv_obj_t *on, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(on, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}

/* what HOTSPOT would do, what is missing, and START */
static void ask_open(void)
{
    static const uint8_t field[] = { HSF_FREQ, HSF_TXMODE, HSF_POWER, HSF_TOT };    /* HSL_A_FREQ on */
    struct settings s;
    char t[128], v[144];                /* Japanese: 3 bytes a letter */
    lv_obj_t *l, *k;
    int why, y = 30;

    ask_close();
    settings_get(&s);
    why = missing(&s, t, sizeof t);
    hsl_asked(&s, u->asked, sizeof u->asked);
    memset(&s, 0, sizeof s);            /* the password in it */
    u->ask = ui_box(u->panel, 20, MAP_Y - 4, LV_HOR_RES - 40, 180);
    ui_panel_style(u->ask, 8, UI_PANEL, UI_PANEL_HI, UI_CYAN);
    lv_obj_add_flag(u->ask, LV_OBJ_FLAG_CLICKABLE);     /* touches stop here */
    lv_obj_set_pos(ui_text(u->ask, &ui_font_bold_16, UI_FG, tr(STR_MENU_HOTSPOT)), 14, 8);
    lv_label_set_text(label(u->ask, 134, 10, LV_HOR_RES - 40 - 134 - 10, &ui_font_semi_14, UI_CYAN), hsl_line(u->asked, HSL_A_NET, v, sizeof v));
    for (unsigned i = 0; i < sizeof field; i++) {
        l = label(u->ask, 14 + (int)(i % 2) * 212, y + (int)(i / 2) * 20, 204, &ui_font_semi_14, UI_FG);
        lv_label_set_text_fmt(l, "%s  %s", hs_set_name(field[i]), hsl_line(u->asked, HSL_A_FREQ + (int)i, v, sizeof v));
    }
    lv_label_set_text(label(u->ask, 14, 72, LV_HOR_RES - 68, &ui_font_semi_14, UI_AMBER), tr(STR_HOTSPOT_RF_TX_ON));
    l = label(u->ask, 14, 90, LV_HOR_RES - 68, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(l, text(T_HOW, v, sizeof v));
    l = ui_text(u->ask, &ui_font_bold_16, UI_RED, t);
    lv_obj_set_pos(l, 14, 108);
    lv_obj_set_width(l, LV_HOR_RES - 68);
    k = key(u->ask, LV_HOR_RES - 40 - 2 * 110, 134, 100, UI_POPUP_RETURN_H, on_start, 0, &ui_font_bold_16,
            text(T_START, v, sizeof v), &l);
    if (why != HSL_OK) {
        lv_obj_set_style_text_color(l, ui_c(UI_DIM), 0);
        ui_tile_style(k, UI_TILE_OFF);
        lv_obj_remove_flag(k, LV_OBJ_FLAG_CLICKABLE);
    }
    ui_return_icon(key(u->ask, LV_HOR_RES - 40 - 110, 134, 100, UI_POPUP_RETURN_H, on_cancel, 0, &ui_font_semi_14, "", 0));
}

static void on_mode(lv_event_t *e)
{
    int want = (int)(intptr_t)lv_event_get_user_data(e), now;

    hotspot_status(&u->s);
    now = mode_now();
    if (want != HSL_HOTSPOT)
        ask_close();
    if (want == HSL_RADIO)
        go_radio();                     /* also when lit: everything off for certain */
    else if (want == now)
        return;
    else if (want == HSL_TERMINAL)
        go_terminal();
    else
        ask_open();
    u->shown = 0;
}

/* ------------------------------------------------------ the saved setups */

static void fav_draw(void)
{
    struct settings s;

    lv_label_set_text(u->none, u->fav_n || u->buf ? "" : tr(STR_HSS_EMPTY));
    settings_get(&s);
    for (int i = 0; i < FAVS; i++) {
        int on = i < u->fav_n;

        if (!on) {
            lv_obj_add_flag(u->fav[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u->fav[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(u->fav_t[i], u->fav_v[i].name);
        ui_tile_style(u->fav[i], hs_saved_is(&s, &u->fav_v[i]) ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    memset(&s, 0, sizeof s);            /* the password in it */
}

static void fav_read(void)
{
    if (u->buf || !heap_room(HS_SAVED_FILE) || !(u->buf = pvPortMalloc(HS_SAVED_FILE)))
        return;                         /* none shown: SAVED has its own say */
    cfg_file_read(SDF_HOTSETS, u->buf, HS_SAVED_FILE);
}

static void fav_drop(void)
{
    if (!u->buf)
        return;
    cfg_file_cancel();
    vPortFree(u->buf);
    u->buf = 0;
}

static void fav_poll(void)
{
    int st, bad;

    if (u->saved && !hs_save_ui_is_open()) {
        lv_obj_delete(u->saved);
        u->saved = 0;
        u->shown = 0;
        fav_read();                     /* one may be new, or gone */
    }
    if (!u->buf || (st = cfg_file_state()) == CFG_F_BUSY)
        return;
    u->fav_n = st == CFG_F_READ ? hs_saved_read(u->buf, u->fav_v, &bad) : 0;
    fav_drop();                         /* (a file that did not read: SAVED says why) */
    fav_draw();
}

/* a saved setup taken, as SAVED's USE: the network, its server and talk
 * group; no switch, nothing of the transmitter */
static void on_fav(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;
    const char *why;

    if (i >= u->fav_n)
        return;
    ask_close();                        /* (its question was for the network of before) */
    settings_get(&s);
    why = hs_saved_use(&s, &u->fav_v[i]);
    if (!why)
        settings_set(&s);
    memset(&s, 0, sizeof s);
    if (why)
        menu_ui_note(why);
    fav_draw();
    u->shown = 0;
}

/* a page of its own over this one, its title bar as @title */
static lv_obj_t *cover(const char *title)
{
    lv_obj_t *o = ui_box(u->root, 0, 0, LV_HOR_RES, u->h), *bar;

    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, ui_c(UI_BG0), 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);  /* touches stop here */
    bar = ui_box(o, 0, 0, LV_HOR_RES, u->top);
    ui_panel_style(bar, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_center(ui_text(bar, &ui_font_bold_16, UI_FG, title));
    return o;
}

static void on_saved(lv_event_t *e)
{
    (void)e;
    ask_close();
    fav_drop();                         /* one file at a time: SAVED reads it now */
    u->saved = cover(tr(STR_HSS_SAVED));
    hs_save_ui_open(u->saved, u->top, u->h);
}

/* ----------------------------------------------------------- RPT DIR */

static void rpt_close(void)
{
    if (!u || !u->rpt)
        return;
    rptdir_ui_closed();
    lv_obj_delete_async(u->rpt);
    u->rpt = 0;
    u->shown = 0;
}

static void on_rpt(lv_event_t *e)
{
    (void)e;
    ask_close();
    u->rpt = cover(tr(STR_MENU_RPTDIR));
    rptdir_ui_build(u->rpt, u->top, rpt_close);
}

/* ----------------------------------------------------------- the calls */

/* @id's line of IDS.BIN, asked for once; 0 not known (yet) */
static const struct named *who_is(uint32_t id)
{
    struct named *n;
    int r;

    for (int i = 0; i < HSL_ROWS; i++)
        if (u->named[i].id == id)
            return &u->named[i];
    if ((r = ids_get(id, &u->id)) < 0) {
        ids_want(id);
        return 0;
    }
    n = &u->named[u->named_next];
    u->named_next = (u->named_next + 1) % HSL_ROWS;
    memset(n, 0, sizeof *n);
    n->id = id;
    if (r == 1) {
        lv_snprintf(n->call, sizeof n->call, "%s", u->id.callsign);
        lv_snprintf(n->name, sizeof n->name, "%s", u->id.name);
        lv_snprintf(n->place, sizeof n->place, "%s%s%s", u->id.city, u->id.city[0] && u->id.country[0] ? ", " : "",
                    u->id.country);
    }
    return n;
}

/* the calls as they are now, each ID with its call and its call's place */
static int rows_read(void)
{
    struct hsl_row was[HSL_ROWS];
    int n = u->n;

    memcpy(was, u->row, sizeof was);
    memset(u->row, 0, sizeof u->row);
    u->n = hsl_rows(hs_net_heard_ui(), &u->s, u->row, HSL_ROWS);
    for (int i = 0; i < u->n; i++) {
        struct hsl_row *r = &u->row[i];
        const struct named *k;

        if (r->call[0] || !r->id || r->mode == HSM_NXDN || !(k = who_is(r->id)) || !k->call[0])
            continue;
        memcpy(r->call, k->call, sizeof r->call);
        if (!r->name[0])
            memcpy(r->name, k->name, sizeof r->name);
        if (!r->placed && !prefix_pos(r->call, &r->lat_e6, &r->lon_e6))
            r->placed = HSL_P_PREFIX;
    }
    if (u->n && u->row[0].active && (!u->on || u->row[0].start_s != u->on_since))
        u->have_sel = 0;                /* a new call: it is the one shown */
    u->on = u->n && u->row[0].active;
    u->on_since = u->n ? u->row[0].start_s : 0;
    if (n != u->n)
        return 1;
    for (int i = 0; i < n; i++)
        if (!hsl_same(&was[i], &u->row[i]) || was[i].active != u->row[i].active || was[i].placed != u->row[i].placed)
            return 1;
    return 0;
}

/* the call shown large: the one touched, else the newest; -1 none */
static int shown_row(void)
{
    for (int i = 0; u->have_sel && i < u->n; i++)
        if (hsl_same(&u->sel, &u->row[i]))
            return i;
    return u->n ? 0 : -1;
}

static void select_row(int i)
{
    u->sel = u->row[i];
    u->have_sel = 1;
    u->shown = 0;
    lv_obj_invalidate(u->map);
}

static void on_last(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e) + 1;

    if (i < u->n)
        select_row(i);
}

static void row_xy(const struct hsl_row *r, int *x, int *y)
{
    wmap_xy(r->lat_e6, r->lon_e6, WMAP_W, WMAP_H, x, y);
    *y -= MAP_TOP;
    if (*y < 3)
        *y = 3;
    if (*y > MAP_H - 4)
        *y = MAP_H - 4;
}

static void on_map(lv_event_t *e)
{
    struct stn_near near;
    int x, y, got = -1;

    (void)e;
    stn_near_begin(&near, u->map);
    for (int i = 0; i < u->n; i++)
        if (u->row[i].placed) {
            row_xy(&u->row[i], &x, &y);
            if (stn_near(&near, x, y))
                got = i;
        }
    if (got >= 0)
        select_row(got);
}

static void on_map_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a, clip;
    int big, x, y, mx = 0, my = 0, have_me;
    int32_t lat, lon;

    if (!u)
        return;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    if (!world_draw_overlap(&clip, &a, &layer->_clip_area))
        return;
    world_draw_map(layer, &a, &clip, MAP_TOP);
    big = shown_row();
    if ((have_me = world_draw_me(&lat, &lon)) != 0) {
        wmap_xy(lat, lon, WMAP_W, WMAP_H, &mx, &my);
        my -= MAP_TOP;
    }
    for (int i = u->n - 1; i >= 0; i--) {       /* the newest on top */
        const struct hsl_row *r = &u->row[i];
        uint32_t c = r->active ? UI_GREEN : CALL_RED;

        if (!r->placed || i == big)
            continue;
        row_xy(r, &x, &y);
        world_draw_dot(layer, &clip, a.x1 + x, a.y1 + y, 3, c, 255 - i * 20, r->placed == HSL_P_PREFIX);
    }
    if (big >= 0 && u->row[big].placed) {       /* the one shown: larger, with a line to us */
        const struct hsl_row *r = &u->row[big];
        uint32_t c = r->active ? UI_GREEN : CALL_RED;

        row_xy(r, &x, &y);
        if (have_me)
            world_draw_line(layer, a.x1 + mx, a.y1 + my, a.x1 + x, a.y1 + y, c, LV_OPA_COVER);
        world_draw_dot(layer, &clip, a.x1 + x, a.y1 + y, 7, c, LV_OPA_COVER, 1);
        world_draw_dot(layer, &clip, a.x1 + x, a.y1 + y, r->active ? 4 : 3, c, LV_OPA_COVER, r->placed == HSL_P_PREFIX);
    }
    world_draw_us(layer, &a, &clip, MAP_TOP);
}

/* the large call touched: its station page */
static int pick_shown(intptr_t user, struct stn_open *o)
{
    int i = shown_row();
    const struct hsl_row *r;

    (void)user;
    if (i < 0)
        return 0;
    r = &u->row[i];
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", r->call);
    o->q.id = r->id;
    o->q.id_kind = !r->id ? STN_ID_NONE : r->mode == HSM_DMR ? STN_ID_DMR : r->mode == HSM_NXDN ? STN_ID_NXDN :
                   r->mode == HSM_P25 ? STN_ID_P25 : STN_ID_NONE;
    if (r->placed == HSL_P_OWN) {
        o->q.has_pos = 1;
        o->q.lat_e6 = r->lat_e6;
        o->q.lon_e6 = r->lon_e6;
    }
    o->h.have = 1;
    o->h.ago_s = r->active ? 0 : now_s() - r->last_s;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", hs_mode_name(r->mode));
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", r->to);
    return r->call[0] || r->id;
}

static void row_name(const struct hsl_row *r, char *t, int size)
{
    if (r->call[0])
        lv_snprintf(t, (unsigned)size, "%s", r->call);
    else if (r->id)
        lv_snprintf(t, (unsigned)size, "ID %lu", (unsigned long)r->id);
    else
        lv_snprintf(t, (unsigned)size, "?");
}

/* the large call: who and where, then mode, network, talk group, how long */
static void call_draw(void)
{
    char t[96], a[32], b[32];
    const struct named *k = 0;
    const struct hsl_row *r;
    const char *place, *ref = "";
    int i = shown_row(), gaps = -1;

    if (i < 0) {
        lv_label_set_text(u->call, "-");
        lv_label_set_text(u->who, text(T_NONE, a, sizeof a));
        lv_label_set_text(u->more, "");
        lv_obj_set_style_text_color(u->call, ui_c(UI_DIM), 0);
        return;
    }
    r = &u->row[i];
    row_name(r, a, sizeof a);
    lv_label_set_text(u->call, a);
    lv_obj_set_style_text_color(u->call, ui_c(r->active ? UI_GREEN : UI_FG), 0);
    for (int j = 0; r->id && j < HSL_ROWS; j++)
        if (u->named[j].id == r->id)
            k = &u->named[j];
    place = k && k->place[0] ? k->place : r->call[0] && prefix_country(r->call) ? prefix_country(r->call) : "";
    lv_snprintf(t, sizeof t, "%s%s%s", r->name, r->name[0] && place[0] ? "  " : "", place);
    lv_label_set_text(u->who, t);
    if (r->active) {                    /* the network it is on */
        if (r->mode == HSM_DSTAR)
            ref = u->s.ref;
        for (int j = 0; j < 3 && j < u->nets.count; j++)
            if (u->nets.l[j].talking)
                ref = u->nets.l[j].ref;
    }
    if (!i && r->mode != HSM_DSTAR)
        gaps = u->nets.gaps;
    hsl_talk_text(r, now_s(), a, sizeof a);
    hsl_ago_text(r, now_s(), b, sizeof b);
    lv_snprintf(t, sizeof t, "%s%s%s  %s  %s%s%s%s", hs_mode_name(r->mode), ref[0] ? " " : "", ref, r->to, a,
                r->active ? "" : "  (", r->active ? "" : b, r->active ? "" : ")");
    if (gaps >= 0) {
        lv_strlcpy(a, "  ", sizeof a);
        text(T_GAPS, b, sizeof b);
        lv_snprintf(a + 2, sizeof a - 2, b, gaps);
        lv_strlcpy(t + strlen(t), a, sizeof t - strlen(t));
    }
    lv_label_set_text(u->more, t);
}

static void last_draw(void)
{
    char t[48], a[24], b[12];
    int big = shown_row();

    for (int j = 0; j < LASTS; j++) {
        int i = j + 1;
        const struct hsl_row *r = &u->row[i < HSL_ROWS ? i : 0];

        if (i >= u->n || lv_obj_has_flag(u->last[j], LV_OBJ_FLAG_HIDDEN)) {
            lv_label_set_text(u->last_t[j], "");
            continue;
        }
        row_name(r, a, sizeof a);
        hsl_ago_text(r, now_s(), b, sizeof b);
        lv_snprintf(t, sizeof t, "%s  %s", a, b);
        lv_label_set_text(u->last_t[j], t);
        lv_obj_set_style_text_color(u->last_t[j], ui_c(i == big ? UI_CYAN : UI_FG), 0);
    }
}

/* ------------------------------------------------------- the state's lines */

static const char *link_text(int link)
{
    return link == HS_LINKED ? tr(STR_WORLD_LINKED) : link == HS_LINKING || link == HS_RESOLVING ? tr(STR_WORLD_LINKING) :
           link == HS_OFF ? tr(STR_WORLD_OFF) : link == HS_NO_WIFI ? tr(STR_WORLD_NO_WI_FI) :
           link == HS_NO_CALL ? tr(STR_WORLD_NO_CALL_SIGN) : link == HS_NO_REF ? tr(STR_HOTSPOT_NOT_LINKED) :
           link == HS_NO_ADDRESS ? tr(STR_WORLD_NOT_FOUND) : tr(STR_WORLD_WAITING);
}

/* a line a network, and the last calls in the room under them */
static void nets_draw(const struct settings *s)
{
    int n = u->nets.count < 1 ? 1 : u->nets.count > 3 ? 3 : u->nets.count, y = 62 + n * 15 + 2;
    char t[64];

    for (int i = 0; i < 3; i++) {
        const struct hotspot_net *l = &u->nets.l[i];
        int link = !u->s.link_on ? HS_OFF : i ? l->link : (int)u->s.link, bad = i && u->s.link_on && l->bad;

        t[0] = 0;
        if (i < n && n == 1)
            lv_snprintf(t, sizeof t, "%s  %s", hs_set_net_name(hs_set_net(s)), link_text(link));
        else if (i < n)
            lv_snprintf(t, sizeof t, "%d %s  %s", i + 1, hs_set_net_name(i ? l->net : hs_set_net(s)),
                        bad ? "-" : link_text(link));
        lv_label_set_text(u->net_t[i], t);
        lv_obj_set_style_text_color(u->net_t[i], ui_c(bad ? UI_AMBER : link == HS_LINKED ? UI_GREEN : link == HS_OFF ? UI_DIM :
                                                      link == HS_LINKING || link == HS_RESOLVING ? UI_FG : UI_AMBER), 0);
    }
    for (int j = 0; j < LASTS; j++, y += LAST_H) {
        lv_obj_set_y(u->last[j], y);
        if (y + LAST_H > SIDE_END)
            lv_obj_add_flag(u->last[j], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_remove_flag(u->last[j], LV_OBJ_FLAG_HIDDEN);
    }
}

/* what the hotspot does now, or why it does not, in one line */
static void status_draw(const struct settings *s, int mode)
{
    uint32_t colour = UI_DIM;
    char t[128], a[8], b[8];

    if (!u->s.started) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_HOTSPOT_COULD_NOT_START_NO));
        colour = UI_AMBER;
    } else if (u->s.link_on && u->s.link != HS_LINKED && u->nets.count <= 1) {
        if (!hotspot_ui_again_line(t, sizeof t, &u->s))
            hotspot_ui_link_line(t, sizeof t, &u->s);
        colour = UI_AMBER;
    } else if (mode == HSL_TERMINAL) {
        colour = hotspot_ui_term_line(t, sizeof t, &u->s);
    } else if (mode == HSL_HOTSPOT) {
        hs_set_text(s, HSF_FREQ, t, 9);         /* to the kHz */
        lv_strlcpy(t + strlen(t), "  ", 3);
        hotspot_ui_rf_line(t + strlen(t), (int)(sizeof t - strlen(t)), &u->s, 1);
        colour = UI_AMBER;
    } else if (mode == HSL_OTHER) {     /* the switches as set by hand */
        hs_set_text(s, HSF_RELAY, a, sizeof a);
        hs_set_text(s, HSF_RFTX, b, sizeof b);
        lv_snprintf(t, sizeof t, "%s   %s %s   %s %s", nt_is_on() ? tr(STR_HOTSPOT_TERM_ON) : tr(STR_HOTSPOT_LINK_ON),
                    hs_set_name(HSF_RELAY), a, hs_set_name(HSF_RFTX), b);
        colour = UI_FG;
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_HOTSPOT_NOT_LINKED));
    }
    lv_label_set_text(u->status, t);
    lv_obj_set_style_text_color(u->status, ui_c(colour), 0);
}

static void texts(void)
{
    struct settings s;
    char t[40], c[24];
    int mode;

    utc_clock_utc(c, sizeof c);
    lv_label_set_text(u->utc, c);
    utc_clock_local(c, sizeof c);
    lv_snprintf(t, sizeof t, tr(STR_WORLD_LOCAL), c);
    lv_label_set_text(u->local, t);
    settings_get(&s);
    mode = hsl_mode_of(&s, hotspot_live_on(), u->s.link_on, nt_is_on());
    nets_draw(&s);
    status_draw(&s, mode);
    memset(&s, 0, sizeof s);            /* the password in it */
    for (int i = 0; i < 3; i++)
        ui_tile_style(u->mode_k[i], i != mode ? UI_TILE_NORMAL : i == HSL_HOTSPOT ? UI_TILE_AMBER : UI_TILE_CYAN);
    call_draw();
    last_draw();
}

/* ------------------------------------------------------------ the page */

static void on_back(lv_event_t *e)
{
    (void)e;
    hs_live_ui_back();
}

void hs_live_ui_open(lv_obj_t *root, int top, int h)
{
    char t[24];
    int y = h - UI_POPUP_RETURN_H - 4;

    hs_live_ui_closed();
    if (!heap_room(sizeof *u) || !(u = pvPortMalloc(sizeof *u))) {
        menu_ui_note(HEAP_NO_ROOM);
        return;
    }
    memset(u, 0, sizeof *u);
    u->root = root;
    u->top = top;
    u->h = h;
    u->file_state = -1;
    u->panel = ui_box(root, 0, 0, LV_HOR_RES, h);       /* the title's row too */
    lv_obj_set_style_bg_opa(u->panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u->panel, ui_c(UI_BG0), 0);
    lv_obj_add_flag(u->panel, LV_OBJ_FLAG_CLICKABLE);   /* touches stop here */
    for (int i = 0; i < FAVS; i++) {
        u->fav[i] = key(u->panel, 2 + i * (FAV_W + 2), 1, FAV_W, 23, on_fav, i, &ui_font_semi_12, "", &u->fav_t[i]);
        lv_obj_set_size(u->fav_t[i], FAV_W - 6, lv_font_get_line_height(&ui_font_semi_12));
        lv_label_set_long_mode(u->fav_t[i], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(u->fav_t[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(u->fav_t[i]);
        lv_obj_add_flag(u->fav[i], LV_OBJ_FLAG_HIDDEN);
    }
    u->none = label(u->panel, 6, 4, 380, &ui_font_semi_12, UI_DIM);
    key(u->panel, LV_HOR_RES - 76, 1, 74, 23, on_saved, 0, &ui_font_semi_12, tr(STR_HSS_SAVED), 0);

    u->map = ui_box(u->panel, 0, MAP_Y, WMAP_W, MAP_H);
    lv_obj_add_flag(u->map, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u->map, on_map_draw, LV_EVENT_DRAW_MAIN, 0);
    lv_obj_add_event_cb(u->map, on_map, LV_EVENT_CLICKED, 0);
    u->note = label(u->panel, 4, MAP_Y + 2, WMAP_W - 8, &ui_font_semi_12, UI_AMBER);

    u->utc = label(u->panel, SIDE_X, MAP_Y - 2, 84, &ui_font_bold_18, UI_FG);
    lv_label_set_text(label(u->panel, SIDE_X + 86, MAP_Y + 3, SIDE_W - 86, &ui_font_semi_12, UI_DIM), tr(STR_WORLD_UTC));
    u->local = label(u->panel, SIDE_X, 46, SIDE_W, &ui_font_semi_12, UI_FG);
    for (int i = 0; i < 3; i++)
        u->net_t[i] = label(u->panel, SIDE_X, 62 + i * 15, SIDE_W, &ui_font_semi_12, UI_DIM);
    for (int j = 0; j < LASTS; j++) {
        u->last[j] = ui_box(u->panel, SIDE_X, 0, SIDE_W, LAST_H);
        lv_obj_add_flag(u->last[j], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(u->last[j], on_last, LV_EVENT_CLICKED, (void *)(intptr_t)j);
        u->last_t[j] = label(u->last[j], 0, 2, SIDE_W, &ui_font_semi_14, UI_FG);
    }
    u->status = label(u->panel, 4, MAP_Y + MAP_H + 1, WMAP_W - 8, &ui_font_semi_12, UI_DIM);
    u->call = label(u->panel, 4, 167, WHO_X - 10, &ui_font_bold_28, UI_FG);
    stn_touch(u->call, STN_TAP, pick_shown, 0);
    u->who = label(u->panel, WHO_X, 168, LV_HOR_RES - WHO_X - 4, &ui_font_bold_16, UI_FG);
    u->more = label(u->panel, WHO_X, 187, LV_HOR_RES - WHO_X - 4, &ui_font_semi_14, UI_CYAN);

    u->mode_k[HSL_RADIO] = key(u->panel, 2, y, 90, UI_POPUP_RETURN_H, on_mode, HSL_RADIO, &ui_font_semi_14,
                               tr(STR_NAV_FOLDER_RADIO), 0);
    u->mode_k[HSL_TERMINAL] = key(u->panel, 94, y, 90, UI_POPUP_RETURN_H, on_mode, HSL_TERMINAL, &ui_font_semi_14,
                                  text(T_TERMINAL, t, sizeof t), 0);
    u->mode_k[HSL_HOTSPOT] = key(u->panel, 186, y, 90, UI_POPUP_RETURN_H, on_mode, HSL_HOTSPOT, &ui_font_semi_14,
                                 tr(STR_MENU_HOTSPOT), 0);
    key(u->panel, 282, y, 94, UI_POPUP_RETURN_H, on_rpt, 0, &ui_font_semi_14, tr(STR_MENU_RPTDIR), 0);
    ui_return_icon(key(u->panel, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_back, 0,
                       &ui_font_semi_14, "", 0));
    world_draw_begin();
    world_file_want(1);
    fav_read();
    hs_live_ui_update();
}

int hs_live_ui_update(void)
{
    uint32_t sec = now_s(), seq;
    int redraw, st;

    if (before.due)
        give_back();
    if (!u)
        return 0;
    if (u->rpt) {
        rptdir_ui_update();
        return 1;
    }
    fav_poll();
    redraw = world_draw_poll();
    if ((st = world_file_state()) != u->file_state) {
        u->file_state = st;
        lv_label_set_text(u->note, world_file_note());
        redraw = 1;
    }
    hotspot_status(&u->s);
    seq = hs_net_heard_seq();
    if (u->s.changes != u->shown || seq != u->heard_seq || sec != u->second) {
        u->shown = u->s.changes;
        u->heard_seq = seq;
        u->second = sec;
        hotspot_nets_get(&u->nets);
        redraw |= rows_read();
        texts();
    }
    if (redraw)
        lv_obj_invalidate(u->map);
    return 1;
}

void hs_live_ui_dial(int steps)
{
    if (u && u->rpt)
        rptdir_ui_dial(steps);
}

int hs_live_ui_back(void)
{
    if (!u)
        return 0;
    if (u->rpt) {
        rpt_close();
        return 1;
    }
    if (u->ask) {
        ask_close();
        return 1;
    }
    lv_obj_delete_async(u->panel);
    hs_live_ui_closed();
    return 1;
}

void hs_live_ui_closed(void)
{
    if (!u)
        return;
    if (u->rpt)
        rptdir_ui_closed();
    fav_drop();
    before.due = 0;                     /* only while it is looked at: never a tuning out of the blue */
    world_file_want(0);                 /* the remote task gives the map's memory back */
    vPortFree(u);
    u = 0;
}
