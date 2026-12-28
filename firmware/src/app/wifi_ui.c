/* The WLAN SET page (wifi_ui.h): the Wi-Fi's switch, state and network,
 * the scan list and the keyboard for a name or a password, and the root
 * certificates' switch (wifi_roots.h) with what it does. */
#include <stdint.h>

#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "wifi.h"
#include "wifi_roots.h"
#include "netcon.h"
#include "wifi_ui.h"
#include "lang.h"
#include "web_kbd_lv.h"

#define LBL_X   14
#define VAL_X   140
#define ROW_H   23
#define KEY_W   88
#define KEY_H   34
#define SIDE_X  (LV_HOR_RES - 10 - KEY_W)       /* SCAN, EDIT */
#define NET_H   34                              /* a row of the scan list */

enum { K_OFF, K_ON, K_SCAN, K_EDIT, K_SSID, K_RETURN, K_RESCAN, K_LIST_CLOSE, K_ROOTS, K_ROOTS_OFF, K_ROOTS_ON, K_ROOTS_CLOSE,
       K_SAVED, K_SAVED_CLOSE, K_ADD };
enum kbd_for { KBD_NONE, KBD_SSID, KBD_PASS };
#define SHOW_W 84                       /* the password's SHOW key */

static struct {
    lv_obj_t *root;
    int top, h;
    lv_obj_t *k_off, *k_on, *status, *ssid, *pass, *ip, *mac, *con, *msg, *k_scan, *k_edit;
    lv_obj_t *list, *list_rows, *list_note;     /* the scan list, while open */
    lv_obj_t *saved, *saved_rows;               /* the networks saved, while open */
    int saved_again;                            /* ... to be drawn again */
    int forget;                                 /* ... the one whose FORGET was touched once; -1 none */
    int add;                                    /* the keyboard is for SAVED's list, not to join now */
    int secure;                                 /* the network picked asks for a password (the scan's word) */
    lv_obj_t *roots;                            /* Root certificates' value on the page */
    lv_obj_t *r_panel, *r_off, *r_on, *r_state, *r_again; /* what it does and its switch, while open */
    char roots_shown[64];
    lv_obj_t *kbd_panel, *kbd_ta;               /* the keyboard, while open */
    enum kbd_for kbd_for;
    char want_ssid[WIFI_SSID_MAX + 1];          /* the network the password is for */
    uint32_t changes;                           /* wifi_status's, as shown */
    int on_shown, list_shown;
    void (*exit)(void);
} w;

static void open_list(void);
static void close_list(void);
static void open_keyboard(enum kbd_for what, const char *title);
static void close_keyboard(void);
static void on_saved(lv_event_t *e);
static void on_saved_edit(lv_event_t *e);
static void on_saved_forget(lv_event_t *e);
static void open_saved(void);
static void close_saved(void);
static void open_roots(void);
static void close_roots(void);
static void roots_update(void);

/* ------------------------------------------------------------ helpers */

static void on_key(lv_event_t *e);

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int kw, int kh, int id, const char *name)
{
    lv_obj_t *k = ui_box(parent, x, y, kw, kh);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    if (*name)
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, name));
    return k;
}

/* the first row, with the switch, is the higher one */
static int row_y(int i)
{
    return w.top + 5 + i * ROW_H - (i ? 0 : 2);
}

