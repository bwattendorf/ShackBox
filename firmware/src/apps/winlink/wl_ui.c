/* MENU > DIGITAL > WINLINK: see wl_ui.h. Over ARDOP, keys only through
 * ardop.c's CONNECT (the operator's touch here) and DISCONNECT; over
 * PACKET, only through pkt_link_data_connect/bye (the same operator's
 * touch, the BBS transmit lock); nothing else here transmits. */
#include "FreeRTOS.h"
#include "task.h"
#include "ardop.h"
#include "dig_cfg2.h"
#include "dig_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "kit_page.h"
#include "kit_station.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "lib.h"
#include "pkt_link.h"
#include "popup.h"
#include "theme.h"
#include "timeset.h"
#include "tx_guard.h"
#include "wl_msg.h"
#include "wl_run.h"
#include "wl_ui.h"
#include "wlgw_run.h"

#define INFO_X  6
#define INFO_W  (DIG_UI_KEYS_X - 12)
#define LINE_H  20
#define LIST_Y  46                      /* under the two status lines */
#define ROW_H   20
#define SHOW    40                      /* rows of a box listed */
#define KEYS    5

enum { V_LIST, V_READ, V_NEW };
enum { F_TO, F_SUBJ, F_BODY, F_PASS, F_GW, F_PGW };

/* the route and the gateway as last left: the TELNET/ARDOP routes and the
 * ARDOP gateway are saved in the settings (dig_cfg2.h; a gateway that is
 * not a plain call is kept only while the radio is on), read when the page
 * first opens after a start. The PACKET route and its gateway keep NO
 * settings byte (job 18): the gateway default and ROUTE=PACKET live in
 * WINLINK.TXT (wl_run reads them into the status), and the packet gateway
 * typed here lives in RAM for the session. The password never: wl_run.c
 * keeps it in RAM only. An ARDOP route opens ARDOP's receiver with the
 * page; CONNECT is still the operator's touch */
static int route = WL_ROUTE_TELNET, cfg_restored;
static char gw[WL_GW_MAX + 1];          /* the ARDOP gateway (dig_cfg2) */
static char pgw[WL_GW_MAX + 1];         /* the packet gateway typed here, this session */

_Static_assert(DIG_CFG2_CALL_MAX == WL_GW_MAX, "dig_cfg2 keeps a whole gateway call");
/* dig_cfg2 keeps only the network routes (TELNET, ARDOP); PACKET is kept
   in WINLINK.TXT, so WL_ROUTES may be larger */
_Static_assert(DIG_CFG2_WL_ROUTES <= WL_ROUTES, "dig_cfg2 keeps the network routes");

static void cfg_save(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    if (route < DIG_CFG2_WL_ROUTES)     /* PACKET is kept in WINLINK.TXT, not here */
        c.wl.route = route;
    memcpy(c.wl.gw, gw, sizeof gw);
    dig_cfg2_store(&c);
}

static void cfg_restore(void)
{
    struct dig_cfg2 c;

    if (cfg_restored)
        return;
    cfg_restored = 1;
    dig_cfg2_load(&c);
    route = c.wl.route;
    memcpy(gw, c.wl.gw, sizeof gw);
}

/* the page's memory (heap), while it is open */
struct pm {
    char to[WL_TO_IN + 1], subj[WL_SUBJECT_IN + 1], body[WL_BODY_IN + 1];
    uint32_t nums[SHOW];
    struct wl_head heads[SHOW];
    char *text;                         /* the message shown (wl_take_text's) */
};

static struct {
    lv_obj_t *root, *line[2], *list, *key_l[KEYS], *kbd_panel, *kbd_ta, *read_l;
    void (*exit)(void);
    struct pm *m;
    int top, built, open, view, box, rows, field;
    unsigned gen_shown;
    int box_shown, dirty, waiting;      /* waiting: the WLJ_* asked, its answer not seen yet */
    uint32_t read_num, read_date;
    int read_box, read_catalog;
    int ardop_mine, disc_sent;
    int pkt_session, pkt_applied;       /* a PACKET session is ours; WINLINK.TXT route applied */
    int gw_mine, gw_pending, gw_asked;
    struct wl_status shown;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* the GPS's UTC, seconds since 1970; 0 if not known (as fd_ui.c) */
static uint32_t utc_now(void)
{
    uint32_t at;
    int y, mo, d, hh, mm;

    if (!timeset_ok(&gps, now_ms()))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm;
    } while (at != gps.rmc_ms);
    return wl_unix_from(y, mo, d, hh, mm);
}

