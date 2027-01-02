/* The Hotspot Passwords page: see hsp_ui.h */
#include <stdint.h>
#include "dvdir_card.h"
#include "dvdir_pick.h"
#include "entry.h"
#include "hotspot.h"
#include "hs_card.h"
#include "hs_login.h"
#include "hs_pass.h"
#include "hs_set.h"
#include "hsp_ui.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "nt_core.h"
#include "popup.h"
#include "secret_kbd.h"
#include "settings.h"
#include "shackbox_dvdir.h"
#include "station.h"
#include "theme.h"

enum { N_BM, N_TGIF, N_FREE, N_PLUS, N_OTHER, NETS };
#define HOST_MAX 39                     /* characters: hsx_host's, nt_pass's */
#define ROW_H    30
#define LIST_ROWS 6                     /* the server list's rows */
#define LIST_H   25
#define HITS     96                     /* servers listed at most */

/* STR_HSP_HINT, a line each (one text: ShackBox's own table is full) */
enum { T_HINT, T_TEST, T_TYPE, T_TESTING, T_TAKEN, T_LINK, T_PASS_FIRST, T_ID, T_NAME, T_ROOM, T_CLOSED };

static struct {
    lv_obj_t *root, *server[NETS], *pass[NETS], *use[NETS], *test[NETS], *say;
    void (*exit)(void), (*voice)(void);
    char host[NETS][HOST_MAX + 1];
    uint16_t port[NETS];                /* 0: the protocol's own */
    int row;                            /* the one a keyboard or the list is open for */
    int saving, seen;                   /* a save asked for; the card was read */
    int testing;                        /* TEST runs, for row test_row */
    int test_row, said;                 /* said: its end, HLT_*, or 0 the hint */
    int refused;                        /* HLW_* of hs_login.h, or -T_*: not started */
} u;

/* SERVER's list: DVDIR.BIN's DMR masters (dvdir_card.h), in the heap while
 * it is open */
static struct {
    lv_obj_t *panel, *row[LIST_ROWS], *txt[LIST_ROWS], *foot;
    int open, done;                     /* the library has the file; the file looked at */
    int n, top;
    uint16_t hit[HITS];
} l;

static int u_top;                       /* the page, under the title bar */
static const char *const names[NETS] = { "BrandMeister", "TGIF", "FreeDMR", "DMR+", "DMR" };
/* what a server of the network has in its name */
static const char *const word[NETS] = { "brandmeister", "tgif", "freedmr", "dmrplus", "" };

static const char *line(int i, char *out, int size)
{
    const char *t = tr(STR_HSP_HINT), *e;
    int n = 0;

    while (i-- > 0 && (t = strchr(t, '\n')))
        t++;
    if (t) {
        e = strchr(t, '\n');
        n = e ? (int)(e - t) : (int)strlen(t);
        if (n > size - 1)
            n = size - 1;
        memcpy(out, t, (unsigned)n);
    }
    out[n] = 0;
    return out;
}

static int has(const char *t, const char *w)            /* @w in lower case */
{
    for (; *t; t++) {
        int i = 0;

        while (w[i] && (t[i] >= 'A' && t[i] <= 'Z' ? t[i] + 32 : t[i]) == w[i])
            i++;
        if (!w[i])
            return 1;
    }
    return 0;
}

/* the servers: SETUP's in the row of its network, else one the card has a
 * password for, else the network's usual one (BrandMeister: the United
 * States'; SERVER changes it). FreeDMR and DMR+ have no one server for
 * everybody: none until one is picked */
