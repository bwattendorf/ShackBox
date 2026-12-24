/* SET > Setup Wizard: see setup_ui.h (the rules: setup_wiz.h) */
#define LOG_TAG "setup"
#include <string.h>
#include "apps.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "radio_region.h"
#include "settings.h"
#include "setup_ui.h"
#include "setup_wiz.h"
#include "station.h"
#include "theme.h"
#include "tx_guard.h"
#include "wifi.h"
#include "lang.h"

#define X       14
#define W       (LV_HOR_RES - 2 * X)
#define VAL_Y   54                      /* the first value line, under the screen's title */
#define VAL_H   22
#define KEY_Y   170                     /* the screen's own keys */
#define KEY_W   146
#define KEY_H   32
#define NAV_W   UI_POPUP_RETURN_W
#define NAV_H   UI_POPUP_RETURN_H
#define REFRESH_MS 500                  /* what the radio holds, read again this often */

enum { K_BACK, K_SKIP, K_NEXT, K_ACT, K_N = K_ACT + 3 };
enum { ACT_NONE, ACT_USE_CALL, ACT_USE_GRID, ACT_EDIT, ACT_NARROW, ACT_WLAN };

static struct {
    lv_obj_t *root;
    lv_obj_t *title, *place, *val[3], *body, *key[K_N], *key_l[K_N];
    void (*exit)(void);
    void (*open)(enum page p);
    int h;                              /* the root's height */
    unsigned steps;                     /* the screens shown (setup_wiz_steps), taken when opened */
    int at;                             /* the screen (enum setup_step) */
    int handing;                        /* handed over to My Station or WLAN Set: not seen yet */
    int seen;                           /* marked seen in this run */
    int8_t look[K_N];                   /* each key as drawn: -1 hidden, else its enum ui_tile_look */
    uint8_t act[3];                     /* what each of the screen's keys does (ACT_*) */
    uint32_t read_at;                   /* lv_tick_get() of the last fill */
    char call_offer[STATION_CALL_MAX + 1];
} su;

/* ------------------------------------------------------------ what the radio holds */

/* Wi-Fi's state, and *@net 1 if a network is chosen (its name is not
 * kept, shown or logged here) */
static int wifi_now(int *net)
{
    struct wifi_status w;               /* for the moment only, as wx_ui.c */

    wifi_status(&w);
    *net = w.ssid[0] != 0;
    return w.on ? (int)w.state : WIFI_OFF;
}

static int read_have(struct setup_have *h)
{
    memset(h, 0, sizeof *h);
    SETTINGS_FIELD(ft8_call, &h->call);
    h->call[sizeof h->call - 1] = 0;
    SETTINGS_FIELD(ft8_grid, &h->grid);
    h->grid[STATION_GRID_LEN] = 0;
    SETTINGS_FIELD(my_call, &h->dv_call);
    h->dv_call[sizeof h->dv_call - 1] = 0;
    gps_grid(h->gps);
    h->gps[6] = 0;
    return wifi_now(&h->wifi_net);
}

static const char *wifi_word(int state)
{
    switch (state) {
    case WIFI_STARTING:   return tr(STR_WLAN_STARTING);
    case WIFI_NO_SSID:    return tr(STR_WLAN_ON_NO_NETWORK_CHOSEN);
    case WIFI_CONNECTING: return tr(STR_WLAN_JOINING);
    case WIFI_NO_IP:      return tr(STR_WLAN_JOINED_WAITING_FOR_AN);
    case WIFI_CONNECTED:  return tr(STR_WLAN_CONNECTED);
    case WIFI_FAILED:     return tr(STR_WLAN_FAILED);
    default:              return tr(STR_WLAN_OFF);
    }
}

static const char *plan_name(void)
{
    const char *v, *note;
    int to;

    menu_nav_region(tx_guard_region(), tx_guard_radio_jp(), 0, &v, &to, &note);
    return v;
}

static const char *plan_why(void)
{
    static const enum str_id why[] = {
        [SWP_CHECKING] = STR_SETUP_WHY_CHECKING, [SWP_HELD] = STR_SETUP_WHY_HELD,
        [SWP_JAPAN] = STR_SETUP_WHY_JAPAN, [SWP_CHOSEN] = STR_SETUP_WHY_CHOSEN,
        [SWP_UNKNOWN] = STR_SETUP_WHY_UNKNOWN, [SWP_CODE] = STR_SETUP_WHY_CODE,
    };
    const struct radio_region *rr = radio_region_get();

    return tr_id(why[setup_wiz_plan_why(rr->state, rr->verdict, tx_guard_radio_plan(), tx_guard_region(),
                                        tx_guard_radio_jp())]);
}