static const char *box_name(int b)
{
    return b == WL_IN ? tr(STR_WL_INBOX) : b == WL_OUT ? tr(STR_WL_OUTBOX) : tr(STR_WL_SENT);
}

static const char *result_text(int r)
{
    static const uint16_t ids[] = {
        STR_WL_R_OK, STR_WL_R_BUSY, STR_WL_R_NOCARD, STR_WL_R_CARD, STR_WL_R_NOMEM, STR_WL_R_BAD_TO,
        STR_WL_R_BAD_SUBJECT, STR_WL_R_TOO_LONG, STR_WL_R_NO_CLOCK, STR_WL_R_NO_CALL, STR_WL_R_NO_PASS,
        STR_WL_R_FULL, STR_WL_R_NOT_FOUND, STR_WL_R_DAMAGED, STR_WL_R_BIG,
    };

    return (unsigned)r < sizeof ids / sizeof ids[0] ? tr_id(ids[r]) : "?";
}

/* ------------------------------------------------------------ the keyboard */

static void close_kbd(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

static void upcase_into(char *out, int cap, const char *t)
{
    int n = 0;

    for (; t[n] && n < cap - 1; n++)
        out[n] = t[n] >= 'a' && t[n] <= 'z' ? (char)(t[n] - 'a' + 'A') : t[n];
    out[n] = 0;
}

static void on_kbd(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta && u.m) {
        const char *t = lv_textarea_get_text(u.kbd_ta);

        switch (u.field) {
        case F_TO:
            format(u.m->to, sizeof u.m->to, "%s", t);
            break;
        case F_SUBJ:
            format(u.m->subj, sizeof u.m->subj, "%s", t);
            break;
        case F_BODY:
            format(u.m->body, sizeof u.m->body, "%s", t);
            break;
        case F_PASS:
            if (t[0])
                wl_password_set(t);
            else
                wl_password_forget();
            lv_textarea_set_text(u.kbd_ta, "");     /* LVGL's copy of it gone */
            break;
        case F_GW:
            upcase_into(gw, sizeof gw, t);
            cfg_save();
            break;
        case F_PGW:
            upcase_into(pgw, sizeof pgw, t);    /* this session's packet gateway (RAM) */
            break;
        }
    } else if (u.field == F_PASS && u.kbd_ta) {
        lv_textarea_set_text(u.kbd_ta, "");
    }
    close_kbd();
    u.dirty = 1;
}

static void open_kbd(int field, const char *title, const char *text, int max, int one_line)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(u.root) - u.top - 4, th = one_line ? 36 : 70;

    close_kbd();
    u.field = field;
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, title), 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, one_line);
    lv_textarea_set_max_length(u.kbd_ta, (uint32_t)max);
    if (field == F_PASS)
        lv_textarea_set_password_mode(u.kbd_ta, true);
    lv_textarea_set_text(u.kbd_ta, text);
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, th);
    lv_obj_set_pos(u.kbd_ta, 10, 24);
    kb = lv_keyboard_create(u.kbd_panel);
    lv_keyboard_set_mode(kb, field == F_GW || field == F_PGW ? LV_KEYBOARD_MODE_TEXT_UPPER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - th - 30);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

/* ------------------------------------------------------------ the views */

static void set_view(int v)
{
    u.view = v;
    if (v != V_READ && u.m && u.m->text) {
        vPortFree(u.m->text);
        u.m->text = 0;
    }
    if (u.read_l && v != V_READ)
        lv_label_set_text(u.read_l, "");
    u.gen_shown = (unsigned)-1;         /* the list again */
    u.dirty = 1;
}