static void hosts(void)
{
    struct settings s;
    char now[sizeof s.hsx_host + 1];
    const char *card;
    int port, other = 1;

    settings_get(&s);
    memcpy(now, s.hsx_host, sizeof s.hsx_host);
    now[sizeof s.hsx_host] = 0;
    if (hs_set_net(&s) != HSN_DMR)
        now[0] = 0;                     /* a reflector's: no password goes there */
    port = s.hsx_port;
    memset(&s, 0, sizeof s);
    memset(u.port, 0, sizeof u.port);
    for (int i = 0; i < N_OTHER; i++) {
        int is = has(now, word[i]);

        card = hs_card_dmr_host(word[i]);
        format(u.host[i], sizeof u.host[0], "%s", is ? now : card ? card : i == N_BM ? "3102.master.brandmeister.network" :
               i == N_TGIF ? "tgif.network" : "");
        if (is) {
            u.port[i] = (uint16_t)port;
            other = 0;
        }
    }
    format(u.host[N_OTHER], sizeof u.host[0], "%s", other ? now : "");
    u.port[N_OTHER] = other ? (uint16_t)port : 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_voice(lv_event_t *e)
{
    (void)e;
    if (u.voice)
        u.voice();
}

/* @t as the row's server, if SETUP would take it; not saved */
static int server_set(const char *t, int port)
{
    struct settings s;
    const char *why;

    settings_get(&s);
    why = hs_set_field(&s, HSF_SERVER, t);
    memset(&s, 0, sizeof s);
    if (why) {
        menu_ui_note(why);
        return 0;
    }
    format(u.host[u.row], sizeof u.host[0], "%s", t);
    u.port[u.row] = (uint16_t)port;
    return 1;
}

static void server_done(const char *t)
{
    if (!u.root || !t[0])
        return;
    server_set(t, 0);
    hsp_ui_update();
}

static void pass_done(const char *t)
{
    if (!u.root || !t[0])
        return;                         /* nothing typed: the one there is stays */
    if (strlen(t) < HS_PASS_MIN)
        menu_ui_note(tr(STR_HOTSPOT_PASS_SHORT));
    else if (hs_card_pass_put(u.host[u.row], t))
        menu_ui_note(tr(STR_HSP_NOT_SAVED));
    else
        u.saving = 1;
    hsp_ui_update();
}

/* ------------------------------------------------- SERVER's list */

static void list_free(void)
{
    if (l.open)
        sbx_dvdir_close();              /* before the buffer goes back */
    dvdir_card_want(0);
    memset(&l, 0, sizeof l);
}

static void list_close(void)
{
    lv_obj_t *p = l.panel;

    list_free();
    if (p)
        lv_obj_delete_async(p);
}

/* the masters with the row's network in their name; none has it: all */
static void list_find(void)
{
    struct sbx_dv_entry e;
    int m = sbx_dvdir_filter(SBX_DV_BIT(SBX_DV_DMR), "", 0, 0, 0, 1);

    l.n = 0;
    for (int all = 0; all < 2 && !l.n; all++)
        for (int j = 0; j < m && l.n < HITS; j++) {
            int i = sbx_dvdir_filtered_index(j);

            if (i >= 0 && i <= 0xFFFF && !sbx_dvdir_get(i, &e) && e.host[0] &&
                (all || has(e.name, word[u.row]) || has(e.host, word[u.row])))
                l.hit[l.n++] = (uint16_t)i;
        }
}

static void list_draw(void)
{
    struct sbx_dv_entry e;
    char t[112];

    for (int r = 0; r < LIST_ROWS; r++) {
        int j = l.top + r;

        if (j >= l.n || sbx_dvdir_get(l.hit[j], &e)) {
            lv_obj_add_flag(l.row[r], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_snprintf(t, sizeof t, "%s  %s", e.name, e.host);
        lv_label_set_text(l.txt[r], t);
        lv_obj_remove_flag(l.row[r], LV_OBJ_FLAG_HIDDEN);
    }
}

/* until the card's file is there, or is not */
static void list_poll(void)
{
    const uint8_t *data;
    const char *bad;
    uint32_t n;
    int why, st;
    char t[80];

    if (!l.panel || l.done)
        return;
    st = dvdir_card_state(&data, &n, &why);
    if (st == DVC_LOADING || st == DVC_IDLE) {
        lv_label_set_text(l.foot, tr(STR_HOTSPOT_LIST_LOADING));
        return;
    }
    l.done = 1;
    if (st != DVC_READY) {
        lv_label_set_text(l.foot, why == DVW_BIG ? tr(STR_HOTSPOT_LIST_TOO_BIG) : why == DVW_HEAP ? tr(STR_HOTSPOT_LIST_NO_ROOM) :
                                  why == DVW_NOFILE ? tr(STR_HOTSPOT_LIST_NO_FILE) : tr(STR_HOTSPOT_LIST_CARD));
        return;
    }
    bad = dvdir_pick_check(data, n);
    if (!bad && sbx_dvdir_open((const char *)data, (int)n) < 0)
        bad = tr(STR_HOTSPOT_LIST_DAMAGED);
    if (bad) {
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_REFUSED), bad);
        lv_label_set_text(l.foot, t);
        dvdir_card_want(0);
        return;
    }
    l.open = 1;
    list_find();
    if (l.n)
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_TITLE), names[u.row], l.n);
    else
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_EMPTY), names[u.row]);
    lv_label_set_text(l.foot, t);
    list_draw();
}

