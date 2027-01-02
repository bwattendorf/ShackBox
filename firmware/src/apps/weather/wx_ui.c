/* WEATHER's page: see wx_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cfg_file.h"
#include "dig_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "kit_wifi.h"
#include "lang.h"
#include "page_mem.h"
#include "popup.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"
#include "track_log.h"
#include "tcp_stream.h"
#include "wx.h"
#include "wx_fetch.h"
#include "wx_radar_ui.h"
#include "wx_ui.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define LINE_H   16
#define DAYS     6                      /* forecast rows: about the next three days (NWS 12-hour periods) */
#define WX_HOURS_SHOWN 3                 /* world source: the next few hours shown before the daily outlook */
#define ALERTS   1                      /* the worst; "(+2 more)" after it */
#define LOOK_MS  1000

enum { SRC_READING, SRC_CARD, SRC_NONE, SRC_LIVE };    /* LIVE: none on the card, but an answer since */

static struct {
    lv_obj_t *root, *place, *alert[ALERTS], *now, *day[DAYS], *space, *why, *plan, *credit;
    lv_obj_t *unit_val[WX_QUANTITIES];
    void (*exit)(void);
    uint8_t *buf;                       /* WEATHER.BIN's: the page's memory while it is read; 0 none */
    uint8_t *rec;                       /* the cache record being written to WEATHER.BIN; 0 none */
    void *w;                            /* the library's weather state: lent while the page is open; 0 none */
    int top;
    int built, src, why_file, dirty, joined;
    struct wx_fetch f;                  /* the fetch over Wi-Fi (wx_fetch.h) */
    char plan_text[200];
    uint32_t looked;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* the GPS's UTC time as Unix seconds; 0 with no time */
static uint32_t utc_now(void)
{
    uint32_t at;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now_ms()))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return track_unix(y, mo, d, hh, mm, ss);
}

static void give_back(void)
{
    cfg_file_cancel();
    if (u.buf)
        vPortFree(u.buf);
    u.buf = 0;
}

/* the library's cache record to \SHACKBOX\CONFIG\WEATHER.BIN (#103,
 * 2026-12-23: it was only ever read): after a good answer, at most once a
 * minute (wx_fetch_save_due), by the remote task (cfg_file_write) from
 * u.rec, which is not touched again until that write is over */
static void save(void)
{
    uint32_t n = sbx_wx_cache_size();
    int k;

    if (!u.w || u.src == SRC_READING || cfg_file_state() == CFG_F_BUSY || !wx_fetch_save_due(&u.f, now_ms()))
        return;
    wx_fetch_saved(&u.f, now_ms());     /* tried: the next only after the next minute's answer */
    if (!u.rec && !(u.rec = page_mem_take(n, "weather cache")))
        return;
    if ((k = sbx_wx_cache_save_in(u.w, u.rec, n)) > 0)
        cfg_file_write(SDF_WEATHER, (const char *)u.rec, k);
}

/* the library's state, from the heap while the page is open: 0, or -1 no room */
static int lend_state(void)
{
    uint32_t n = sbx_wx_work_size();

    if (!(u.w = page_mem_take(n, "weather state")))
        return -1;
    if (sbx_wx_work_init(u.w, n) != 0) {
        vPortFree(u.w);
        u.w = 0;
        return -1;
    }
    return 0;
}

static void return_state(void)
{
    if (!u.w)
        return;
    sbx_wx_work_done(u.w);
    vPortFree(u.w);
    u.w = 0;
}