/* a message held: the station it is from or to, when that is a call (a tap reads it) */
static int pick_row(intptr_t i, struct stn_open *o)
{
    if (!u.m || i < 0 || i >= u.rows)
        return 0;
    return !stn_at_text(u.m->heads[i].who, 0, o->q.call);
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (!u.m || u.view != V_LIST || i < 0 || i >= u.rows)
        return;
    if (wl_ask_read(u.box, u.m->nums[i])) {
        kit_note(result_text(WLR_BUSY));
        return;
    }
    u.waiting = WLJ_READ;
    u.read_box = u.box;
    u.read_num = u.m->nums[i];
    u.read_date = u.m->heads[i].date;
    u.read_catalog = u.box == WL_IN;    /* LIST offered for an inbox message */
    set_view(V_READ);
}

static void ardop_route(int on)
{
    if (on && !u.ardop_mine)
        u.ardop_mine = !ardop_open();   /* receiving starts; keys nothing */
    else if (!on && u.ardop_mine) {
        ardop_close();
        u.ardop_mine = 0;
    }
}

static void connect(void)
{
    int why;

    if (u.shown.job == WLJ_CONNECT) {
        wl_ask_stop();
        if (u.ardop_mine)
            ardop_disconnect();         /* an orderly end of the ARDOP session (DISC, the ID) */
        if (u.pkt_session)
            pkt_link_data_bye();        /* the packet link let go (DISC) */
        return;
    }
    if (!wl_password_known()) {
        kit_note(result_text(WLR_NO_PASS));
        return;
    }
    if (route == WL_ROUTE_PACKET) {
        const char *g = pgw[0] ? pgw : u.shown.pkt_gw;

        if (!g[0]) {                    /* no gateway: type one (or set PACKET_GW) */
            open_kbd(F_PGW, tr(STR_WL_PGW_LINE), "", WL_GW_MAX, 1);
            return;
        }
        if (wl_ask_connect(WL_ROUTE_PACKET, g)) {
            kit_note(result_text(WLR_BUSY));
            return;
        }
        u.waiting = WLJ_CONNECT;
        u.disc_sent = 0;
        u.pkt_session = 1;
        why = pkt_link_data_connect(g);     /* the operator's touch: every BBS transmit lock */
        if (why != TXG_OK) {
            wl_ask_stop();
            u.pkt_session = 0;
            kit_note(gen_tx_why_tr(why));
        }
        return;
    }
    if (route == WL_ROUTE_ARDOP) {
        if (!gw[0]) {
            open_kbd(F_GW, tr(STR_WL_GW_LINE), gw, WL_GW_MAX, 1);
            return;
        }
        if (!u.ardop_mine) {
            kit_note(HEAP_NO_ROOM);
            return;
        }
        if (wl_ask_connect(WL_ROUTE_ARDOP, gw)) {
            kit_note(result_text(WLR_BUSY));
            return;
        }
        u.waiting = WLJ_CONNECT;
        u.disc_sent = 0;
        why = ardop_connect(gw, ARDOP_BW_DEFAULT);      /* the operator's touch: every ARDOP lock */
        if (why != TXG_OK) {
            wl_ask_stop();
            kit_note(why == TXG_LOCKED && ardop_locked() ? tr(STR_ARDOP_LOCKED)
                         : why == TXG_LOCKED || why == GEN_TX_BUSY || why == GEN_TX_NOT_READY ? tr(STR_ARDOP_NOT_NOW)
                         : gen_tx_why_tr(why));
        }
        return;
    }
    if (wl_ask_connect(WL_ROUTE_TELNET, 0))
        kit_note(result_text(WLR_BUSY));
    else
        u.waiting = WLJ_CONNECT;
}