/* a row's dim label, and the label for its value */
static lv_obj_t *row(int i, const char *name)
{
    int y = row_y(i);
    lv_obj_t *l = ui_text(w.root, &ui_font_semi_14, UI_DIM, name);

    lv_obj_set_pos(l, LBL_X, y + 3);
    l = ui_text(w.root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(l, VAL_X, y + 2);
    return l;
}

static void ip_text(char *t, int size, uint32_t ip)
{
    format(t, size, "%lu.%lu.%lu.%lu", ip >> 24 & 255, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}

/* ------------------------------------------------------------ Root certificates */

static int roots_mark(struct settings *s, void *arg)
{
    uint8_t to = *(int *)arg ? WIFI_ROOTS_ON : WIFI_ROOTS_OFF;

    if (s->wifi_roots == to)
        return 0;
    s->wifi_roots = to;
    return 1;
}

/* the Wi-Fi task follows it at its next turn (wifi.c) */
static void roots_set(int on)
{
    settings_update(roots_mark, &on);
    roots_update();
}

/* ------------------------------------------------------------ keys */

/* @ssid's password on the keyboard: the one saved is in the field, as
 * stars, so a look at it, or an OK, changes nothing */
static void edit_pass(const char *ssid)
{
    char t[64], pass[WIFI_PASS_MAX + 1];

    format(w.want_ssid, sizeof w.want_ssid, "%s", ssid);
    w.secure = 0;
    format(t, sizeof t, tr(STR_WLAN_PASSWORD_FOR), w.want_ssid);
    open_keyboard(KBD_PASS, t);
    if (wifi_saved_pass(w.want_ssid, pass) && w.kbd_ta)
        lv_textarea_set_text(w.kbd_ta, pass);
    memset(pass, 0, sizeof pass);
}

static void on_key(lv_event_t *e)
{
    struct wifi_status s;

    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case K_OFF:
        wifi_set_on(0);
        break;
    case K_ON:
        wifi_set_on(1);
        break;
    case K_SCAN:
        wifi_status(&s);
        if (!s.on) {
            menu_ui_note(tr(STR_WLAN_TURN_WLAN_ON_FIRST));
            break;
        }
        wifi_scan();
        open_list();
        break;
    case K_RESCAN:
        wifi_scan();
        break;
    case K_EDIT:
        wifi_status(&s);
        if (!s.ssid[0]) {
            menu_ui_note(tr(STR_WLAN_CHOOSE_A_NETWORK_FIRST));
            break;
        }
        w.add = 0;
        edit_pass(s.ssid);
        break;
    case K_SAVED:
        open_saved();
        break;
    case K_SAVED_CLOSE:
        close_saved();
        break;
    case K_ADD:
        w.add = 1;
        w.secure = 0;
        open_keyboard(KBD_SSID, tr(STR_WLAN_NETWORK_NAME_SSID));
        break;
    case K_SSID:
        w.add = w.secure = 0;
        open_keyboard(KBD_SSID, tr(STR_WLAN_NETWORK_NAME_SSID));
        break;
    case K_LIST_CLOSE:
        close_list();
        break;
    case K_ROOTS:
        open_roots();
        break;
    case K_ROOTS_OFF:
    case K_ROOTS_ON:
        roots_set((int)(intptr_t)lv_event_get_user_data(e) == K_ROOTS_ON);
        break;
    case K_ROOTS_CLOSE:
        close_roots();
        break;
    default:
        if (w.exit)
            w.exit();
        break;
    }
}

/* ------------------------------------------------------------ Root certificates: the panel */

/* the row's value and the panel's, when either changed */
static void roots_update(void)
{
    struct wifi_roots_status r;
    int on = wifi_roots_wanted(), gave_up;
    char t[64];

    wifi_roots_status(&r);
    gave_up = r.result == WIFI_ROOTS_GAVE_UP;
    if (!on)
        format(t, sizeof t, "%s", tr(STR_WLAN_OFF_2));
    else if (r.result == WIFI_ROOTS_OK)
        format(t, sizeof t, tr(STR_WLAN_ROOTS_THERE), r.present, r.all);
    else if (r.result == WIFI_ROOTS_MODULE_ERR)
        format(t, sizeof t, tr(STR_WLAN_ROOTS_REFUSED), r.err);
    else if (gave_up)
        format(t, sizeof t, tr(STR_WLAN_ROOTS_GAVE_UP), r.err);
    else
        format(t, sizeof t, "%s", tr(STR_WLAN_ROOTS_WAIT));
    if (!strcmp(t, w.roots_shown))
        return;
    memcpy(w.roots_shown, t, sizeof t);
    lv_label_set_text(w.roots, t);
    lv_obj_set_style_text_color(w.roots, ui_c(on && (gave_up || r.result == WIFI_ROOTS_MODULE_ERR) ? UI_AMBER : on ? UI_FG : UI_DIM), 0);
    if (w.r_panel) {
        ui_tile_style(w.r_off, on ? UI_TILE_NORMAL : UI_TILE_CYAN);
        ui_tile_style(w.r_on, on ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_label_set_text(w.r_state, on ? t : "");
        lv_label_set_text(w.r_again, on && gave_up ? tr(STR_WLAN_ROOTS_AGAIN) : "");
    }
}

static void open_roots(void)
{
    int ph = w.h - w.top - 8, pw = LV_HOR_RES - 12;
    lv_obj_t *l;

    if (w.r_panel)
        return;
    w.r_panel = ui_box(w.root, 6, w.top + 4, pw, ph);
    ui_panel_style(w.r_panel, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(w.r_panel, LV_OBJ_FLAG_CLICKABLE);      /* touches stop here */
    lv_obj_set_pos(ui_text(w.r_panel, &ui_font_bold_16, UI_FG, tr(STR_WLAN_ROOTS)), 10, 6);
    l = ui_text(w.r_panel, &ui_font_semi_14, UI_FG, tr(STR_WLAN_ROOTS_WHAT));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, pw - 20);
    lv_obj_set_pos(l, 10, 30);
    /* under it: what to do when it stopped trying */
    w.r_again = ui_text(w.r_panel, &ui_font_semi_14, UI_AMBER, "");
    lv_label_set_long_mode(w.r_again, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(w.r_again, pw - 20);
    lv_obj_set_pos(w.r_again, 10, 122);
    w.r_off = key(w.r_panel, 10, ph - KEY_H - 8, 64, KEY_H, K_ROOTS_OFF, tr(STR_WLAN_OFF_2));
    w.r_on = key(w.r_panel, 78, ph - KEY_H - 8, 64, KEY_H, K_ROOTS_ON, tr(STR_WLAN_ON));
    w.r_state = ui_text(w.r_panel, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(w.r_state, 152, ph - KEY_H + 1);
    ui_return_icon(key(w.r_panel, pw - KEY_W - 8, ph - KEY_H - 8, KEY_W, KEY_H, K_ROOTS_CLOSE, ""));
    w.roots_shown[0] = 0;
    roots_update();
}

static void close_roots(void)
{
    if (w.r_panel)
        lv_obj_delete_async(w.r_panel);
    w.r_panel = 0;
}

/* ------------------------------------------------------------ the scan list */

/* w.want_ssid with @pass: joined, or only saved (SAVED's ADD); 0 done */
static int set_network(const char *pass)
{
    if (w.add ? wifi_save(w.want_ssid, pass) : wifi_set_network(w.want_ssid, pass)) {
        menu_ui_note(tr(STR_WLAN_SAVED_FULL));
        return -1;
    }
    return 0;
}

/* @ssid is saved, with a password if @secure, without if not */
static int saved_as(const char *ssid, int secure)
{
    char name[WIFI_SSID_MAX + 1];

    for (int i = 0, pass; wifi_saved(i, name, &pass); i++)
        if (!strcmp(name, ssid))
            return !pass == !secure;
    return 0;
}

static void on_net(lv_event_t *e)
{
    struct wifi_status s;
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    wifi_status(&s);
    if (i >= s.scan_n)
        return;
    format(w.want_ssid, sizeof w.want_ssid, "%s", s.scan[i].ssid);
    close_list();
    w.add = 0;
    w.secure = s.scan[i].secure;
    if (saved_as(w.want_ssid, s.scan[i].secure) && wifi_join_saved(w.want_ssid))
        return;                         /* known: joined with the password it has (wrong now: EDIT) */
    if (s.scan[i].secure) {
        char t[64];

        format(t, sizeof t, tr(STR_WLAN_PASSWORD_FOR), w.want_ssid);
        open_keyboard(KBD_PASS, t);
    } else {
        set_network("");
    }
}

static void fill_list(const struct wifi_status *s)
{
    char t[24];

    lv_obj_clean(w.list_rows);
    lv_label_set_text(w.list_note, s->scanning ? tr(STR_WLAN_SCANNING) : s->scan_n > 0 ? ""
                      : s->scan_n == 0 ? tr(STR_WLAN_NO_NETWORK_HEARD) : "");
    for (int i = 0; i < s->scan_n; i++) {
        lv_obj_t *r = ui_box(w.list_rows, 0, i * (NET_H + 4), lv_obj_get_width(w.list_rows) - 8, NET_H), *l;

        ui_tile_style(r, UI_TILE_NORMAL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_net, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        l = ui_text(r, &ui_font_bold_16, UI_FG, s->scan[i].ssid);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        format(t, sizeof t, "%d dBm", s->scan[i].rssi);
        l = ui_text(r, &ui_font_semi_14, s->scan[i].rssi > -60 ? UI_GREEN : s->scan[i].rssi > -75
                    ? UI_FG : UI_DIM, t);
        lv_obj_align(l, LV_ALIGN_RIGHT_MID, -56, 0);
        l = ui_text(r, &ui_font_semi_14, UI_DIM, s->scan[i].secure ? tr(STR_WLAN_WPA) : tr(STR_WLAN_OPEN));
        lv_obj_align(l, LV_ALIGN_RIGHT_MID, -10, 0);
    }
}

static void open_list(void)
{
    lv_obj_t *t;
    int ph = w.h - w.top - 8;

    if (w.list)
        return;
    w.list = ui_box(w.root, 6, w.top + 4, LV_HOR_RES - 12, ph);
    ui_panel_style(w.list, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    t = ui_text(w.list, &ui_font_bold_16, UI_FG, tr(STR_WLAN_NETWORKS));
    lv_obj_set_pos(t, 10, 6);
    w.list_note = ui_text(w.list, &ui_font_semi_14, UI_AMBER, "");
    lv_obj_set_pos(w.list_note, 120, 8);
    w.list_rows = ui_box(w.list, 8, 32, LV_HOR_RES - 12 - 16 - KEY_W - 8, ph - 40);
    lv_obj_add_flag(w.list_rows, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(w.list_rows, LV_DIR_VER);
    key(w.list, LV_HOR_RES - 12 - KEY_W - 8, 32, KEY_W, KEY_H, K_RESCAN, tr(STR_WLAN_RESCAN));
    ui_return_icon(key(w.list, LV_HOR_RES - 12 - KEY_W - 8, ph - KEY_H - 8, KEY_W, KEY_H,
                       K_LIST_CLOSE, ""));
    w.list_shown = -1;                          /* filled at the next update */
    w.changes--;
}

static void close_list(void)
{
    if (w.list)
        lv_obj_delete_async(w.list);
    w.list = w.list_rows = w.list_note = 0;
}

/* ------------------------------------------------------------ the networks saved */

#define SAVED_KEY_W 84

static void fill_saved(void)
{
    struct wifi_status st;
    char name[WIFI_SSID_MAX + 1];
    int wide = lv_obj_get_width(w.saved_rows) - 8, i = 0;

    wifi_status(&st);
    lv_obj_clean(w.saved_rows);
    for (int pass; wifi_saved(i, name, &pass); i++) {
        int y = i * (NET_H + 4), now = !strcmp(name, st.ssid), sure = w.forget == i;
        lv_obj_t *r = ui_box(w.saved_rows, 0, y, wide - 2 * (SAVED_KEY_W + 4), NET_H), *l;

        ui_tile_style(r, now ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_saved, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        l = ui_text(r, &ui_font_bold_16, UI_FG, name);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_size(l, wide - 2 * (SAVED_KEY_W + 4) - 16, 20);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        r = ui_box(w.saved_rows, wide - 2 * SAVED_KEY_W - 4, y, SAVED_KEY_W, NET_H);
        ui_tile_style(r, UI_TILE_NORMAL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_saved_edit, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(ui_text(r, &ui_font_semi_14, UI_FG, tr(STR_WLAN_EDIT)));
        r = ui_box(w.saved_rows, wide - SAVED_KEY_W, y, SAVED_KEY_W, NET_H);
        ui_tile_style(r, sure ? UI_TILE_AMBER : UI_TILE_NORMAL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_saved_forget, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(ui_text(r, &ui_font_semi_14, UI_FG, sure ? tr(STR_WLAN_SURE) : tr(STR_WLAN_FORGET)));
    }
    if (!i)
        lv_obj_set_pos(ui_text(w.saved_rows, &ui_font_semi_14, UI_DIM, tr(STR_WLAN_NONE_SAVED)), 4, 8);
}

/* a name touched: joined */
static void on_saved(lv_event_t *e)
{
    struct wifi_status st;
    char name[WIFI_SSID_MAX + 1];
    int pass;

    if (!wifi_saved((int)(intptr_t)lv_event_get_user_data(e), name, &pass))
        return;
    wifi_status(&st);
    if (!st.on)
        menu_ui_note(tr(STR_WLAN_TURN_WLAN_ON_FIRST));
    wifi_join_saved(name);
    close_saved();
}

static void on_saved_edit(lv_event_t *e)
{
    char name[WIFI_SSID_MAX + 1];
    int pass;

    if (!wifi_saved((int)(intptr_t)lv_event_get_user_data(e), name, &pass))
        return;
    w.add = 1;                          /* changed where it is; joined only if it is the one chosen */
    edit_pass(name);
}

/* FORGET: a first touch asks, a second one does it */
static void on_saved_forget(lv_event_t *e)
{
    char name[WIFI_SSID_MAX + 1];
    int i = (int)(intptr_t)lv_event_get_user_data(e), pass;

    if (w.forget == i && wifi_saved(i, name, &pass)) {
        wifi_forget(name);
        w.forget = -1;
    } else {
        w.forget = i;
    }
    w.saved_again = 1;                  /* (not from its own key's event) */
}

static void open_saved(void)
{
    int ph = w.h - w.top - 8;

    if (w.saved)
        return;
    w.forget = -1;
    w.saved = ui_box(w.root, 6, w.top + 4, LV_HOR_RES - 12, ph);
    ui_panel_style(w.saved, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(w.saved, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(w.saved, &ui_font_bold_16, UI_FG, tr(STR_WLAN_SAVED_TITLE)), 10, 6);
    w.saved_rows = ui_box(w.saved, 8, 32, LV_HOR_RES - 12 - 16, ph - 32 - KEY_H - 16);
    lv_obj_add_flag(w.saved_rows, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(w.saved_rows, LV_DIR_VER);
    lv_obj_update_layout(w.saved_rows);
    key(w.saved, 8, ph - KEY_H - 8, KEY_W, KEY_H, K_ADD, tr(STR_WLAN_ADD));
    ui_return_icon(key(w.saved, LV_HOR_RES - 12 - KEY_W - 8, ph - KEY_H - 8, KEY_W, KEY_H, K_SAVED_CLOSE, ""));
    fill_saved();
}

static void close_saved(void)
{
    if (w.saved)
        lv_obj_delete_async(w.saved);
    w.saved = w.saved_rows = 0;
}

/* ------------------------------------------------------------ the keyboard */

/* @text is w.want_ssid's password already */
static int is_saved_pass(const char *text)
{
    char was[WIFI_PASS_MAX + 1];
    int same = wifi_saved_pass(w.want_ssid, was) && !strcmp(was, text);

    memset(was, 0, sizeof was);
    return same;
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    const char *text;

    if (c == LV_EVENT_CANCEL) {
        close_keyboard();
        return;
    }
    if (c != LV_EVENT_READY)
        return;
    text = lv_textarea_get_text(w.kbd_ta);
    if (w.kbd_for == KBD_SSID) {
        char t[64];

        if (!*text) {
            close_keyboard();
            return;
        }
        format(w.want_ssid, sizeof w.want_ssid, "%s", text);
        close_keyboard();
        if (saved_as(w.want_ssid, 1)) { /* known: its password is there, as stars */
            edit_pass(w.want_ssid);
            return;
        }
        format(t, sizeof t, tr(STR_WLAN_PASSWORD_FOR_EMPTY_OPEN), w.want_ssid);
        open_keyboard(KBD_PASS, t);
        return;
    }
    if (!*text) {                       /* emptied: never the way to lose a password */
        char was[WIFI_PASS_MAX + 1];
        int had = wifi_saved_pass(w.want_ssid, was) && was[0];

        memset(was, 0, sizeof was);
        if (had || w.secure) {
            menu_ui_note(had ? tr(STR_WLAN_PASSWORD_KEPT) : tr(STR_WLAN_A_WPA_PASSWORD_HAS));
            if (had)
                close_keyboard();
            return;
        }
    }
    if (lv_strlen(text) && (lv_strlen(text) < 8 || lv_strlen(text) > WIFI_PASS_MAX)) {
        menu_ui_note(tr(STR_WLAN_A_WPA_PASSWORD_HAS));
        return;
    }
    if (is_saved_pass(text) && w.add) {
        close_keyboard();               /* looked at, not changed */
        return;
    }
    if (set_network(text))
        return;
    close_keyboard();
    w.saved_again = 1;
}

/* SHOW / HIDE beside the password: stars, or what was typed. Each time the
 * keyboard opens it starts with stars */
static void on_show(lv_event_t *e)
{
    bool hide;

    if (!w.kbd_ta || w.kbd_for != KBD_PASS)
        return;
    hide = !lv_textarea_get_password_mode(w.kbd_ta);
    if (!hide && !menu_ui_by_hand()) {  /* a saved password: never shown to the console or the web page */
        menu_ui_note(tr(STR_WLAN_SHOW_BY_HAND));
        return;
    }
    lv_textarea_set_password_mode(w.kbd_ta, hide);
    lv_label_set_text(lv_event_get_user_data(e), hide ? tr(STR_WLAN_SHOW) : tr(STR_WLAN_HIDE));
}

static void open_keyboard(enum kbd_for what, const char *title)
{
    lv_obj_t *t, *kb;
    int ph = w.h - w.top - 4;

    close_keyboard();
    w.kbd_for = what;
    w.kbd_panel = ui_box(w.root, 0, w.top, LV_HOR_RES, ph);
    ui_panel_style(w.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    t = ui_text(w.kbd_panel, &ui_font_semi_14, UI_DIM, title);
    lv_obj_set_pos(t, 10, 4);
    w.kbd_ta = lv_textarea_create(w.kbd_panel);
    lv_textarea_set_one_line(w.kbd_ta, true);
    lv_textarea_set_max_length(w.kbd_ta, what == KBD_SSID ? WIFI_SSID_MAX : WIFI_PASS_MAX);
    lv_obj_set_style_text_font(w.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(w.kbd_ta, LV_HOR_RES - 20 - (what == KBD_PASS ? SHOW_W + 6 : 0), 36);
    lv_obj_set_pos(w.kbd_ta, 10, 24);
    if (what == KBD_PASS) {
        lv_obj_t *k = ui_box(w.kbd_panel, LV_HOR_RES - 10 - SHOW_W, 24, SHOW_W, 36), *l;

        lv_textarea_set_password_bullet(w.kbd_ta, "*");
        lv_textarea_set_password_show_time(w.kbd_ta, 0);        /* never the last key, only SHOW */
        lv_textarea_set_password_mode(w.kbd_ta, true);
        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        l = ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_WLAN_SHOW));
        lv_obj_center(l);
        lv_obj_add_event_cb(k, on_show, LV_EVENT_CLICKED, l);
    }
    kb = lv_keyboard_create(w.kbd_panel);
    ui_keyboard_look(kb);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, w.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void close_keyboard(void)
{
    if (w.kbd_panel)
        lv_obj_delete_async(w.kbd_panel);
    w.kbd_panel = w.kbd_ta = 0;
    w.kbd_for = KBD_NONE;
}

/* ------------------------------------------------------------ the page */

void wifi_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int ky;

    lv_obj_update_layout(root);
    w.h = lv_obj_get_height(root);
    w.root = root;
    w.top = top;
    w.exit = exit;
    w.list = w.kbd_panel = w.r_panel = w.saved = w.saved_rows = 0;
    w.saved_again = 0;
    w.roots_shown[0] = 0;
    w.kbd_for = KBD_NONE;
    ky = w.h - KEY_H - 4;

    row(0, tr(STR_WLAN_WLAN));
    w.k_off = key(root, VAL_X, top + 2, 64, 24, K_OFF, tr(STR_WLAN_OFF_2));
    w.k_on = key(root, VAL_X + 68, top + 2, 64, 24, K_ON, tr(STR_WLAN_ON));
    w.status = row(1, tr(STR_WLAN_STATUS));
    w.ssid = row(2, tr(STR_WLAN_SSID));
    /* the SSID's value is a key too: typing a hidden network's name */
    lv_obj_add_flag(w.ssid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(w.ssid, 8);
    lv_obj_add_event_cb(w.ssid, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)K_SSID);
    w.pass = row(3, tr(STR_WLAN_PASSWORD));
    w.ip = row(4, tr(STR_WLAN_IP_ADDRESS));
    w.mac = row(5, tr(STR_WLAN_MAC_ADDRESS));
    w.con = row(6, tr(STR_WLAN_CONSOLE));
    key(root, SIDE_X, row_y(1) - 1, KEY_W, 21, K_SAVED, tr(STR_WLAN_SAVED));
    w.k_scan = key(root, SIDE_X, row_y(2) - 1, KEY_W, 21, K_SCAN, tr(STR_WLAN_SCAN));
    w.k_edit = key(root, SIDE_X, row_y(3) - 1, KEY_W, 21, K_EDIT, tr(STR_WLAN_EDIT));
    w.roots = row(7, tr(STR_WLAN_ROOTS));
    key(root, SIDE_X, row_y(7) - 1, KEY_W, 21, K_ROOTS, tr(STR_WLAN_ROOTS_KEY));
    w.msg = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(w.msg, LBL_X, ky + 9);
    ui_return_icon(key(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, ky, UI_POPUP_RETURN_W, KEY_H,
                       K_RETURN, ""));
    w.on_shown = -1;
    w.list_shown = -1;
    w.changes = 0xFFFFFFFFu;                    /* the first update draws all */
    wifi_ui_update();
}

int wifi_ui_typing_secret(void)
{
    return w.root && w.kbd_panel && w.kbd_for == KBD_PASS;
}

void wifi_ui_closed(void)
{
    w.root = w.list = w.kbd_panel = w.r_panel = w.saved = w.saved_rows = 0;
}

int wifi_ui_back(void)
{
    if (w.kbd_panel) {
        close_keyboard();
        return 1;
    }
    if (w.list) {
        close_list();
        return 1;
    }
    if (w.saved) {
        close_saved();
        return 1;
    }
    if (w.r_panel) {
        close_roots();
        return 1;
    }
    return 0;
}

void wifi_ui_update(void)
{
    static struct wifi_status s;                /* big (the scan): not on the stack */
    static const uint16_t names[] = {
        STR_WLAN_OFF, STR_WLAN_STARTING, STR_WLAN_ON_NO_NETWORK_CHOSEN, STR_WLAN_JOINING,
        STR_WLAN_JOINED_WAITING_FOR_AN, STR_WLAN_CONNECTED, STR_WLAN_FAILED,
    };
    const uint32_t colours[] = {       /* the theme's: not static */
        UI_FAINT, UI_AMBER, UI_DIM, UI_AMBER, UI_AMBER, UI_GREEN, UI_RED,
    };
    char t[64];

    if (!w.root)
        return;
    roots_update();
    if (w.saved_again && w.saved)
        fill_saved();
    w.saved_again = 0;
    wifi_status(&s);
    if (s.changes == w.changes)
        return;
    w.changes = s.changes;

    if (s.on != w.on_shown) {
        w.on_shown = s.on;
        ui_tile_style(w.k_off, s.on ? UI_TILE_NORMAL : UI_TILE_CYAN);
        ui_tile_style(w.k_on, s.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    if (s.state == WIFI_CONNECTED && s.rssi)
        format(t, sizeof t, "%s  %d dBm", tr_id(names[s.state]), s.rssi);
    else
        format(t, sizeof t, "%s", tr_id(names[s.state]));
    lv_label_set_text(w.status, t);
    lv_obj_set_style_text_color(w.status, ui_c(colours[s.state]), 0);
    lv_label_set_text(w.ssid, s.ssid[0] ? s.ssid : tr(STR_WLAN_NONE_SCAN_OR_TOUCH));
    lv_obj_set_style_text_color(w.ssid, ui_c(s.ssid[0] ? UI_FG : UI_DIM), 0);
    lv_label_set_text(w.pass, !s.ssid[0] ? "-" : s.have_pass ? "********" : tr(STR_WLAN_NONE_OPEN));
    if (s.ip) {
        ip_text(t, sizeof t, s.ip);
        lv_label_set_text_fmt(w.ip, tr(STR_WLAN_DHCP), t);
    } else {
        lv_label_set_text(w.ip, "-");
    }
    if (s.have_mac)
        lv_label_set_text_fmt(w.mac, "%02x:%02x:%02x:%02x:%02x:%02x", s.mac[0], s.mac[1],
                              s.mac[2], s.mac[3], s.mac[4], s.mac[5]);
    else
        lv_label_set_text(w.mac, "-");
    /* the command line on the network: where to reach it, who is in */
    if (!s.console_on) {
        lv_label_set_text(w.con, tr(STR_WLAN_OFF_3));
    } else if (s.console_client) {
        ip_text(t, sizeof t, s.console_client);
        lv_label_set_text_fmt(w.con, tr(STR_WLAN_PORT_IN), NETCON_PORT, t);
    } else {
        lv_label_set_text_fmt(w.con, tr(STR_WLAN_PORT), NETCON_PORT,
                              s.console_has_pass ? tr(STR_WLAN_PASSWORD_2) : "",
                              s.console_listening ? "" : tr(STR_WLAN_ONCE_CONNECTED));
    }
    lv_obj_set_style_text_color(w.con, ui_c(s.console_client ? UI_GREEN : UI_FG), 0);
    lv_label_set_text(w.msg, s.msg);
    lv_obj_set_style_text_color(w.msg, ui_c(s.state == WIFI_FAILED ? UI_RED : UI_DIM), 0);

    if (w.list) {
        int key_now = s.scanning ? -2 : s.scan_n;

        if (key_now != w.list_shown) {          /* not on every change: the scroll stays */
            w.list_shown = key_now;
            fill_list(&s);
        }
    }
}