/* where the radio is and whether Wi-Fi could fetch, to the library */
static void tell(void)
{
    struct settings s;
    struct kit_net net;
    char grid[7];

    settings_get(&s);
    memcpy(grid, s.ft8_grid, 6);
    grid[6] = 0;
    sbx_wx_set_position_in(u.w, gps.on && gps.fix, gps.lat_e6, gps.lon_e6, grid);
    kit_net_get(&net);
    u.joined = net.joined;
    sbx_wx_set_net_in(u.w, net.on, u.joined);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

/* TEMP, WIND, PRESS, DIST: that unit switched and kept */
static void on_unit(lv_event_t *e)
{
    struct settings s;
    int q = (int)(intptr_t)lv_event_get_user_data(e);

    settings_get(&s);
    s.wx_units = wx_units_switch(s.wx_units, q);
    settings_set(&s);
    sbx_wx_set_units_in(u.w, s.wx_units);
    u.dirty = 1;
}

/* RADAR: the radar view, over the page */
static void on_radar(lv_event_t *e)
{
    (void)e;
    if (wx_radar_ui_open(u.root, u.top))
        lv_label_set_text(u.why, HEAP_NO_ROOM);
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, int q)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)q);
    if (name) {
        l = ui_text(k, &ui_font_semi_12, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 1);
        u.unit_val[q] = ui_text(k, &ui_font_bold_16, UI_CYAN, "");
        lv_obj_align(u.unit_val[q], LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

void wx_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[WX_QUANTITIES] = { STR_WX_TEMP, STR_WX_WIND, STR_WX_PRESS, STR_WX_DIST };
    struct settings s;
    int y = top + 2;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    settings_get(&s);
    if (!lend_state())                  /* no room: every line empty, the reason said */
        sbx_wx_set_units_in(u.w, wx_units_of(s.wx_units));
    u.place = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_bold_16, UI_FG);
    y += 20;
    for (int i = 0; i < ALERTS; i++, y += LINE_H)
        u.alert[i] = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_RED);
    u.now = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_FG);
    y += LINE_H + 2;
    for (int i = 0; i < DAYS; i++, y += LINE_H) {
        u.day[i] = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_FG);
        /* a long forecast ends in "..." on its one line (a fixed height, so
         * DOT does not wrap down over the next day), not cut mid-word */
        lv_obj_set_height(u.day[i], LINE_H);
        lv_label_set_long_mode(u.day[i], LV_LABEL_LONG_DOT);
    }
    u.space = clipped(root, LIST_X + 4, y + 2, LIST_W - 8, &ui_font_semi_12, UI_CYAN);
    y += LINE_H + 2;
    u.why = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_AMBER);
    y += LINE_H;
    u.plan = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    y += LINE_H;
    u.credit = clipped(root, LIST_X + 4, y, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(u.credit, tr(STR_WX_CREDIT));
    for (int q = 0; q < WX_QUANTITIES; q++)
        key(top + 4 + q * 38, 36, on_unit, tr_id(names[q]), q);
    lv_obj_center(ui_text(key(top + 4 + WX_QUANTITIES * 38, 27, on_radar, 0, 0), &ui_font_semi_12, UI_CYAN,
                          tr(STR_WX_RADAR)));
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    wx_fetch_init(&u.f);
    u.built = 1;
    u.src = SRC_READING;
    if (u.w && (u.buf = page_mem_take(sbx_wx_cache_size() + 1, "weather cache")))
        cfg_file_read(SDF_WEATHER, (char *)u.buf, (int)sbx_wx_cache_size() + 1);
    else
        u.src = SRC_NONE, u.why_file = CFG_F_BIG;
    tell();
    u.dirty = 1;
    wx_ui_update();
}

/* the fetch's line: what runs, or how the last one ended */
static void plan(uint32_t now)
{
    const struct wx_fetch *f = &u.f;
    int d = f->last_done;

    if (wx_fetch_busy(f))
        lv_snprintf(u.plan_text, sizeof u.plan_text, tr(STR_WX_WOULD_FETCH), wx_res_name(f->res), f->host);
    else if (!u.joined || !now)
        lv_snprintf(u.plan_text, sizeof u.plan_text, "%s", tr(STR_WX_NEED_WIFI));
    else if (d == SBX_WX_DONE_BAD_RES || !f->last_res)
        lv_snprintf(u.plan_text, sizeof u.plan_text, "%s", tr(STR_WX_NOTHING_DUE));
    else if (d == SBX_WX_DONE_OK)
        lv_snprintf(u.plan_text, sizeof u.plan_text,
                    f->unchecked ? tr(STR_WX_FETCHED_UNCHECKED) : tr(STR_WX_FETCHED),
                    wx_res_name(f->last_res));
    else if (f->last_net != TCPS_IDLE && f->last_net != TCPS_OPEN && f->last_net != TCPS_CLOSED)
        lv_snprintf(u.plan_text, sizeof u.plan_text, tr(STR_WX_FETCH_NET), wx_res_name(f->last_res),
                    tcp_stream_name((enum tcp_stream_state)f->last_net));
    else
        lv_snprintf(u.plan_text, sizeof u.plan_text, tr(STR_WX_FETCH_FAILED), wx_res_name(f->last_res),
                    tr_id(d == SBX_WX_DONE_PARSE ? STR_WX_DONE_PARSE : d == SBX_WX_DONE_RATE_LIMITED ? STR_WX_DONE_RATE
                          : d == SBX_WX_DONE_OUTSIDE ? STR_WX_DONE_OUTSIDE : d == SBX_WX_DONE_NO_ANSWER
                          ? STR_WX_DONE_NO_ANSWER : STR_WX_DONE_REFUSED));
}