/* the five keys, by view */
static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (!u.open || !u.m)
        return;
    if (u.view == V_LIST) {
        switch (k) {
        case 0:
            u.box = (u.box + 1) % WL_BOXES;
            u.gen_shown = (unsigned)-1;
            break;
        case 1:
            set_view(V_NEW);
            break;
        case 2:
            route = (route + 1) % WL_ROUTES;    /* TELNET -> ARDOP -> PACKET -> TELNET */
            cfg_save();
            ardop_route(route == WL_ROUTE_ARDOP);
            if (route == WL_ROUTE_ARDOP)
                open_kbd(F_GW, tr(STR_WL_GW_LINE), gw, WL_GW_MAX, 1);
            else if (route == WL_ROUTE_PACKET && !pgw[0] && !u.shown.pkt_gw[0])
                open_kbd(F_PGW, tr(STR_WL_PGW_LINE), "", WL_GW_MAX, 1);
            break;
        case 3:
            open_kbd(F_PASS, tr(STR_WL_PASS_LINE), "", WL_PASS_MAX, 1);
            break;
        case 4:
            connect();
            break;
        }
    } else if (u.view == V_READ) {
        if (k == 0) {
            if (wl_ask_delete(u.read_box, u.read_num)) {
                kit_note(result_text(WLR_BUSY));
            } else {
                u.waiting = WLJ_DELETE;
                set_view(V_LIST);
            }
        } else if (k == 1 && u.read_catalog) {
            if (!u.gw_mine)
                u.gw_mine = !wlgw_open();
            if (!u.gw_mine) {
                kit_note(HEAP_NO_ROOM);
                return;
            }
            u.gw_pending = 1;           /* asked once its settings are read (wl_ui_update) */
            u.gw_asked = 0;
            kit_note(tr(STR_WL_LIST_READING));
        }
    } else {
        switch (k) {
        case 0:
            open_kbd(F_TO, tr(STR_WL_TO_LINE), u.m->to, WL_TO_IN, 1);
            break;
        case 1:
            open_kbd(F_SUBJ, tr(STR_WL_SUBJ_LINE), u.m->subj, WL_SUBJECT_IN, 1);
            break;
        case 2:
            open_kbd(F_BODY, tr(STR_WL_BODY_LINE), u.m->body, WL_BODY_IN, 0);
            break;
        case 3:
            if (wl_ask_catalog(utc_now()))
                kit_note(result_text(WLR_BUSY));
            else
                u.waiting = WLJ_CATALOG;
            break;
        case 4:
            if (wl_ask_compose(u.m->to, u.m->subj, u.m->body, utc_now()))
                kit_note(result_text(WLR_BUSY));
            else
                u.waiting = WLJ_COMPOSE;
            break;
        }
    }
    u.dirty = 1;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.view != V_LIST) {
        set_view(V_LIST);
        return;
    }
    if (u.exit)
        u.exit();
}

static void key(int i, int y)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, 33);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    u.key_l[i] = ui_text(k, &ui_font_semi_14, UI_FG, "");
    lv_obj_align(u.key_l[i], LV_ALIGN_CENTER, 0, 0);
}

void wl_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *r;

    cfg_restore();
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    for (int i = 0; i < 2; i++) {
        u.line[i] = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.line[i], INFO_X, top + 2 + i * LINE_H);
        lv_obj_set_width(u.line[i], INFO_W);
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_CLIP);
    }
    u.list = ui_box(root, 2, top + LIST_Y, DIG_UI_KEYS_X - 8, LV_VER_RES - top - LIST_Y - 4);
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(u.list, LV_DIR_VER);
    u.read_l = ui_text(u.list, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_width(u.read_l, DIG_UI_KEYS_X - 24);
    lv_label_set_long_mode(u.read_l, LV_LABEL_LONG_WRAP);
    for (int i = 0; i < KEYS; i++)
        key(i, top + 4 + i * 36);
    r = ui_box(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(r, UI_TILE_NORMAL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(r);
    if (heap_room(sizeof *u.m) && (u.m = pvPortMalloc(sizeof *u.m)))
        memset(u.m, 0, sizeof *u.m);
    u.open = u.m && !wl_open();
    if (u.open && route == WL_ROUTE_ARDOP)
        ardop_route(1);
    u.gen_shown = (unsigned)-1;
    u.built = 1;
    u.dirty = 1;
    wl_ui_update();
}

/* ------------------------------------------------------------ drawing */

static void rows_draw(void)
{
    struct wl_head h;
    uint32_t num;
    char t[96];
    int n = 0;

    lv_obj_clean(u.list);
    u.read_l = 0;
    for (; n < SHOW && !wl_row(u.box, n, &h, &num); n++) {
        lv_obj_t *row = ui_box(u.list, 0, n * ROW_H, DIG_UI_KEYS_X - 14, ROW_H), *l;

        u.m->nums[n] = num;
        u.m->heads[n] = h;
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)n);
        stn_touch(row, STN_HOLD, pick_row, n);
        wl_row_text(t, sizeof t, &h);
        l = ui_text(row, &ui_font_semi_14, UI_FG, t);
        lv_obj_set_width(l, DIG_UI_KEYS_X - 18);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_pos(l, 2, 1);
    }
    if (!n)
        lv_obj_set_pos(ui_text(u.list, &ui_font_semi_14, UI_DIM, tr(STR_WL_EMPTY)), 2, 2);
    u.rows = n;
}