/* ------------------------------------------------------------ saving */

static int put_call(struct settings *s, void *arg)
{
    const char *c = arg;
    int i = 0;

    for (; i < (int)sizeof s->ft8_call - 1 && c[i]; i++)
        s->ft8_call[i] = c[i];
    for (; i < (int)sizeof s->ft8_call; i++)
        s->ft8_call[i] = 0;
    return 1;
}

static int put_grid(struct settings *s, void *arg)
{
    const char *g = arg;

    for (int i = 0; i < (int)sizeof s->ft8_grid; i++)
        s->ft8_grid[i] = i < STATION_GRID_LEN ? g[i] : 0;
    return 1;
}

static int put_region(struct settings *s, void *arg)
{
    s->tx_region = *(const uint8_t *)arg;
    return 1;
}

static int put_seen(struct settings *s, void *arg)
{
    (void)arg;
    if (s->setup_done == SETUP_DONE_SAVED)
        return 0;
    s->setup_done = SETUP_DONE_SAVED;
    return 1;
}

/* ------------------------------------------------------------ the screen */

static void say(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void show_key(int k, int on, const char *name, int dim)
{
    int look = !on ? -1 : dim ? UI_TILE_OFF : UI_TILE_NORMAL;

    if (on)
        say(su.key_l[k], name);
    if (look == su.look[k])
        return;                         /* as drawn: nothing to redraw */
    su.look[k] = (int8_t)look;
    if (!on) {
        lv_obj_add_flag(su.key[k], LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(su.key[k], LV_OBJ_FLAG_HIDDEN);
    ui_tile_style(su.key[k], (enum ui_tile_look)look);
}

/* the screen su.at, with what the radio holds now */
static void fill(void)
{
    static const enum str_id titles[SW_N] = {
        [SW_WELCOME] = STR_SETUP_WELCOME, [SW_STATION] = STR_SETUP_STATION, [SW_PLAN] = STR_SETUP_PLAN,
        [SW_WIFI] = STR_SETUP_WIFI, [SW_DONE] = STR_SETUP_DONE,
    };
    struct setup_have h;
    char v[3][64], t[24], use[32], region[32], g[STATION_GRID_LEN + 1];
    const char *body = "", *keys[3] = { 0, 0, 0 };
    int wifi = read_have(&h), n, place = setup_wiz_place(su.at, su.steps, &n), nv = 0, k = 0, dim_narrow = 0;

    su.read_at = lv_tick_get();
    memset(v, 0, sizeof v);
    memset(su.act, ACT_NONE, sizeof su.act);
    switch (su.at) {
    case SW_WELCOME:
        body = tr(STR_SETUP_WELCOME_TEXT);
        break;
    case SW_STATION:
        lv_snprintf(v[0], sizeof v[0], tr(STR_SETUP_CALL), h.call[0] ? h.call : tr(STR_SETUP_NOT_SET));
        lv_snprintf(v[1], sizeof v[1], tr(STR_SETUP_GRID), h.grid[0] ? h.grid : tr(STR_SETUP_NOT_SET));
        lv_snprintf(v[2], sizeof v[2], tr(STR_SETUP_GPS), h.gps[0] ? h.gps : tr(STR_SETUP_NO_FIX));
        nv = 3;
        body = tr(STR_SETUP_STATION_TEXT);
        if (!setup_wiz_call_offer(&h, su.call_offer, sizeof su.call_offer)) {
            su.act[k] = ACT_USE_CALL;
            lv_snprintf(use, sizeof use, tr(STR_SETUP_USE_CALL), su.call_offer);
            keys[k++] = use;
        }
        if (!setup_wiz_grid_offer(&h, g)) {
            su.act[k] = ACT_USE_GRID;
            keys[k++] = tr(STR_SETUP_USE_GPS);
        }
        su.act[k] = ACT_EDIT;
        keys[k] = tr(STR_SETUP_EDIT);
        break;
    case SW_PLAN: {
        const char *val, *note;
        unsigned may = 0;
        int to;

        radio_region_line(region, sizeof region);
        lv_snprintf(v[0], sizeof v[0], tr(STR_SETUP_RADIO), region);
        lv_snprintf(v[1], sizeof v[1], tr(STR_SETUP_PLAN_IS), plan_name());
        lv_snprintf(v[2], sizeof v[2], "%s", plan_why());
        nv = 3;
        body = tr(STR_SETUP_PLAN_TEXT);
        for (int r = 0; r < TXG_REGION_N; r++)
            if (!tx_guard_region_may(r, 0))
                may |= MENU_REGION_MAY(r);
        menu_nav_region(tx_guard_region(), tx_guard_radio_jp(), may, &val, &to, &note);
        dim_narrow = to < 0;            /* nothing narrower (or a J radio): a touch says why */
        su.act[0] = ACT_NARROW;
        keys[0] = tr(STR_SETUP_NARROWER);
        break;
    }
    case SW_WIFI:
        lv_snprintf(v[0], sizeof v[0], tr(STR_SETUP_WIFI_IS), wifi_word(wifi));
        nv = 1;
        body = tr(STR_SETUP_WIFI_TEXT);
        su.act[0] = ACT_WLAN;
        keys[0] = tr(STR_SETUP_WLAN_SET);
        break;
    default:                            /* SW_DONE */
        lv_snprintf(v[0], sizeof v[0], tr(STR_SETUP_SUM_STATION), h.call[0] ? h.call : tr(STR_SETUP_NOT_SET),
                    h.grid[0] ? h.grid : tr(STR_SETUP_NOT_SET));
        lv_snprintf(v[1], sizeof v[1], tr(STR_SETUP_PLAN_IS), plan_name());
        lv_snprintf(v[2], sizeof v[2], tr(STR_SETUP_WIFI_IS), wifi_word(wifi));
        nv = 3;
        body = tr(STR_SETUP_DONE_TEXT);
        break;
    }
    say(su.title, tr_id(titles[su.at]));
    lv_snprintf(t, sizeof t, tr(STR_SETUP_STEP), place, n);
    say(su.place, t);
    for (int i = 0; i < 3; i++)
        say(su.val[i], v[i]);
    say(su.body, body);
    lv_obj_set_y(su.body, VAL_Y + VAL_H * nv + 4);
    for (int i = 0; i < 3; i++)
        show_key(K_ACT + i, su.act[i] != ACT_NONE, keys[i] ? keys[i] : "",
                 su.act[i] == ACT_NARROW && dim_narrow);
    show_key(K_BACK, su.at != SW_WELCOME, tr(STR_SETUP_BACK), 0);
    show_key(K_SKIP, su.at != SW_DONE, tr(STR_SETUP_SKIP), 0);
    show_key(K_NEXT, 1, su.at == SW_DONE ? tr(STR_SETUP_FINISH) : tr(STR_SETUP_NEXT), 0);
}

/* seen: not shown at a start again */
static void seen(const char *how)
{
    if (su.seen)
        return;                         /* FINISH or SKIP, then the page's close */
    su.seen = 1;
    settings_update(put_seen, 0);
    LOGI("setup wizard %s", how);
}

static void act(int what)
{
    char g[STATION_GRID_LEN + 1];
    struct setup_have h;

    switch (what) {
    case ACT_USE_CALL:                  /* DV My Station's MY CALL as My Station's call */
        settings_update(put_call, su.call_offer);
        menu_ui_note(tr(STR_SETUP_SAVED));
        break;
    case ACT_USE_GRID:                  /* the GPS's square as the saved grid */
        read_have(&h);
        if (setup_wiz_grid_offer(&h, g))
            break;                      /* the fix lost since */
        settings_update(put_grid, g);
        menu_ui_note(tr(STR_SETUP_SAVED));
        break;
    case ACT_EDIT:
        su.handing = 1;
        su.open(P_STATION);
        return;
    case ACT_WLAN:
        su.handing = 1;
        su.open(P_WLAN);
        return;
    case ACT_NARROW: {                  /* only ever narrower: setup_wiz_narrow */
        const char *note;
        char t[48];
        int to = setup_wiz_narrow(&note);
        uint8_t b;

        if (to < 0) {
            menu_ui_note(note ? note : tr(STR_MENU_TX_BAND_PLAN_NOT));
            break;
        }
        b = (uint8_t)tx_guard_region_saved(to);         /* kept for the next start, as SET > Function's */
        settings_update(put_region, &b);
        LOGW("TX Band Plan %s (setup wizard)", tx_guard_region_name(to));
        lv_snprintf(t, sizeof t, tr(STR_SETUP_NARROWED), plan_name());
        menu_ui_note(t);
        break;
    }
    default:
        return;
    }
    fill();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (k) {
    case K_BACK:
        su.at = setup_wiz_prev(su.at, su.steps);
        break;
    case K_SKIP:
        seen("skipped");
        su.exit();
        return;
    case K_NEXT:
        if (su.at == SW_DONE) {
            seen("finished");
            su.exit();
            return;
        }
        su.at = setup_wiz_next(su.at, su.steps);
        break;
    default:
        act(su.act[k - K_ACT]);
        return;
    }
    fill();
}

static lv_obj_t *key(int k, int x, int y, int w, int h)
{
    lv_obj_t *o = ui_box(su.root, x, y, w, h);

    ui_tile_style(o, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(o, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    su.key_l[k] = ui_text(o, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(su.key_l[k]);
    su.key[k] = o;
    return o;
}

void setup_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*open)(enum page p), int resume)
{
    int nav_y;

    if (!resume) {
        struct setup_have h;

        read_have(&h);
        su.steps = setup_wiz_steps(&h);
        su.at = SW_WELCOME;
    }
    su.handing = 0;
    su.seen = 0;
    lv_obj_update_layout(root);
    su.h = lv_obj_get_height(root);
    su.root = root;
    su.exit = exit;
    su.open = open;
    su.title = ui_text(root, &ui_font_bold_18, UI_FG, "");
    lv_obj_set_pos(su.title, X, top + 6);
    memset(su.look, 0, sizeof su.look);         /* each key drawn as UI_TILE_NORMAL at first */
    su.place = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(su.place, LV_ALIGN_TOP_RIGHT, -X, top + 10);
    for (int i = 0; i < 3; i++) {
        su.val[i] = ui_text(root, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(su.val[i], X, VAL_Y + VAL_H * i);
    }
    su.body = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_label_set_long_mode(su.body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(su.body, W);
    lv_obj_set_pos(su.body, X, VAL_Y);
    for (int i = 0; i < 3; i++)
        key(K_ACT + i, X + i * (KEY_W + 7), KEY_Y, KEY_W, KEY_H);
    nav_y = su.h - NAV_H - 6;
    key(K_BACK, X, nav_y, NAV_W, NAV_H);
    key(K_SKIP, (LV_HOR_RES - NAV_W) / 2, nav_y, NAV_W, NAV_H);
    key(K_NEXT, LV_HOR_RES - X - NAV_W, nav_y, NAV_W, NAV_H);
    fill();
}

void setup_ui_update(void)
{
    if (su.root && lv_tick_get() - su.read_at >= REFRESH_MS)
        fill();                         /* back from My Station, a GPS fix, the region decided, Wi-Fi joined */
}

void setup_ui_closed(void)
{
    if (su.root && !su.handing)
        seen("left");                   /* EXIT, or closed: not at the next start */
    su.root = 0;
}

/* ------------------------------------------------------------ at a power-up */

static struct {
    int state;                          /* 0 waiting, 1 done for this start */
    int up;
    uint32_t up_ms;
} sp;

void setup_ui_poll(uint32_t now)
{
    struct handover h;
    uint8_t done;

    if (sp.state || !radio.hz)
        return;                         /* once; and not before the radio is up (tuned) */
    if (!sp.up) {
        sp.up = 1;
        sp.up_ms = now;
    }
    if (now - sp.up_ms < SETUP_SETTLE_MS)
        return;
    if (now - sp.up_ms > SETUP_WAIT_MS) {
        sp.state = 1;                   /* no card, or busy all along: the next start */
        return;
    }
    if (!settings_ready() || !radio_region_get()->state || menu_ui_is_open())
        return;
    sp.state = 1;
    SETTINGS_FIELD(setup_done, &done);
    if (setup_wiz_at_start(done, settings_ready(), apps_back(&h))) {
        LOGI("setup wizard opened (first start with this settings file)");
        menu_ui_ask(P_SETUP, 0);
    }
}