static void draw(uint32_t now)
{
    struct sbx_wx_status st;
    struct sbx_wx_alert a;
    struct sbx_wx_current c;
    struct sbx_wx_period p;
    struct sbx_wx_day wd;
    struct sbx_wx_hour wh;
    struct sbx_wx_space sp;
    char t[160], age[24], path[48];
    int k = 0;

    for (int q = 0; q < WX_QUANTITIES; q++)
        lv_label_set_text(u.unit_val[q], sbx_wx_unit_label_in(u.w, q));
    sbx_wx_status_in(u.w, now, &st);
    wx_age_text(st.age, age, sizeof age);
    if (wx_place(&st) == WX_PLACE_TOWN)
        lv_snprintf(t, sizeof t, st.age >= 0 ? tr(STR_WX_PLACE_AGE) : tr(STR_WX_PLACE), st.city, st.state, age);
    else if (wx_place(&st) == WX_PLACE_HERE)    /* the world source names no town */
        lv_snprintf(t, sizeof t, st.age >= 0 ? tr(STR_WX_HERE_AGE) : tr(STR_WX_HERE), age);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_WX_NO_PLACE));
    if (st.pos_src == 2)
        lv_snprintf(t + strlen(t), sizeof t - strlen(t), "%s", tr(STR_WX_FROM_GRID));
    lv_label_set_text(u.place, t);
    /* alerts first, the worst first; the red ones in red */
    for (int i = 0; i < ALERTS; i++) {
        if (now && !sbx_wx_alert_in(u.w, now, i, &a)) {
            if (st.alerts > ALERTS)
                lv_snprintf(t, sizeof t, tr(STR_WX_ALERT_MORE), a.event, (int)(st.alerts - ALERTS), a.headline);
            else
                lv_snprintf(t, sizeof t, "%s: %s", a.event, a.headline);
            lv_obj_set_style_text_color(u.alert[i], ui_c(a.red ? UI_RED : UI_AMBER), 0);
        } else
            t[0] = 0;
        lv_label_set_text(u.alert[i], t);
    }
    if (st.have_current && !sbx_wx_current_in(u.w, &c))
        wx_current_text(u.w, &c, t, sizeof t);
    else
        t[0] = 0;
    lv_label_set_text(u.now, t);
    if (st.source == 1) {
        /* The world source (outside NWS coverage): the next few hours,
         * then the daily outlook fills the rest of the rows. */
        for (int i = 0; i < st.hours && i < WX_HOURS_SHOWN && k < DAYS; i++)
            if (!sbx_wx_hour_in(u.w, i, &wh) && (!now || wh.time + 3600 > now)) {
                wx_hour_text(u.w, &wh, t, sizeof t);
                lv_label_set_text(u.day[k++], t);
            }
        for (int i = 0; i < st.periods && k < DAYS; i++)
            if (!sbx_wx_day_in(u.w, i, &wd)) {
                wx_day_text(u.w, &wd, t, sizeof t);
                lv_label_set_text(u.day[k++], t);
            }
    } else {
        for (int i = 0; i < st.periods && k < DAYS; i++)
            if (!sbx_wx_period_in(u.w, i, &p) && (!now || p.end > now)) {
                wx_period_text(u.w, &p, t, sizeof t);
                lv_label_set_text(u.day[k++], t);
            }
    }
    for (; k < DAYS; k++)
        lv_label_set_text(u.day[k], "");
    /* the data source's credit (Open-Meteo asks for it, CC BY 4.0) */
    lv_label_set_text(u.credit, st.source == 1 ? tr(STR_WX_CREDIT_WORLD) : tr(STR_WX_CREDIT));
    if (!sbx_wx_space_in(u.w, &sp))
        wx_space_text(&sp, t, sizeof t);
    else
        t[0] = 0;
    lv_label_set_text(u.space, t);
    /* why there is no fresh data; and the card's part in it */
    sdp_file_path(SDF_WEATHER, path, sizeof path);
    if (u.src == SRC_READING)
        lv_snprintf(t, sizeof t, tr(STR_WX_READING), path);
    else if (u.src == SRC_NONE && u.why_file == CFG_F_NOFILE)
        lv_snprintf(t, sizeof t, tr(STR_WX_NO_FILE), path, sbx_wx_reason_text(st.reason));
    else if (u.src == SRC_NONE && u.why_file == CFG_F_NOCARD)
        lv_snprintf(t, sizeof t, tr(STR_WX_NO_CARD), sbx_wx_reason_text(st.reason));
    else if (u.src == SRC_NONE)
        lv_snprintf(t, sizeof t, tr(STR_WX_BAD_FILE), path, sbx_wx_reason_text(st.reason));
    else if (!now)
        lv_snprintf(t, sizeof t, "%s", tr(STR_WX_NO_CLOCK));
    else
        lv_snprintf(t, sizeof t, "%s", sbx_wx_reason_text(st.reason));
    lv_label_set_text(u.why, t);
    lv_label_set_text(u.plan, u.plan_text);
}