static void text_draw(const char *t)
{
    lv_obj_clean(u.list);
    u.read_l = ui_text(u.list, &ui_font_semi_14, UI_FG, t);
    lv_obj_set_width(u.read_l, DIG_UI_KEYS_X - 24);
    lv_label_set_long_mode(u.read_l, LV_LABEL_LONG_WRAP);
    lv_obj_scroll_to_y(u.list, 0, LV_ANIM_OFF);
}

static void keys_draw(void)
{
    static const uint16_t list_keys[KEYS] = { 0, STR_WL_NEW, STR_WL_ROUTE, STR_WL_PASS, 0 };
    static const uint16_t new_keys[KEYS] = { STR_WL_TO, STR_WL_SUBJ, STR_WL_TEXT, STR_WL_REQ, STR_WL_SEND };

    for (int i = 0; i < KEYS; i++) {
        const char *t = "";

        if (u.view == V_LIST)
            t = i == 0 ? box_name(u.box) : i == 4 ? (u.shown.job == WLJ_CONNECT ? tr(STR_WL_STOP) : tr(STR_WL_CONNECT))
                                                  : tr_id(list_keys[i]);
        else if (u.view == V_NEW)
            t = tr_id(new_keys[i]);
        else if (i == 0)
            t = tr(STR_WL_DELETE);
        else if (i == 1 && u.read_catalog)
            t = tr(STR_WL_LIST);
        lv_label_set_text(u.key_l[i], t);
    }
}

static const char *session_text(const struct wl_status *s)
{
    switch (s->session) {
    case WLX_CONNECTING:
        return tr(STR_WL_X_CONNECTING);
    case WLX_LOGIN:
        return tr(STR_WL_X_LOGIN);
    case WLX_MAIL:
        return tr(STR_WL_X_MAIL);
    case WLX_DONE:
        return tr(STR_WL_X_DONE);
    case WLX_FAILED:
        return tr(STR_WL_X_FAILED);
    }
    return tr(STR_WL_X_IDLE);
}

static void lines_draw(const struct wl_status *s)
{
    char t[160];

    if (!u.open) {
        lv_label_set_text(u.line[0], HEAP_NO_ROOM);
        lv_obj_set_style_text_color(u.line[0], ui_c(UI_AMBER), 0);
        return;
    }
    if (u.view == V_NEW) {
        lv_snprintf(t, sizeof t, tr(STR_WL_NEW_TO), u.m->to[0] ? u.m->to : "-");
        lv_label_set_text(u.line[0], t);
        lv_snprintf(t, sizeof t, tr(STR_WL_NEW_SUBJ), u.m->subj[0] ? u.m->subj : "-", (int)strlen(u.m->body));
        lv_label_set_text(u.line[1], t);
        return;
    }
    if (s->session != WLX_IDLE || s->job == WLJ_CONNECT)
        lv_snprintf(t, sizeof t, "%s: %s", session_text(s), s->line);
    else
        lv_snprintf(t, sizeof t, tr(STR_WL_COUNTS), s->n[WL_IN], s->n[WL_OUT], s->n[WL_SENT]);
    lv_label_set_text(u.line[0], t);
    lv_obj_set_style_text_color(u.line[0], ui_c(s->session == WLX_FAILED ? UI_AMBER : UI_FG), 0);
    if (s->job == WLJ_CONNECT && s->total)
        lv_snprintf(t, sizeof t, tr(STR_WL_PROGRESS), (unsigned)s->done, (unsigned)s->total, s->sent, s->received);
    else
        lv_snprintf(t, sizeof t, tr(STR_WL_ROUTE_LINE),
                    route == WL_ROUTE_TELNET ? tr(STR_WL_ROUTE_CMS) :
                        route == WL_ROUTE_ARDOP ? tr(STR_WL_ROUTE_ARDOP) : tr(STR_WL_ROUTE_PACKET),
                    route == WL_ROUTE_TELNET ? "" :
                        route == WL_ROUTE_ARDOP ? (gw[0] ? gw : "-") :
                        pgw[0] ? pgw : s->pkt_gw[0] ? s->pkt_gw : "-",
                    wl_password_known() ? tr(STR_WL_PASS_SET) : tr(STR_WL_PASS_NONE));
    lv_label_set_text(u.line[1], t);
}