static void on_list_row(lv_event_t *e)
{
    struct sbx_dv_entry d;
    int j = l.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (!l.open || j >= l.n || sbx_dvdir_get(l.hit[j], &d))
        return;
    if (!server_set(d.host, d.port > 0 && d.port <= 0xFFFF ? d.port : 0))
        return;
    list_close();
    hsp_ui_update();
}

static void on_list_page(lv_event_t *e)
{
    int to = l.top + (int)(intptr_t)lv_event_get_user_data(e) * LIST_ROWS;

    if (to >= 0 && to < l.n) {
        l.top = to;
        list_draw();
    }
}

static void on_list_type(lv_event_t *e)
{
    (void)e;
    list_close();
    ui_entry_open(tr(STR_HSP_SERVER), UI_ENTRY_LINE, u.host[u.row], HOST_MAX, server_done);
    ui_entry_web_enter_ok();            /* a setting: nothing sent */
}

static void on_list_return(lv_event_t *e)
{
    (void)e;
    list_close();
}

static lv_obj_t *key_on(lv_obj_t *on, int x, int y, int w, int h, lv_event_cb_t cb, int arg, const char *t)
{
    lv_obj_t *k = ui_box(on, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    lv_obj_center(ui_text(k, h < 30 ? &ui_font_semi_12 : &ui_font_semi_14, UI_FG, t));
    return k;
}

static void on_server(lv_event_t *e)
{
    int h = LV_VER_RES - UI_PAGE_TOP - u_top, y = h - UI_POPUP_RETURN_H - 6;
    char t[24];

    u.row = (int)(intptr_t)lv_event_get_user_data(e);
    list_close();
    l.panel = ui_box(u.root, 0, u_top, LV_HOR_RES, h);
    lv_obj_set_style_bg_color(l.panel, ui_c(UI_BG0), 0);
    lv_obj_set_style_bg_opa(l.panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(l.panel, LV_OBJ_FLAG_CLICKABLE);    /* nothing under it is touched */
    for (int r = 0; r < LIST_ROWS; r++) {
        l.row[r] = ui_box(l.panel, 6, 3 + r * LIST_H, LV_HOR_RES - 12, LIST_H - 2);
        ui_tile_style(l.row[r], UI_TILE_NORMAL);
        lv_obj_add_flag(l.row[r], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(l.row[r], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(l.row[r], on_list_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        l.txt[r] = ui_text(l.row[r], &ui_font_semi_14, UI_FG, "");
        lv_label_set_long_mode(l.txt[r], LV_LABEL_LONG_DOT);
        lv_obj_set_size(l.txt[r], LV_HOR_RES - 30, lv_font_get_line_height(&ui_font_semi_14));
        lv_obj_align(l.txt[r], LV_ALIGN_LEFT_MID, 8, 0);
    }
    l.foot = ui_text(l.panel, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(l.foot, 10, 4 + LIST_ROWS * LIST_H);
    key_on(l.panel, 10, y, 88, UI_POPUP_RETURN_H, on_list_type, 0, line(T_TYPE, t, sizeof t));
    key_on(l.panel, 104, y, 88, UI_POPUP_RETURN_H, on_list_page, -1, tr(STR_HOTSPOT_LIST_UP));
    key_on(l.panel, 198, y, 88, UI_POPUP_RETURN_H, on_list_page, 1, tr(STR_HOTSPOT_LIST_DOWN));
    ui_return_icon(key_on(l.panel, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_list_return, 0, ""));
    dvdir_card_want(1);
    list_poll();
}

/* ------------------------------------------------------------ TEST */

static void on_test(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    const char *pass;
    char call[sizeof ((struct settings *)0)->ft8_call + 1];
    struct hs_status hs;
    struct settings s;
    uint32_t id;

    if (u.testing)
        return;                         /* one at a time */
    u.test_row = r;
    u.said = HLT_FAILED;
    pass = u.host[r][0] ? hs_card_dmr_own(u.host[r]) : 0;
    hotspot_status(&hs);
    settings_get(&s);
    id = hs_dmr_hotspot_id(s.dmr_id, s.hsx_essid <= 99 ? s.hsx_essid : 0);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (station_call(s.ft8_call, call, sizeof call))
        call[0] = 0;
    memset(&s, 0, sizeof s);
    if (!u.host[r][0]) {
        u.said = 0;
        menu_ui_note(tr(STR_HSP_SERVER_FIRST));
    } else if (!pass || !pass[0]) {
        u.refused = -T_PASS_FIRST;
    } else if (hs.link_on) {
        u.refused = -T_LINK;            /* the same DMR ID twice: the master may drop the hotspot */
    } else if (!id || !call[0]) {
        u.refused = -T_ID;
    } else if (hs_login_start(u.host[r], u.port[r], pass, id, call) == HLT_RUNNING) {
        u.testing = 1;
        u.said = HLT_RUNNING;
    } else {
        u.refused = hs_login_why();
    }
    hsp_ui_update();
}

/* the line under the rows: the hint, or how TEST goes */
static const char *below(char *t, int size)
{
    char f[64];

    if (!u.said)
        return line(T_HINT, t, size);
    if (u.said == HLT_RUNNING || u.said == HLT_OK) {
        lv_snprintf(t, size, line(u.said == HLT_OK ? T_TAKEN : T_TESTING, f, sizeof f), names[u.test_row]);
        return t;
    }
    switch (u.refused) {
    case HLW_ID:     return tr(STR_HSS_WHY_ID);
    case HLW_PASS:   return tr(STR_HSS_WHY_PASS);
    case HLW_SILENT: return tr(STR_HSS_WHY_SILENT);
    case HLW_WIFI:   return tr(STR_HOTSPOT_WI_FI_NOT_CONNECTED);
    case HLW_NAME:   return line(T_NAME, t, size);
    case HLW_SOCKET: case HLW_MEMORY:
                     return line(T_ROOM, t, size);
    case HLW_CLOSED: return line(T_CLOSED, t, size);
    default:         return line(-u.refused, t, size);
    }
}

static void test_poll(void)
{
    int st = hs_login_poll();

    if (!u.testing)
        return;
    if (st == HLT_RUNNING) {
        struct hs_status hs;

        hotspot_status(&hs);
        if (!hs.link_on)
            return;
        hs_login_stop();                /* LINK switched on meanwhile: it goes first */
        u.refused = -T_LINK;
        st = HLT_FAILED;
    } else {
        u.refused = hs_login_why();
    }
    u.testing = 0;
    u.said = st;
}

static void on_pass(lv_event_t *e)
{
    u.row = (int)(intptr_t)lv_event_get_user_data(e);
    u.said = u.testing ? u.said : 0;
    if (!u.host[u.row][0]) {
        menu_ui_note(tr(STR_HSP_SERVER_FIRST));
        return;
    }
    ui_secret_kbd_open(names[u.row], tr(STR_WLAN_SHOW), (int)sizeof ((struct nt_pass *)0)->pass - 1, pass_done);
}

static void on_use(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;
    const char *why;
    char port[8];

    if (!u.host[r][0]) {
        menu_ui_note(tr(STR_HSP_SERVER_FIRST));
        return;
    }
    format(port, sizeof port, u.port[r] ? "%u" : "", (unsigned)u.port[r]);      /* "": the protocol's own */
    settings_get(&s);
    for (int i = 0; i < 16 && hs_set_net(&s) != HSN_DMR; i++)
        hs_set_next(&s, HSF_NET);
    why = hs_set_field(&s, HSF_SERVER, u.host[r]);
    if (!why)
        why = hs_set_field(&s, HSF_PORT, port);
    if (!why)
        settings_set(&s);
    memset(&s, 0, sizeof s);
    menu_ui_note(why ? why : tr(STR_HSP_USED));
    hsp_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int arg, const char *t)
{
    return key_on(u.root, x, y, w, h, cb, arg, t);
}

static lv_obj_t *text(int x, int y, int w, int colour, const char *t, const lv_font_t *f)
{
    lv_obj_t *l = ui_text(u.root, f, colour, t);

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(f));
    return l;
}

void hsp_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*voice)(void))
{
    int y = top + 4;
    lv_obj_t *k;
    char t[24];

    memset(&u, 0, sizeof u);
    memset(&l, 0, sizeof l);
    u_top = top;
    u.root = root;
    u.exit = exit;
    u.voice = voice;
    hs_card_request();
    hosts();
    for (int i = 0; i < NETS; i++, y += ROW_H) {
        text(10, y - 1, 104, UI_FG, names[i], &ui_font_semi_12);
        u.pass[i] = text(118, y - 1, 104, UI_DIM, "", &ui_font_semi_12);
        u.server[i] = text(10, y + 12, 212, UI_DIM, "", &ui_font_semi_12);
        key(226, y, 62, ROW_H - 3, on_server, i, tr(STR_HSP_SERVER));
        key(291, y, 84, ROW_H - 3, on_pass, i, tr(STR_HSP_PASSWORD));
        u.test[i] = key(378, y, 46, ROW_H - 3, on_test, i, line(T_TEST, t, sizeof t));
        u.use[i] = key(427, y, 46, ROW_H - 3, on_use, i, tr(STR_DVMEM_USE));
    }
    u.say = text(10, y + 2, LV_HOR_RES - 20, UI_AMBER, "", &ui_font_semi_14);
    y = LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6;
    key(10, y, 220, UI_POPUP_RETURN_H, on_voice, 0, "EchoLink, AllStar");
    k = key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, "");
    ui_return_icon(k);
    hsp_ui_update();
}

static void put(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

void hsp_ui_update(void)
{
    struct settings s;
    char now[sizeof s.hsx_host + 1];
    char t[96];
    int r, dmr;

    if (!u.root)
        return;
    list_poll();
    test_poll();
    if (!u.seen && hs_card_done()) {
        u.seen = 1;
        hosts();
    }
    r = hs_card_pass_state();
    if (u.saving && r != HCP_BUSY) {
        u.saving = 0;
        menu_ui_note(r == HCP_SAVED ? tr(STR_SETUP_SAVED) : tr(STR_HSP_NOT_SAVED));
    }
    settings_get(&s);
    memcpy(now, s.hsx_host, sizeof s.hsx_host);
    now[sizeof s.hsx_host] = 0;
    dmr = hs_set_net(&s) == HSN_DMR;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < NETS; i++) {
        const char *p = u.host[i][0] ? hs_card_dmr_own(u.host[i]) : 0;

        put(u.server[i], u.host[i][0] ? u.host[i] : "-");
        put(u.pass[i], p && p[0] ? "********" : tr(STR_HSP_NONE));      /* never how long it is */
        ui_tile_style(u.use[i], dmr && u.host[i][0] && !strcmp(now, u.host[i]) ? UI_TILE_CYAN : UI_TILE_NORMAL);
        ui_tile_style(u.test[i], u.testing && u.test_row == i ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    put(u.say, below(t, sizeof t));
    lv_obj_set_style_text_color(u.say, ui_c(u.said == HLT_OK ? UI_GREEN : UI_AMBER), 0);
}

void hsp_ui_closed(void)
{
    hs_login_stop();
    list_free();                        /* the panel goes with the page */
    u.root = 0;
}