void wx_ui_update(void)
{
    uint32_t now;
    int st;

    if (!u.built)
        return;
    if (u.src == SRC_READING && (st = cfg_file_state()) != CFG_F_BUSY) {
        if (st == CFG_F_READ && !sbx_wx_cache_load_in(u.w, u.buf, (uint32_t)cfg_file_len()))
            u.src = SRC_CARD;
        else
            u.src = SRC_NONE, u.why_file = st == CFG_F_READ ? -1 : st;
        give_back();                    /* the library has it: the buffer back now */
        u.dirty = 1;
    }
    if (now_ms() - u.looked >= LOOK_MS) {
        u.looked = now_ms();
        tell();
        u.dirty = 1;
    }
    /* the fetch: started only after the card's cache is in, with Wi-Fi
       joined and the time known; one running goes on to its end */
    {
        uint32_t t = utc_now();
        int busy = wx_fetch_busy(&u.f);

        if (wx_fetch_step(&u.f, u.w, t, now_ms(), u.src != SRC_READING && u.joined && t &&
                          !wx_radar_ui_is_open()) ||
            busy != wx_fetch_busy(&u.f))
            u.dirty = 1;
        if (u.src == SRC_NONE && u.f.fetched)
            u.src = SRC_LIVE;           /* live data: the card's "No WEATHER.BIN" no longer said */
        save();
        wx_radar_ui_update(!wx_fetch_busy(&u.f), u.joined, t);     /* one connection: the forecast's first */
    }
    if (u.dirty) {
        u.dirty = 0;
        now = utc_now();
        plan(now);
        draw(now);
    }
}

void wx_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    wx_radar_ui_gone();                 /* its fetch let go, before this page's own */
    give_back();                        /* a read or write under way let go, its buffer back */
    if (u.rec)
        vPortFree(u.rec);
    u.rec = 0;
    wx_fetch_stop(&u.f, u.w);           /* a fetch under way closed, before the library's state goes */
    return_state();                     /* and the library's state: the page's memory only */
}

void wx_ui_say(void)
{
    const struct wx_fetch *f = &u.f;

    say("WEATHER: Wi-Fi %s, %lu answers taken; last asked for: %s\n", u.joined ? "joined" : "not joined",
        (unsigned long)f->fetched, f->last_res ? wx_res_name(f->last_res) : "nothing yet");
    wx_radar_ui_say();
}