void wl_ui_update(void)
{
    struct wl_status s;
    char *t;

    if (!u.built)
        return;
    wl_status(&s);
    /* WINLINK.TXT says ROUTE=PACKET: start there, once, after the load */
    if (!u.pkt_applied && s.loaded) {
        u.pkt_applied = 1;
        if (s.pkt_prefer && route != WL_ROUTE_PACKET) {
            ardop_route(0);
            route = WL_ROUTE_PACKET;
            u.dirty = 1;
        }
    }
    /* the job we asked for finished: what it says */
    if (u.waiting && s.job == WLJ_NONE && s.last_job == u.waiting) {
        u.waiting = 0;
        if (s.last_job == WLJ_COMPOSE || s.last_job == WLJ_CATALOG || s.last_job == WLJ_DELETE ||
            s.result != WLR_OK)
            kit_note(s.last_job == WLJ_CONNECT ? s.line : result_text(s.result));
        if ((s.last_job == WLJ_COMPOSE || s.last_job == WLJ_CATALOG) && s.result == WLR_OK && u.m) {
            u.m->to[0] = u.m->subj[0] = u.m->body[0] = 0;
            set_view(V_LIST);
        }
        if (s.last_job == WLJ_READ && s.result != WLR_OK)
            set_view(V_LIST);
    }
    /* the read text, once there */
    if (u.view == V_READ && u.m && !u.m->text && (t = wl_take_text())) {
        u.m->text = t;
        text_draw(t);
    }
    /* ARDOP: the mail over, the session ended in order by us */
    if (s.want_disc && u.ardop_mine && !u.disc_sent) {
        u.disc_sent = 1;
        ardop_disconnect();
    }
    /* PACKET: the mail over, the page ends the link (DISC) */
    if (s.want_disc && u.pkt_session && !u.disc_sent) {
        u.disc_sent = 1;
        u.pkt_session = 0;
        pkt_link_data_bye();
    }
    /* the gateway list from the message read */
    if (u.gw_mine && u.gw_pending) {
        struct wlgw_status g;

        wlgw_status(&g);
        if (!u.gw_asked && g.job == WG_NONE && !wlgw_ask_catalog(u.read_num, u.read_date))
            u.gw_asked = 1;
        else if (u.gw_asked && g.job == WG_NONE) {
            char n[96];

            u.gw_pending = 0;
            if (g.result == WGR_OK)
                lv_snprintf(n, sizeof n, tr(STR_WL_LIST_DONE), g.gateways);
            else
                lv_snprintf(n, sizeof n, "%s", g.line);
            kit_note(n);
        }
    }
    if (u.view == V_LIST && u.m && (s.gen != u.gen_shown || u.box != u.box_shown)) {
        u.gen_shown = s.gen;
        u.box_shown = u.box;
        rows_draw();
    }
    if (u.dirty || memcmp(&s, &u.shown, sizeof s)) {
        u.dirty = 0;
        u.shown = s;
        lines_draw(&s);
        keys_draw();
    }
}

void wl_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.kbd_panel = u.kbd_ta = 0;         /* deleted with the page */
    if (u.open)
        wl_close();                     /* a session stopped; the list's memory back */
    if (u.ardop_mine)
        ardop_close();                  /* an ARDOP session ended in order, then its task */
    if (u.gw_mine)
        wlgw_close();
    if (u.m) {
        if (u.m->text)
            vPortFree(u.m->text);
        memset(u.m, 0, sizeof *u.m);
        vPortFree(u.m);
    }
    u.m = 0;
    u.open = u.ardop_mine = u.gw_mine = u.pkt_session = u.pkt_applied = 0;
}
