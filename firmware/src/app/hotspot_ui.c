/* MENU > DV > DV GW: see hotspot_ui.h. It reads hotspot_status() and asks
 * hotspot.c for changes; it sends nothing itself and has no transmit key. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "hotspot.h"
#include "hotspot_ui.h"
#include "hotspot_tx.h"
#include "hs_set.h"
#include "hs_save_ui.h"
#include "hs_ids_ui.h"
#include "hs_live_ui.h"
#include "hbp.h"
#include "hs_fm.h"
#include "hs_net.h"
#include "hs_nets.h"
#include "hs_pass.h"
#include "hs_tune.h"
#include "hs_pos.h"
#include "nt.h"
#include "ids.h"
#include "scout_run.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "settings.h"
#include "stn_touch.h"
#include "theme.h"
#include "lang.h"
#include "web_kbd_lv.h"
#include "heap_room.h"
#include "dvdir_card.h"
#include "dvdir_pick.h"
#include "shackbox_dvdir.h"
#include "gps.h"
#include "timeset.h"
#include "utc_clock.h"
#include "tx_guard.h"
#include "hs_air.h"

#define LBL_X   10
#define VAL_X   66
#define KEY_X   (LV_HOR_RES - 10 - UI_POPUP_RETURN_W)
#define KEY_W   UI_POPUP_RETURN_W
#define KEY_H   34
#define KEY_Y0  26                      /* LINK; then REFL, MOD, HOST KEY_STEP apart */
#define KEY_STEP 38
#define TERM_W  76                      /* the last row: LIVE, TERM, return */
#define TERM_X  (KEY_X - 6 - TERM_W)
#define LIVE_W  52
#define LIVE_X  (TERM_X - 6 - LIVE_W)

enum kbd_for { KBD_NONE, KBD_REF, KBD_HOST, KBD_FIELD, KBD_SEARCH };

#define LIST_ROWS 6                     /* the LIST page's rows */

static struct {
    lv_obj_t *root;
    int top, h;
    lv_obj_t *link_val, *link_more, *heard, *ur, *rpts, *msg, *recent[HOTSPOT_RECENT];
    lv_obj_t *cell[HSM_N], *cell_t[HSM_N];      /* the status boxes: a mode each */
    lv_obj_t *net_t, *band;             /* the network's box: its title, its state's bar */
    lv_obj_t *k_link, *k_link_t, *k_ref_t, *k_mod_t;
    lv_obj_t *term, *term_why, *k_term, *k_term_t;     /* Network Terminal (nt.h) */
    lv_obj_t *kbd_panel, *kbd_ta;
    enum kbd_for kbd_for;
    int field;                          /* KBD_FIELD: hs_set.h HSF_* */
    lv_obj_t *rf_tx;                    /* what the hotspot may put on the air now */
    lv_obj_t *set_panel, *set_val[HSF_N];
    int set_live;                       /* hotspot_live_on(), as RELAY and RF TX show it */
    int set_page;                       /* SETUP's page: 0 NET (HSF_NET..), 1 RF (HSF_RF_FIRST..), 2 LINKS */
    lv_obj_t *set_net[3], *set_auto, *set_fm;    /* LINKS: each network, and RF MODE now */
    struct hotspot_nets nets;           /* as last read (not on the GUI's stack) */
    /* SETUP's LIST (dvdir_card.h, dvdir_pick.h): DVDIR.BIN, the heap only while open */
    lv_obj_t *l_panel, *l_title, *l_foot, *l_row[LIST_ROWS], *l_txt[LIST_ROWS], *l_link_t;
    int l_open;                         /* the library has the file (sbx_dvdir_open) */
    int l_refused;                      /* the file was refused: its reason stays shown */
    int l_state;                        /* dvdir_card's, as drawn */
    uint16_t *l_hit;                    /* heap: the entries shown, SBX_DVDIR_MAX_MATCH at most */
    int l_n, l_top, l_sel, l_count;
    char l_q[25];                       /* the search; "" all */
    void (*exit)(void);
    uint32_t shown;                     /* status.changes drawn; 0 none */
    uint32_t shown_s;                   /* the second drawn (durations) */
} p;

/* the keyboard: capitals, digits, '.', '-' (a reflector, a host name, an address) */
static const char *const kb_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", ".", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "-", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t kb_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

static void close_keyboard(void);
static void setup_values(void);
static void list_search(const char *q);

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (p.exit)
        p.exit();
}

static void on_link(lv_event_t *e)
{
    struct hs_status s;

    (void)e;
    hotspot_status(&s);
    if (!s.link_on && scout_run_running()) {
        menu_ui_note(tr(STR_HOTSPOT_SCOUT_IS_RUNNING));
        return;
    }
    hotspot_link(!s.link_on);
    p.shown = 0;
}

static void on_term(lv_event_t *e)
{
    (void)e;
    nt_set_on(!nt_is_on());             /* the PTT to the network or back to the radio */
    p.shown = 0;
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    const char *why;

    if (c == LV_EVENT_CANCEL) {
        close_keyboard();
        return;
    }
    if (c != LV_EVENT_READY || !p.kbd_ta)
        return;
    if (p.kbd_for == KBD_SEARCH) {      /* the LIST's search: never saved */
        list_search(lv_textarea_get_text(p.kbd_ta));
        close_keyboard();
        return;
    }
    if (p.kbd_for == KBD_FIELD) {       /* SETUP's typed fields (hs_set.h) */
        struct settings s;

        settings_get(&s);
        why = hs_set_field(&s, p.field, lv_textarea_get_text(p.kbd_ta));
        if (!why)
            settings_set(&s);
        memset(&s, 0, sizeof s);        /* no copy of the password left on the stack */
        if (p.field == HSF_PASS)
            lv_textarea_set_text(p.kbd_ta, "");
    } else {
        why = p.kbd_for == KBD_REF ? hotspot_set_ref(lv_textarea_get_text(p.kbd_ta))
                                   : hotspot_set_host(lv_textarea_get_text(p.kbd_ta));
    }
    if (why) {
        menu_ui_note(why);              /* the keyboard stays: correct it */
        return;
    }
    close_keyboard();
    setup_values();
    p.shown = 0;
}

/* SHOW / HIDE beside the password, as WLAN SET's: what is typed, never the
 * saved one, which is not put in the box */
#define SHOW_W 84

static void on_show(lv_event_t *e)
{
    bool hide;

    if (!p.kbd_ta || p.kbd_for != KBD_FIELD || p.field != HSF_PASS)
        return;
    hide = !lv_textarea_get_password_mode(p.kbd_ta);
    lv_textarea_set_password_mode(p.kbd_ta, hide);
    lv_label_set_text(lv_event_get_user_data(e), hide ? tr(STR_WLAN_SHOW) : tr(STR_WLAN_HIDE));
}

static void open_keyboard(enum kbd_for what)
{
    lv_obj_t *t, *kb;
    struct settings s;
    char v[72];                         /* the longest field: OPTIONS, 63 */
    int ph = p.h - p.top - 4;

    int free_text = what == KBD_SEARCH ||
                    (what == KBD_FIELD && (p.field == HSF_PASS || p.field == HSF_OPTS || p.field == HSF_SERVER));
    int pass = what == KBD_FIELD && p.field == HSF_PASS;
    char prompt[64];

    close_keyboard();
    settings_get(&s);
    memset(v, 0, sizeof v);
    if (what == KBD_REF)
        memcpy(v, s.hs_ref, sizeof s.hs_ref - 1);
    else if (what == KBD_HOST)
        memcpy(v, s.hs_host, sizeof s.hs_host - 1);
    else if (what == KBD_SEARCH)
        memcpy(v, p.l_q, sizeof p.l_q);
    else if (p.field != HSF_PASS) {     /* the password is never put back on the screen */
        hs_set_text(&s, p.field, v, sizeof v);
        if (v[0] == '(')                /* "(none)", "(its own)": empty */
            v[0] = 0;
    }
    memset(&s, 0, sizeof s);
    p.kbd_for = what;
    p.kbd_panel = ui_box(p.root, 0, p.top, LV_HOR_RES, ph);
    ui_panel_style(p.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(p.kbd_panel, LV_OBJ_FLAG_CLICKABLE);        /* touches stop here */
    if (what == KBD_FIELD)
        lv_snprintf(prompt, sizeof prompt, tr(STR_HOTSPOT_SETUP_TYPE), hs_set_name(p.field));
    t = ui_text(p.kbd_panel, &ui_font_semi_14, UI_DIM,
                what == KBD_FIELD && p.field == HSF_TG && !p.set_panel ? tr(STR_HOTSPOT_DMR_NO_REFLECTOR)   /* the page's key */
                : what == KBD_FIELD ? prompt
                : what == KBD_SEARCH ? tr(STR_HOTSPOT_LIST_SEARCH_PROMPT)
                : what == KBD_REF ? tr(STR_HOTSPOT_REFLECTOR_XRF_AND_THREE)
                                  : tr(STR_HOTSPOT_HOST_A_NAME_OR));
    lv_obj_set_pos(t, 10, 4);
    p.kbd_ta = lv_textarea_create(p.kbd_panel);
    lv_textarea_set_one_line(p.kbd_ta, true);
    if (!free_text)
        lv_textarea_set_accepted_chars(p.kbd_ta, what == KBD_FIELD && p.field == HSF_TG ? "0123456789P" :     /* 9990P: a private call */
                                       what == KBD_FIELD ? "0123456789." :
                                       "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
    lv_textarea_set_max_length(p.kbd_ta, what == KBD_REF ? 6 : what == KBD_SEARCH ? (int)sizeof p.l_q - 1 : what == KBD_FIELD && p.field == HSF_PASS ? 23 :
                                         what == KBD_FIELD && p.field == HSF_OPTS ? 63 : 39);
    if (pass) {
        lv_textarea_set_password_bullet(p.kbd_ta, "*");
        lv_textarea_set_password_show_time(p.kbd_ta, 0);        /* never the last key, only SHOW */
        lv_textarea_set_password_mode(p.kbd_ta, true);          /* stars as it is typed */
    }
    lv_textarea_set_text(p.kbd_ta, v);
    lv_obj_set_style_text_font(p.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(p.kbd_ta, LV_HOR_RES - 20 - (pass ? SHOW_W + 6 : 0), 36);
    lv_obj_set_pos(p.kbd_ta, 10, 24);
    if (pass) {
        lv_obj_t *k = ui_box(p.kbd_panel, LV_HOR_RES - 10 - SHOW_W, 24, SHOW_W, 36), *l;

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        l = ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_WLAN_SHOW));
        lv_obj_center(l);
        lv_obj_add_event_cb(k, on_show, LV_EVENT_CLICKED, l);
    }
    kb = lv_keyboard_create(p.kbd_panel);
    ui_keyboard_look(kb);
    if (free_text) {
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);   /* LVGL's: letters both cases, signs */
    } else {
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, kb_map, kb_ctrl);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    }
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, p.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void close_keyboard(void)
{
    if (p.kbd_panel)
        lv_obj_delete_async(p.kbd_panel);
    p.kbd_panel = p.kbd_ta = 0;
    p.kbd_for = KBD_NONE;
}

static void setup_next(int f);
static void on_list(lv_event_t *e);

static int net_now(void)
{
    struct settings s;
    int n;

    settings_get(&s);
    n = hs_set_net(&s);
    memset(&s, 0, sizeof s);
    return n;
}

/* REFL, MOD, HOST: the network's own (hs_set.h hs_key_does, issue #105) */
static void on_net_key(lv_event_t *e)
{
    int key = (int)(intptr_t)lv_event_get_user_data(e), net = net_now(), field;
    char t[64];

    switch (hs_key_does(net, key, &field)) {
    case HSD_REF:       open_keyboard(KBD_REF); break;
    case HSD_REF_HOST:  open_keyboard(KBD_HOST); break;
    case HSD_REF_MOD:   hotspot_next_module(); break;
    case HSD_LIST:      on_list(0); break;
    case HSD_NEXT:      setup_next(field); break;
    case HSD_TYPE:
        p.field = field;
        open_keyboard(KBD_FIELD);
        break;
    default:
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_NO_MODULE), hs_set_net_name(net));
        menu_ui_note(t);
        break;
    }
    p.shown = 0;
}

/* the keys' labels: what the network has, as saved */
static void net_keys(void)
{
    struct settings s;
    char c[16];
    int net, field, mod;

    settings_get(&s);
    net = hs_set_net(&s);
    s.hs_ref[sizeof s.hs_ref - 1] = 0;
    if (net == HSN_DEXTRA && s.hs_ref[0])
        lv_snprintf(c, sizeof c, "%s", s.hs_ref);
    else if (net == HSN_DMR && settings_hsx_tg_id(&s))
        lv_snprintf(c, sizeof c, settings_hsx_tg_private(&s) ? "ID %lu" : "TG %lu", (unsigned long)settings_hsx_tg_id(&s));
    else
        lv_snprintf(c, sizeof c, "%s", net == HSN_DMR ? "TG" : tr(STR_HOTSPOT_REFL));
    lv_label_set_text(p.k_ref_t, c);
    mod = net == HSN_DEXTRA ? s.hs_mod : s.hsx_mod;
    memset(&s, 0, sizeof s);            /* the password in it */
    if (hs_key_does(net, HSK_MOD, &field) == HSD_NOTHING)
        mod = '-';
    else if (mod < 'A' || mod > 'Z')
        mod = 'A';
    lv_snprintf(c, sizeof c, tr(STR_HOTSPOT_MOD), mod);
    lv_label_set_text(p.k_mod_t, c);
    lv_obj_set_style_text_color(p.k_mod_t, ui_c(mod == '-' ? UI_DIM : UI_FG), 0);
}

/* ---------------------------------------------------------------- SETUP
 * The hotspot's network (hs_set.h): one row a field, its value; a tap
 * cycles it (NET, SLOT, CC, MODULE, POSITION) or opens the keyboard. The password is
 * shown as stars only. Changes take effect at the next LINK. */
static const char *net_word(int link)
{
    return link == HS_LINKED ? tr(STR_HOTSPOT_LINKED) : link == HS_LINKING ? tr(STR_HOTSPOT_LINKING) :
           link == HS_RESOLVING ? tr(STR_HOTSPOT_FINDING_THE_REFLECTOR) : tr(STR_HOTSPOT_NOT_LINKED);
}

/* why a network is not linked, in the page's language where it has it */
static const char *why_text(const char *w)
{
    return w == hs_pass_no_net ? tr(STR_HOTSPOT_NO_PASS_NET) : w == hs_pass_no_server ? tr(STR_HOTSPOT_NO_PASS_SERVER) :
           w == hs_pass_short ? tr(STR_HOTSPOT_PASS_SHORT) : w == hbl_why_id ? tr(STR_HSS_WHY_ID) :
           w == hbl_why_pass ? tr(STR_HSS_WHY_PASS) : w == hbl_why_config ? tr(STR_HSS_WHY_CONFIG) :
           w == hbl_why_silent ? tr(STR_HSS_WHY_SILENT) : w;
}

/* what RF MODE AUTO does now, "" in FIXED */
static void auto_line(char *t, int size)
{
    const struct hotspot_nets *n = &p.nets;

    if (!n->rf_auto || n->tune == HST_OFF)
        lv_snprintf(t, size, "%s", "");
    else if (n->tune == HST_RUN && n->mode >= 0)
        lv_snprintf(t, size, n->held ? tr(STR_HOTSPOT_AUTO_HOLDS) : tr(STR_HOTSPOT_AUTO_IN), hs_mode_name(n->mode));
    else
        lv_snprintf(t, size, "RF MODE AUTO: %s", hs_tune_text(n->tune));
}

/* the handheld's last call: its mode, the network it went to (converted or
 * not), or why to none; "" none yet */
static void route_line(char *t, int size)
{
    const struct hotspot_nets *n = &p.nets;
    const char *to = n->to_link >= 0 && n->to_link < 3 ? hs_net_name(n->l[n->to_link].net) : "";
    char no[48];

    if (n->heard_mode < 0)
        lv_snprintf(t, size, "%s", "");
    else if (n->why || n->to_link < 0) {
        if (n->claimed >= 0 && (!n->why || n->why == HSW_NO_NET))
            lv_snprintf(no, sizeof no, tr(STR_HOTSPOT_TG_NET_DOWN), n->claimed + 1);
        else if (n->why == HSW_PRIV)
            lv_snprintf(no, sizeof no, "%s", tr(STR_HOTSPOT_ENCRYPTED));
        else
            lv_snprintf(no, sizeof no, "%s", hs_why_text(n->why ? n->why : HSW_NO_NET));
        lv_snprintf(t, size, tr(STR_HOTSPOT_HEARD_NOT_SENT), hs_mode_name(n->heard_mode), no);
    }
    else
        lv_snprintf(t, size, n->how == HSR_TRANSCODE ? tr(STR_HOTSPOT_HEARD_CONVERTED) : tr(STR_HOTSPOT_HEARD_TO),
                    hs_mode_name(n->heard_mode), to);
}

/* SETUP's LINKS page: a line a network, RF MODE's state */
static void setup_nets(void)
{
    char t[96], more[40];

    if (!p.set_panel || p.set_page != 2)
        return;
    for (int i = 0; i < 3; i++) {
        const struct hotspot_net *l = &p.nets.l[i];

        if (i >= p.nets.count && i) {
            lv_snprintf(t, sizeof t, "NET%d  -", i + 1);
        } else if (l->bad) {
            lv_snprintf(t, sizeof t, "NET%d  %s", i + 1, hs_xnet_why(l->bad));
        } else {
            int no = (l->link == HS_WAITING || l->link == HS_NO_REF) && l->why && l->why[0];

            more[0] = 0;
            if (l->tg && !no)           /* (the reason needs the room) */
                lv_snprintf(more, sizeof more, "  TG %lu", (unsigned long)l->tg);
            if (l->prefix && !no)
                lv_snprintf(more + strlen(more), sizeof more - strlen(more), "  %lu...", (unsigned long)l->prefix);
            lv_snprintf(t, sizeof t, "NET%d  %s %s%s%s%s  %s", i + 1, hs_net_name(l->net), l->ref, more,
                        p.nets.count > 1 && l->is_default && !no ? "  " : "",
                        p.nets.count > 1 && l->is_default && !no ? tr(STR_HOTSPOT_DEFAULT) : "",
                        no ? why_text(l->why) : net_word(l->link));
        }
        lv_label_set_text(p.set_net[i], t);
        lv_obj_set_style_text_color(p.set_net[i], ui_c(i && i >= p.nets.count ? UI_DIM : l->bad || (l->link == HS_NO_REF && l->why && l->why[0]) ? UI_AMBER :
                                                       l->link == HS_LINKED ? UI_GREEN : UI_FG), 0);
    }
    lv_snprintf(t, sizeof t, "FM IN: %s", p.nets.fm_state == HFS_TALK ? "a handheld talks" :
                p.nets.fm_state == HFS_LONG ? "stopped: talked too long" : hs_fm_why_text(p.nets.fm_why));
    lv_label_set_text(p.set_fm, t);
    lv_obj_set_style_text_color(p.set_fm, ui_c(p.nets.fm_state == HFS_LONG ? UI_AMBER : p.nets.fm_why == HFM_OFF ? UI_DIM :
                                               p.nets.fm_why == HFM_OK || p.nets.fm_why == HFM_KEYED ? UI_GREEN : UI_AMBER), 0);
    auto_line(t, sizeof t);
    lv_label_set_text(p.set_auto, t[0] ? t : p.nets.rf_auto ? tr(STR_HOTSPOT_AUTO_HINT) : tr(STR_HOTSPOT_FIXED_HINT));
}

static void setup_values(void)
{
    struct settings s;
    char v[72];

    if (!p.set_panel)
        return;
    p.set_live = hotspot_live_on();
    settings_get(&s);
    for (int f = 0; f < HSF_N; f++) {
        if (!p.set_val[f])
            continue;                   /* on the other page */
        hs_set_text(&s, f, v, sizeof v);
        if (p.set_live & (f == HSF_RELAY ? HS_LIVE_RELAY : f == HSF_RFTX ? HS_LIVE_RF_TX : 0))
            lv_strlcpy(v, "ON", sizeof v);      /* LIVE's START, until LINK goes off */
        lv_label_set_text(p.set_val[f], v);
    }
    memset(&s, 0, sizeof s);
    setup_nets();
}

static void close_setup(void)
{
    if (p.set_panel)
        lv_obj_delete_async(p.set_panel);
    p.set_panel = 0;
    memset(p.set_val, 0, sizeof p.set_val);
    memset(p.set_net, 0, sizeof p.set_net);
    p.set_auto = p.set_fm = 0;
}

/* a field that cycles, to its next value. RELAY and RF TX: what the row
 * shows is what the touch acts on. Shown ON, it is turned OFF, LIVE's START
 * and the saved byte both, whatever that byte is; it never goes the other way */
static void setup_next(int f)
{
    struct settings s;
    int shown_on = (f == HSF_RELAY || f == HSF_RFTX) && p.set_val[f] && !strcmp(lv_label_get_text(p.set_val[f]), "ON");

    settings_get(&s);
    if (shown_on) {
        hotspot_live_stop(f == HSF_RELAY ? HS_LIVE_RELAY : HS_LIVE_RF_TX);
        *(f == HSF_RELAY ? &s.hsx_relay : &s.hsx_rf_tx) = 0;
    } else {
        hs_set_next(&s, f);
    }
    settings_set(&s);
    settings_get(&s);                   /* what was taken: none while a loaded copy waits for the restart */
    if (f == HSF_POWER)
        tx_guard_set_hotspot_power(tx_guard_hotspot_power_of(s.hsx_tx_pct));
    memset(&s, 0, sizeof s);
    setup_values();
    p.shown = 0;
}

static void on_setup_row(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);

    if (hs_set_cycles(f)) {
        setup_next(f);
        return;
    }
    p.field = f;
    open_keyboard(KBD_FIELD);
}

static void on_setup_close(lv_event_t *e)
{
    (void)e;
    close_setup();
    p.shown = 0;
}

/* ----------------------------------------------------------------- LIST
 * SETUP's directory (dvdir_card.h, dvdir_pick.h): DVDIR.BIN's entries for
 * the NET SETUP shows, greyed where they cannot be picked; a search by
 * name or number (the keyboard; on YSF five digits typed pick that
 * room); the MAIN dial or a touch moves; a pick fills SERVER and PORT
 * (DMR, YSF, M17, P25, NXDN; M17's module and NXDN's talk group too),
 * REFL and HOST (DExtra), or a DMR
 * talk group's TG on the master SETUP has, as typing them does; LINK
 * ON / OFF here as on the main page, and the room linked in the title.
 * Kinds a NET lists without a link (FCS on YSF ...) are greyed with why.
 * Never a password. The file is in the heap only while the page is
 * open. */

/* a greyed row's why (dvdir_pick.h DVG_*), 0 for none */
static const char *grey_text(int g)
{
    switch (g) {
    case DVG_XLX_DMR:     return tr(STR_HOTSPOT_LIST_XLX_DMR);
    case DVG_FCS:         return tr(STR_HOTSPOT_LIST_FCS_NOT_BUILT);
    case DVG_REF_REG:     return tr(STR_HOTSPOT_LIST_REF_REG);
    case DVG_DCS_NOPROTO: return tr(STR_HOTSPOT_LIST_DCS_NOPROTO);
    case DVG_NOT_BUILT:   return tr(STR_HOTSPOT_LIST_NOT_BUILT);
    default:              return 0;
    }
}

/* the library's hold and the heap given back (the page's objects stay) */
static void list_free(void)
{
    if (p.l_open)
        sbx_dvdir_close();              /* before the buffer goes back */
    p.l_open = 0;
    dvdir_card_want(0);
    if (p.l_hit)
        vPortFree(p.l_hit);
    p.l_hit = 0;
}

static void list_close(void)
{
    list_free();
    if (p.l_panel)
        lv_obj_delete_async(p.l_panel);
    p.l_panel = p.l_title = p.l_foot = p.l_link_t = 0;
    memset(p.l_row, 0, sizeof p.l_row);
    memset(p.l_txt, 0, sizeof p.l_txt);
    p.l_n = p.l_top = p.l_sel = p.l_count = 0;
    p.l_refused = 0;
}

/* the entries for the NET and the search into l_hit */
static void list_filter(void)
{
    uint32_t mask = dvdir_pick_mask(net_now());
    struct sbx_dv_entry e;

    p.l_n = p.l_top = p.l_sel = 0;
    if (!p.l_open || !p.l_hit)
        return;
    if (dvdir_pick_is_number(p.l_q)) {  /* a number: the library's search is by name */
        for (int i = 0; i < p.l_count && p.l_n < SBX_DVDIR_MAX_MATCH; i++)
            if (!sbx_dvdir_get(i, &e) && (mask & SBX_DV_BIT(e.kind)) && dvdir_pick_number_hit(e.number, p.l_q))
                p.l_hit[p.l_n++] = (uint16_t)i;
        return;
    }
    int m = sbx_dvdir_filter(mask, p.l_q, (int)strlen(p.l_q), 0, 0, 0);

    for (int j = 0; j < m && p.l_n < SBX_DVDIR_MAX_MATCH; j++) {
        int i = sbx_dvdir_filtered_index(j);

        if (i >= 0 && i < 65536)
            p.l_hit[p.l_n++] = (uint16_t)i;
    }
}

static void list_draw(void)
{
    struct sbx_dv_entry e;
    char t[112], age[16];
    const uint8_t *data;
    uint32_t n;
    int net = net_now(), why;

    if (!p.l_panel || p.l_refused)
        return;
    p.l_state = dvdir_card_state(&data, &n, &why);
    if (!p.l_open) {
        const char *w = 0;

        if (p.l_state == DVC_LOADING || p.l_state == DVC_IDLE)
            w = tr(STR_HOTSPOT_LIST_LOADING);
        else if (p.l_state == DVC_FAILED)
            w = why == DVW_BIG ? tr(STR_HOTSPOT_LIST_TOO_BIG) : why == DVW_HEAP ? tr(STR_HOTSPOT_LIST_NO_ROOM) :
                why == DVW_NOFILE ? tr(STR_HOTSPOT_LIST_NO_FILE) : tr(STR_HOTSPOT_LIST_CARD);
        lv_label_set_text(p.l_foot, w ? w : "");
        lv_label_set_text(p.l_title, "");
        for (int r = 0; r < LIST_ROWS; r++)
            lv_obj_add_flag(p.l_row[r], LV_OBJ_FLAG_HIDDEN);
        return;
    }
    dvdir_pick_age(sbx_dvdir_built_unix(), utc_clock_unix(), age, sizeof age);
    if (age[0] != '?') {
        char a[16];

        lv_snprintf(a, sizeof a, tr(STR_HOTSPOT_LIST_AGO), age);
        memcpy(age, a, sizeof age);
    } else if (sbx_dvdir_built_unix()) {        /* no time: the date it was built */
        struct timeset_tm tm;

        timeset_civil(sbx_dvdir_built_unix(), &tm);
        lv_snprintf(age, sizeof age, "%04d-%02d-%02d UTC", tm.year, tm.month, tm.day);
    }
    lv_snprintf(t, sizeof t, dvdir_pick_dvref(data, n) ? tr(STR_HOTSPOT_LIST_FOOT_DVREF) : tr(STR_HOTSPOT_LIST_FOOT),
                p.l_count, age);
    lv_label_set_text(p.l_foot, t);
    if (!p.l_n)
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_EMPTY), hs_set_net_name(net));
    else if (p.l_q[0])
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_TITLE_FOR), hs_set_net_name(net), p.l_q, p.l_n);
    else
        lv_snprintf(t, sizeof t, p.l_n >= SBX_DVDIR_MAX_MATCH ? tr(STR_HOTSPOT_LIST_TITLE_MANY) :
                    tr(STR_HOTSPOT_LIST_TITLE), hs_set_net_name(net), p.l_n);
    {
        struct hs_status hs;            /* LINK as it is; the room linked */

        hotspot_status(&hs);
        if (hs.link == HS_LINKED && (hs.ref[0] || hs.host[0])) {
            int k = (int)strlen(t);

            lv_snprintf(t + k, sizeof t - (unsigned)k, tr(STR_HOTSPOT_LIST_LINKED_TO), hs.ref[0] ? hs.ref : hs.host);
        }
        if (p.l_link_t)
            lv_label_set_text(p.l_link_t, hs.link_on ? tr(STR_HOTSPOT_LINK_ON) : tr(STR_HOTSPOT_LINK_OFF));
    }
    lv_label_set_text(p.l_title, t);
    for (int r = 0; r < LIST_ROWS; r++) {
        int j = p.l_top + r, ok;
        const char *g;

        if (j >= p.l_n || sbx_dvdir_get(p.l_hit[j], &e)) {
            lv_obj_add_flag(p.l_row[r], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(p.l_row[r], LV_OBJ_FLAG_HIDDEN);
        ok = dvdir_pick_ok(net, e.kind, e.supported);
        if (e.number && (e.kind == SBX_DV_YSF || e.kind == SBX_DV_TG || e.kind == SBX_DV_P25 || e.kind == SBX_DV_NXDN))
            lv_snprintf(t, sizeof t, "%lu %s  %s  %s", (unsigned long)e.number, e.name, e.host, e.loc);
        else
            lv_snprintf(t, sizeof t, "%s  %s  %s", e.name, e.host, e.loc);
        if (!ok && (g = grey_text(dvdir_pick_grey(net, e.kind, e.supported))) != 0) {
            int k = (int)strlen(t);

            lv_snprintf(t + k, sizeof t - (unsigned)k, "  (%s)", g);
        }
        lv_label_set_text(p.l_txt[r], t);
        lv_obj_set_style_text_color(p.l_txt[r], ui_c(ok ? UI_FG : UI_DIM), 0);
        ui_tile_style(p.l_row[r], !ok ? UI_TILE_OFF : j == p.l_sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
}

/* the library opens the bytes once dvdir_card has them */
static void list_tick(void)
{
    const uint8_t *data;
    uint32_t n;
    int why;

    if (!p.l_panel || p.l_open || p.l_refused)
        return;
    if (dvdir_card_state(&data, &n, &why) == DVC_READY) {
        const char *bad = dvdir_pick_check(data, n);
        char t[96];

        if (!bad && sbx_dvdir_open((const char *)data, (int)n) < 0)
            bad = tr(STR_HOTSPOT_LIST_DAMAGED);
        if (bad) {
            sbx_dvdir_close();
            lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_REFUSED), bad);
            lv_label_set_text(p.l_foot, t);
            lv_label_set_text(p.l_title, "");
            dvdir_card_want(0);         /* the memory back now */
            p.l_refused = 1;
            for (int r = 0; r < LIST_ROWS; r++)
                lv_obj_add_flag(p.l_row[r], LV_OBJ_FLAG_HIDDEN);
            return;
        }
        p.l_open = 1;
        p.l_count = sbx_dvdir_count();
        list_filter();
        list_draw();
    } else if (dvdir_card_state(0, 0, 0) != p.l_state) {
        list_draw();
    }
}

static void list_pick(int j);

static void list_search(const char *q)
{
    uint32_t room;
    int one = -1;

    dvdir_pick_query(p.l_q, (int)sizeof p.l_q, q);  /* cut at a whole character */
    list_filter();
    if (net_now() == HSN_YSF && dvdir_pick_room(p.l_q, &room)) {
        struct sbx_dv_entry e;          /* a YSF room's number typed whole: that room */

        for (int j = 0; j < p.l_n; j++)
            if (!sbx_dvdir_get(p.l_hit[j], &e) && e.kind == SBX_DV_YSF && e.number == room)
                one = one < 0 ? j : -2;
    }
    if (one >= 0) {
        p.l_sel = p.l_top = one;
        list_pick(one);
        return;
    }
    list_draw();
}

/* the MAIN dial, ▲ ▼: the one picked, the rows following it */
static void list_move(int d)
{
    if (!p.l_n)
        return;
    p.l_sel += d;
    if (p.l_sel < 0)
        p.l_sel = 0;
    if (p.l_sel >= p.l_n)
        p.l_sel = p.l_n - 1;
    if (p.l_sel < p.l_top)
        p.l_top = p.l_sel;
    if (p.l_sel >= p.l_top + LIST_ROWS)
        p.l_top = p.l_sel - LIST_ROWS + 1;
    list_draw();
}

static void list_pick(int j)
{
    struct sbx_dv_entry e;
    struct dvdir_fill f;
    struct settings s;
    const char *why;
    char t[64];
    int net = net_now();

    if (j < 0 || j >= p.l_n || sbx_dvdir_get(p.l_hit[j], &e))
        return;
    if ((why = grey_text(dvdir_pick_grey(net, e.kind, e.supported))) != 0) {
        menu_ui_note(why);              /* listed; no link for it yet */
        return;
    }
    if ((why = dvdir_pick_fill(net, &e, &f)) == 0) {
        if (f.dextra) {                 /* as REFL then HOST typed */
            why = hotspot_set_ref(f.refl);
            if (!why)
                why = hotspot_set_host(f.host);
        } else {                        /* as SERVER then PORT typed */
            settings_get(&s);
            why = dvdir_pick_apply(&s, &f);
            if (!why)
                settings_set(&s);
            memset(&s, 0, sizeof s);    /* no copy of the password left on the stack */
        }
    }
    if (why) {
        menu_ui_note(why);
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_LIST_PICKED), e.name);
    menu_ui_note(t);
    setup_values();                     /* SETUP underneath shows it; LINK ON here links it */
    p.shown = 0;
    list_draw();
}

static void on_list_row(lv_event_t *e)
{
    int j = p.l_top + (int)(intptr_t)lv_event_get_user_data(e);

    p.l_sel = j;
    list_pick(j);
}

static void on_list_key(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case 0: list_close(); break;                        /* back to SETUP, or the page (REFL) */
    case 1: list_move(-LIST_ROWS); break;
    case 2: list_move(LIST_ROWS); break;
    case 3: open_keyboard(KBD_SEARCH); break;
    case 4: list_pick(p.l_sel); break;
    case 5: on_link(0); list_draw(); break;             /* LINK ON / OFF, as the main page's */
    }
}

static lv_obj_t *list_key(int slot, int id, const char *label)
{
    int ph = p.h - p.top - 4;
    /* RETURN as every page's; five narrower keys to its left fit the width */
    lv_obj_t *b = ui_box(p.l_panel, slot ? KEY_X - slot * 74 : KEY_X, ph - UI_POPUP_RETURN_H - 4,
                         slot ? 68 : UI_POPUP_RETURN_W, UI_POPUP_RETURN_H), *t;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_list_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    if (label) {
        t = ui_text(b, &ui_font_semi_12, UI_FG, label);
        lv_obj_center(t);
        if (id == 5)
            p.l_link_t = t;
    }
    return b;
}

static void on_list(lv_event_t *e)
{
    int ph = p.h - p.top - 4, row_h = 22;

    (void)e;
    list_close();
    if (!heap_room(SBX_DVDIR_MAX_MATCH * sizeof *p.l_hit) ||
        !(p.l_hit = pvPortMalloc(SBX_DVDIR_MAX_MATCH * sizeof *p.l_hit))) {
        menu_ui_note(HEAP_NO_ROOM);
        return;
    }
    memset(p.l_q, 0, sizeof p.l_q);
    p.l_panel = ui_box(p.root, 0, p.top, LV_HOR_RES, ph);
    ui_panel_style(p.l_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(p.l_panel, LV_OBJ_FLAG_CLICKABLE);         /* touches stop here */
    p.l_title = ui_text(p.l_panel, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(p.l_title, 10, 4);
    for (int r = 0; r < LIST_ROWS; r++) {
        lv_obj_t *b = ui_box(p.l_panel, 10, 22 + r * (row_h + 3), LV_HOR_RES - 20, row_h);

        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_list_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        p.l_txt[r] = ui_text(b, &ui_font_semi_12, UI_FG, "");
        lv_label_set_long_mode(p.l_txt[r], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(p.l_txt[r], LV_HOR_RES - 30);
        lv_obj_align(p.l_txt[r], LV_ALIGN_LEFT_MID, 4, 0);
        lv_obj_add_flag(p.l_txt[r], LV_OBJ_FLAG_EVENT_BUBBLE);
        p.l_row[r] = b;
    }
    p.l_foot = ui_text(p.l_panel, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(p.l_foot, 10, ph - UI_POPUP_RETURN_H - 4 - 18);
    ui_return_icon(list_key(0, 0, 0));
    list_key(1, 4, tr(STR_HOTSPOT_LIST_PICK));
    list_key(2, 3, tr(STR_HOTSPOT_LIST_SEARCH));
    list_key(3, 2, tr(STR_HOTSPOT_LIST_DOWN));
    list_key(4, 1, tr(STR_HOTSPOT_LIST_UP));
    list_key(5, 5, tr(STR_HOTSPOT_LINK_OFF));
    p.l_state = -1;
    dvdir_card_want(1);                 /* the remote task reads it (dvdir_card.h) */
    list_draw();
}

void hotspot_ui_dial(int steps)
{
    hs_live_ui_dial(steps);
    if (p.l_panel && !p.kbd_panel)
        list_move(steps);
}

static void build_setup(void);

static void on_setup(lv_event_t *e)
{
    (void)e;
    p.set_page = 0;
    build_setup();
}

/* SETUP's RF / LINKS / NET key: the next page */
static void on_setup_page(lv_event_t *e)
{
    (void)e;
    p.set_page = (p.set_page + 1) % 3;
    build_setup();
}

/* LINKS' IDs key: the call signs by DMR ID on the card (hs_ids_ui.h) */
static void on_ids(lv_event_t *e)
{
    (void)e;
    hs_ids_ui_open(p.root, p.top, p.h);
}

static void build_setup(void)
{
    int ph = p.h - p.top - 4, row_h = 22, col = (LV_HOR_RES - 30) / 2;
    static const uint8_t from[] = { 0, HSF_RF_FIRST, HSF_LINKS_FIRST, HSF_N };
    int first = from[p.set_page], last = from[p.set_page + 1], links = p.set_page == 2;
    lv_obj_t *t, *b;

    close_setup();
    p.set_panel = ui_box(p.root, 0, p.top, LV_HOR_RES, ph);
    ui_panel_style(p.set_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(p.set_panel, LV_OBJ_FLAG_CLICKABLE);        /* touches stop here */
    t = ui_text(p.set_panel, &ui_font_semi_12, UI_DIM,
                links ? tr(STR_HOTSPOT_LINKS_TITLE) :
                p.set_page ? "Hotspot RF: one simplex FREQ (NET page), TX = RX" : tr(STR_HOTSPOT_SETUP_TITLE));
    lv_obj_set_pos(t, 10, 4);
    for (int f = first; f < last; f++) {
        int i = f - first, x = 10 + (i / 6) * (col + 10), y = 24 + (i % 6) * (row_h + 4);  /* 6 a column, 12 a page */

        if (links) {                    /* four keys, side by side, and what they do below */
            col = (LV_HOR_RES - 50) / 4;
            x = 10 + i * (col + 10);
            y = 24;
            row_h = 30;
        }
        b = ui_box(p.set_panel, x, y, col, row_h);
        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_setup_row, LV_EVENT_CLICKED, (void *)(intptr_t)f);
        t = ui_text(b, &ui_font_semi_12, UI_DIM, hs_set_name(f));
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 4, 0);
        p.set_val[f] = ui_text(b, &ui_font_semi_12, UI_FG, "");
        lv_obj_align(p.set_val[f], LV_ALIGN_RIGHT_MID, -4, 0);
    }
    if (links) {
        for (int i = 0; i <= 4; i++) {
            t = ui_text(p.set_panel, &ui_font_semi_12, UI_DIM, "");
            lv_label_set_long_mode(t, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(t, LV_HOR_RES - 20);
            lv_obj_set_pos(t, 10, i < 3 ? 86 + i * 20 : i == 3 ? 62 : 146);
            if (i < 3)
                p.set_net[i] = t;
            else if (i == 4)
                p.set_fm = t;
            else
                p.set_auto = t;
        }
    }
    b = ui_box(p.set_panel, KEY_X, ph - UI_POPUP_RETURN_H - 4, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_setup_close, LV_EVENT_CLICKED, 0);
    ui_return_icon(b);
    b = ui_box(p.set_panel, KEY_X - UI_POPUP_RETURN_W - 8, ph - UI_POPUP_RETURN_H - 4, UI_POPUP_RETURN_W,
               UI_POPUP_RETURN_H);
    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_setup_page, LV_EVENT_CLICKED, 0);
    t = ui_text(b, &ui_font_semi_14, UI_FG, links ? "NET" : p.set_page ? tr(STR_HOTSPOT_LINKS) : "RF");
    lv_obj_center(t);
    if (!p.set_page || links) {         /* the directory (DVDIR.BIN); the call signs (IDS.BIN) */
        b = ui_box(p.set_panel, KEY_X - 2 * (UI_POPUP_RETURN_W + 8), ph - UI_POPUP_RETURN_H - 4,
                   UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, links ? on_ids : on_list, LV_EVENT_CLICKED, 0);
        t = ui_text(b, &ui_font_semi_14, UI_FG, links ? tr(STR_STN_IDS) : tr(STR_HOTSPOT_LIST));
        lv_obj_center(t);
    }
    setup_values();
}

/* a key in the right column, row @row; its label returned */
static lv_obj_t *key(int row, lv_event_cb_t cb, intptr_t id, lv_obj_t **k)
{
    lv_obj_t *b = ui_box(p.root, KEY_X, KEY_Y0 + row * KEY_STEP, KEY_W, KEY_H), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)id);
    l = ui_text(b, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(l);
    if (k)
        *k = b;
    return l;
}

static lv_obj_t *text(int x, int y, const lv_font_t *f, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(p.root, f, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

/* who is on (0) or a last heard (1 ..) touched: its station, as the
 * update below puts them there */
static int pick_heard(intptr_t i, struct stn_open *o)
{
    const struct hs_heard_list *hl = hs_net_heard_ui();
    struct hs_status s;
    const struct hs_call *c;

    o->h.have = 1;
    if (i < hl->n) {
        const struct hs_heard *h = &hl->h[i];

        lv_snprintf(o->q.call, sizeof o->q.call, "%s", h->call);
        o->q.id = h->id;
        o->q.id_kind = !h->id ? STN_ID_NONE : h->mode == HSM_DMR ? STN_ID_DMR : h->mode == HSM_NXDN ? STN_ID_NXDN
                       : h->mode == HSM_P25 ? STN_ID_P25 : STN_ID_NONE;
        if (h->pos_src == HSP_SENT) {
            o->q.has_pos = 1;
            o->q.lat_e6 = h->lat_e6;
            o->q.lon_e6 = h->lon_e6;
        }
        o->h.ago_s = h->active ? 0 : now_ms() / 1000 - h->last_s;
        hs_pos_note(h, o->h.text, sizeof o->h.text);
        return 1;
    }
    hotspot_status(&s);
    if (i ? i > s.recent_n : !s.have_last)
        return 0;
    c = i ? &s.recent[i - 1] : &s.last;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", c->my);
    lv_snprintf(o->h.mode, sizeof o->h.mode, "D-STAR");
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", c->ur);
    o->h.ago_s = c->active ? 0 : (now_ms() - c->start_ms - c->dur_ms) / 1000;
    return o->q.call[0] != 0;
}

/* ------------------------------------------------------ the status boxes
 * Two panels under the title: the six modes, the network's lit by how its
 * link is, and the network itself, its state a coloured bar with its words
 * in it. (Boxes that say green at a glance are common to hotspot
 * dashboards; drawn here from our own parts.) */
#define BOX_H    67
#define MODES_W  150
#define CELL_H   20
#define NET_X    (LBL_X + MODES_W + 6)
#define NET_W    (KEY_X - 8 - NET_X)

enum { LOOK_NONE, LOOK_CHOSEN, LOOK_TRYING, LOOK_BAD, LOOK_OK };

static void paint(lv_obj_t *box, lv_obj_t *txt, int look)
{
    uint32_t fill = look == LOOK_OK ? UI_GREEN : look == LOOK_BAD ? UI_RED : look == LOOK_TRYING ? UI_AMBER : UI_UNSEL;

    lv_obj_set_style_bg_color(box, ui_c(fill), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(box, ui_c(look == LOOK_CHOSEN ? UI_DIM : fill), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_text_color(txt, ui_c(look >= LOOK_TRYING ? UI_BG0 : look == LOOK_CHOSEN ? UI_FG : UI_DIM), 0);
}

static int link_look(int link)
{
    switch (link) {
    case HS_OFF:        return LOOK_CHOSEN;
    case HS_LINKED:     return LOOK_OK;
    case HS_RESOLVING: case HS_LINKING:
                        return LOOK_TRYING;
    default:            return LOOK_BAD;
    }
}

static void on_saved(lv_event_t *e)
{
    (void)e;
    hs_save_ui_open(p.root, p.top, p.h);
}

static void on_live(lv_event_t *e)
{
    (void)e;
    hs_live_ui_open(p.root, p.top, p.h);
}

static void build_boxes(int y)
{
    lv_obj_t *b = ui_box(p.root, LBL_X, y, MODES_W, BOX_H), *n = ui_box(p.root, NET_X, y, NET_W, BOX_H);

    ui_panel_style(b, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    ui_panel_style(n, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    for (int m = 0; m < HSM_N; m++) {
        p.cell[m] = ui_box(p.root, LBL_X + 2 + m % 2 * (MODES_W / 2 - 1), y + 2 + m / 2 * (CELL_H + 1), MODES_W / 2 - 3, CELL_H - 1);
        p.cell_t[m] = ui_text(p.cell[m], &ui_font_semi_12, UI_DIM, hs_mode_name(m));
        lv_obj_center(p.cell_t[m]);
    }
    p.net_t = text(NET_X + 6, y + 2, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align_to(ui_text(p.root, &ui_font_semi_12, UI_CYAN, tr(STR_HSS_SAVED)), n, LV_ALIGN_TOP_RIGHT, -6, 2);
    lv_obj_add_flag(n, LV_OBJ_FLAG_CLICKABLE);          /* the network's box: the saved setups */
    lv_obj_add_event_cb(n, on_saved, LV_EVENT_CLICKED, 0);
    p.band = ui_box(p.root, NET_X + 2, y + 17, NET_W - 4, 18);
    p.link_val = ui_text(p.band, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(p.link_val, 4, 0);
    lv_obj_set_size(p.link_val, NET_W - 12, 17);
    lv_label_set_long_mode(p.link_val, LV_LABEL_LONG_DOT);
    p.link_more = text(NET_X + 6, y + 35, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(p.link_more, LV_LABEL_LONG_DOT);     /* two lines: a reason is a sentence */
    lv_obj_set_size(p.link_more, NET_W - 12, 2 * lv_font_get_line_height(&ui_font_semi_12));
}

/* the boxes' colours and the network's title */
static void boxes(const struct hs_status *s)
{
    int look[HSM_N] = { 0 }, now = net_now(), m = hs_net_mode(now), up = 0;
    struct settings st;
    char t[40];

    if (m >= 0 && m < HSM_N)
        look[m] = s->link_on ? link_look(s->link) : LOOK_CHOSEN;
    for (int i = 0; s->link_on && i < p.nets.count && i < 3; i++) {
        const struct hotspot_net *l = &p.nets.l[i];

        up += l->link == HS_LINKED;
        m = l->bad ? -1 : hs_net_mode(l->net);
        if (m >= 0 && m < HSM_N && (p.nets.count > 1 || !i) && look[m] != LOOK_OK)
            look[m] = link_look(l->link);       /* two networks of one mode: the better */
    }
    for (m = 0; m < HSM_N; m++)
        paint(p.cell[m], p.cell_t[m], look[m]);
    paint(p.band, p.link_val, !s->link_on ? LOOK_NONE : p.nets.count > 1 ? up == p.nets.count ? LOOK_OK : LOOK_TRYING : link_look(s->link));
    settings_get(&st);
    if (now == HSN_DMR && settings_hsx_tg_id(&st))
        lv_snprintf(t, sizeof t, settings_hsx_tg_private(&st) ? "DMR  ID %lu" : "DMR  TG %lu", (unsigned long)settings_hsx_tg_id(&st));
    else
        lv_snprintf(t, sizeof t, "%s", hs_set_net_name(now));
    memset(&st, 0, sizeof st);          /* the password in it */
    lv_label_set_text(p.net_t, t);
}

void hotspot_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k;

    memset(&p, 0, sizeof p);
    hotspot_open();                     /* the hotspot's task, the first time only */
    lv_obj_update_layout(root);
    p.h = lv_obj_get_height(root);
    p.root = root;
    p.top = top;
    p.exit = exit;
    build_boxes(top + 3);
    text(LBL_X, top + 73, &ui_font_semi_14, UI_DIM, tr(STR_HOTSPOT_HEARD));
    p.heard = text(VAL_X, top + 71, &ui_font_bold_16, UI_FG, "");
    stn_touch(p.heard, STN_TAP, pick_heard, 0);
    p.ur = text(VAL_X + 160, top + 73, &ui_font_semi_14, UI_FG, "");
    p.rpts = text(VAL_X, top + 88, &ui_font_semi_14, UI_FG, "");
    p.msg = text(VAL_X, top + 101, &ui_font_semi_14, UI_CYAN, "");
    text(LBL_X, top + 116, &ui_font_semi_14, UI_DIM, tr(STR_HOTSPOT_RECENT));
    for (int i = 0; i < HOTSPOT_RECENT; i++) {
        p.recent[i] = text(VAL_X, top + 116 + i * 16, &ui_font_semi_14, UI_FG, "");
        stn_touch(p.recent[i], STN_TAP, pick_heard, i + 1);
    }
    p.rf_tx = text(LBL_X, top + 166, &ui_font_bold_16, UI_AMBER, "");
    lv_label_set_long_mode(p.rf_tx, LV_LABEL_LONG_DOT);    /* a reason too long for it: never under the keys */
    lv_obj_set_size(p.rf_tx, KEY_X - LBL_X - 4, 18);
    p.term = text(LBL_X, top + 186, &ui_font_semi_12, UI_FG, "");
    p.term_why = text(LBL_X, top + 202, &ui_font_semi_12, UI_DIM, "");
    for (int i = 0; i < 2; i++) {       /* beside the keys, never under them */
        lv_label_set_long_mode(i ? p.term_why : p.term, LV_LABEL_LONG_DOT);
        lv_obj_set_size(i ? p.term_why : p.term, LIVE_X - LBL_X - 4, lv_font_get_line_height(&ui_font_semi_12));
    }
    p.k_link_t = key(0, on_link, 0, &p.k_link);
    p.k_ref_t = key(1, on_net_key, HSK_REFL, 0);
    p.k_mod_t = key(2, on_net_key, HSK_MOD, 0);
    lv_label_set_text(key(3, on_net_key, HSK_HOST, 0), tr(STR_HOTSPOT_HOST));
    lv_label_set_text(key(4, on_setup, 0, 0), tr(STR_HOTSPOT_SETUP));
    p.k_term = ui_box(root, TERM_X, p.h - UI_POPUP_RETURN_H - 4, TERM_W, UI_POPUP_RETURN_H);
    ui_tile_style(p.k_term, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(p.k_term, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(p.k_term, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p.k_term, on_term, LV_EVENT_CLICKED, 0);
    p.k_term_t = ui_text(p.k_term, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(p.k_term_t);
    k = ui_box(root, LIVE_X, p.h - UI_POPUP_RETURN_H - 4, LIVE_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_live, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, hs_live_ui_name()));
    k = ui_box(root, KEY_X, p.h - UI_POPUP_RETURN_H - 4, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    hotspot_ui_update();
}

static const char *link_word(const struct hs_status *s)
{
    switch (s->link) {
    case HS_OFF:        return tr(STR_HOTSPOT_NOT_LINKED);
    case HS_NO_CALL:    return tr(STR_HOTSPOT_SET_MY_CALL_FIRST);
    case HS_NO_REF:     return tr(STR_HOTSPOT_CHOOSE_A_REFLECTOR);
    case HS_NO_WIFI:    return s->wifi_on ? tr(STR_HOTSPOT_WI_FI_NOT_CONNECTED) : tr(STR_HOTSPOT_WI_FI_IS_OFF);
    case HS_RESOLVING:  return tr(STR_HOTSPOT_FINDING_THE_REFLECTOR);
    case HS_NO_ADDRESS: return tr(STR_HOTSPOT_REFLECTOR_NAME_NOT_FOUND);
    case HS_LINKING:    return tr(STR_HOTSPOT_LINKING);
    case HS_LINKED:     return tr(STR_HOTSPOT_LINKED);
    case HS_WAITING:    return tr(STR_HOTSPOT_NOT_LINKED);
    }
    return "";
}

static void call_line(char *t, int size, const struct hs_call *c)
{
    if (c->sfx[0])
        lv_snprintf(t, size, "%s /%s", c->my[0] ? c->my : "?", c->sfx);
    else
        lv_snprintf(t, size, "%s", c->my[0] ? c->my : tr(STR_HOTSPOT_NO_HEADER_YET));
}

/* RF TX ON: why the last network call was not on the air ("RF TX: No P25
 * ID: SET > DV My Station"), 0 nothing to say. The reasons not in this list
 * in the words of the log (hs_air_said) */
static int rf_why_line(char *t, int size, const struct hs_status *s)
{
    static const uint16_t id[HSM_N] = { STR_MENU_MY_CALL, STR_MENU_DMR_ID, STR_MENU_MY_CALL, STR_MENU_P25_ID,
                                        STR_MENU_NXDN_ID, STR_MENU_MY_CALL };       /* HSM_* */
    char c[64];
    const char *w = s->rf_why;

    if (!s->rf_air || !w)
        return 0;
    switch (s->rf_air) {
    case HSA_NO_ID:
        if (s->rf_sub < HSM_N) {
            lv_snprintf(c, sizeof c, tr(STR_RADIO_NO_SET_DV_MY), tr_id(id[s->rf_sub]));
            w = c;
        }
        break;
    case HSA_TX_OFF:    w = tr(STR_HOTSPOT_RFW_TX_OFF); break;
    case HSA_NO_FREQ:   w = tr(STR_HOTSPOT_RFW_NO_FREQ); break;
    case HSA_OFF_FREQ: case HSA_RADIO_MODE:
        w = tr(STR_HOTSPOT_RFW_MOVED); break;
    case HSA_RF_BUSY: case HSA_TERMINAL: case HSA_BUSY: case HSA_FLOOR: case HSA_CHANNEL:
        w = tr(STR_HOTSPOT_RFW_BUSY); break;
    case HSA_REFUSED:                   /* radio.c's and tx_guard's own */
        switch (s->rf_sub) {
        case TXG_OK:            w = tr(STR_HOTSPOT_RFW_GUARD); break;
        case TXG_TX_OFF:        w = tr(STR_HOTSPOT_RFW_TX_OFF); break;
        case TXG_OUT_OF_BAND:   w = tr(STR_HOTSPOT_RFW_BAND); break;
        case TXG_HIGH_SWR:      w = tr(STR_HOTSPOT_RFW_SWR); break;
        case TXG_HOT: case TXG_TEMP_SENSOR: case TXG_TEMP_STALE:
                                w = tr(STR_HOTSPOT_RFW_HOT); break;
        case TXG_SUPPLY:        w = tr(STR_HOTSPOT_RFW_SUPPLY); break;
        case TXG_SUPPLY_HIGH:   w = tr(STR_HOTSPOT_RFW_SUPPLY_HIGH); break;
        case TXG_SUPPLY_WAIT:   w = tr(STR_HOTSPOT_RFW_SUPPLY_WAIT); break;
        case TXG_BATTERY:       w = tr(STR_HOTSPOT_RFW_BATT); break;
        case TXG_BUDGET: case TXG_TOO_SOON:
            w = tr(STR_HOTSPOT_RFW_LIMIT); break;
        case TXG_PTT_LOCK:      w = tr(STR_HOTSPOT_RFW_PTT_LOCK); break;
        case TXG_BUSY:          w = tr(STR_HOTSPOT_RFW_BUSY); break;
        case TXG_RX_PAGE:       w = tr(STR_HOTSPOT_RFW_RX_PAGE); break;
        case TXG_CP_RX_ONLY: case TXG_CP_WAIT: case TXG_CP_NOT: case TXG_CP_CC: case TXG_CP_TELL:
            w = tr(STR_HOTSPOT_RFW_CHANNEL); break;
        default: break;
        }
        break;
    default: break;
    }
    lv_snprintf(t, size, tr(STR_HOTSPOT_RFW), w);
    return 1;
}

/* the link: "LINKED  TS2   12:34", "linking...  XRF012 C", or why not */
void hotspot_ui_link_line(char *t, int size, const struct hs_status *s)
{
    if (s->link == HS_LINKED)
        lv_snprintf(t, size, "%s  %s %c  %lu:%02lu", link_word(s), s->ref, s->mod,
                    (unsigned long)(s->linked_s / 60), (unsigned long)(s->linked_s % 60));
    else if (s->link == HS_LINKING)
        lv_snprintf(t, size, "%s  %s %c", link_word(s), s->ref, s->mod);
    else
        lv_snprintf(t, size, "%s", s->link == HS_NO_REF && s->why && s->why[0] ? why_text(s->why) : link_word(s));
}

/* the link again in a moment, and why not now: 0 that is not so */
int hotspot_ui_again_line(char *t, int size, const struct hs_status *s)
{
    if (s->link != HS_WAITING && (s->link != HS_NO_ADDRESS || !s->retry_s))
        return 0;
    lv_snprintf(t, size, tr(STR_HOTSPOT_AGAIN_IN_S), s->why[0] ? why_text(s->why) : tr(STR_HOTSPOT_FAILED),
                (unsigned long)s->retry_s);
    return 1;
}

/* what goes on the air now */
void hotspot_ui_rf_line(char *t, int size, const struct hs_status *s, int rf_tx)
{
    if (!hotspot_tx_unlocked())
        lv_snprintf(t, size, "%s", tr(STR_HOTSPOT_TX_LOCKED_BENCH_CHECK));
    else if (!rf_tx)
        lv_snprintf(t, size, "%s", tr(STR_HOTSPOT_RF_TX_OFF));
    else if (!rf_why_line(t, size, s))
        lv_snprintf(t, size, "%s", tr(STR_HOTSPOT_RF_TX_ON));
}

/* Terminal: where a talk goes, or the talk now; its colour */
uint32_t hotspot_ui_term_line(char *t, int size, const struct hs_status *s)
{
    struct settings st;
    struct nt_status n;
    char c[32];

    nt_status(&n);
    if (n.net == HSN_DEXTRA) {
        lv_snprintf(c, sizeof c, "%s %c", s->ref, s->mod);
    } else if (n.net == HSN_DMR) {
        settings_get(&st);
        lv_snprintf(c, sizeof c, settings_hsx_tg_private(&st) ? "ID %lu" : "TG %lu", (unsigned long)settings_hsx_tg_id(&st));
        memset(&st, 0, sizeof st);      /* the password in it */
    } else {
        lv_snprintf(c, sizeof c, "%s", s->ref);
    }
    if (!n.on)
        lv_snprintf(t, size, "%s", tr(STR_HOTSPOT_TERM_IDLE));
    else if (n.talking)
        lv_snprintf(t, size, tr(STR_HOTSPOT_TERM_TALKING), (unsigned long)(n.talk_s / 60), (unsigned long)(n.talk_s % 60), c);
    else if (!n.unlocked)
        lv_snprintf(t, size, "%s", tr(STR_HOTSPOT_TERM_LOCKED));
    else
        lv_snprintf(t, size, tr(STR_HOTSPOT_TERM_READY), c);
    return n.talking ? UI_AMBER : n.on ? UI_CYAN : UI_DIM;
}

void hotspot_ui_update(void)
{
    struct hs_status s;
    char t[96], c[32], web[64];
    uint32_t sec = now_ms() / 1000;

    if (!p.root)
        return;
    list_tick();                        /* SETUP's LIST: DVDIR.BIN in, when read */
    hs_save_ui_update();
    hs_ids_ui_update();
    if (hs_live_ui_update())            /* LIVE is over the page */
        return;
    if (p.set_panel && p.set_live != hotspot_live_on())
        setup_values();                 /* LINK off or TERM on elsewhere: what a touch there acts on */
    hotspot_status(&s);
    if (s.changes == p.shown && sec == p.shown_s)
        return;
    p.shown = s.changes;
    p.shown_s = sec;
    hotspot_nets_get(&p.nets);
    setup_nets();
    /* the link */
    hotspot_ui_link_line(t, sizeof t, &s);
    lv_label_set_text(p.link_val, t);
    if (!s.started)
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_COULD_NOT_START_NO));
    else if (hotspot_ui_again_line(t, sizeof t, &s))
        ;
    else if (s.ip)
        lv_snprintf(t, sizeof t, "%s  %lu.%lu.%lu.%lu", s.host, (unsigned long)(s.ip >> 24),
                    (unsigned long)(s.ip >> 16 & 255), (unsigned long)(s.ip >> 8 & 255),
                    (unsigned long)(s.ip & 255));
    else
        lv_snprintf(t, sizeof t, "%s", s.host[0] ? s.host : "");
    lv_label_set_text(p.link_more, t);
    if (p.nets.count > 1 && s.started && s.link_on) {   /* several networks: how many, and which */
        int up = 0, n = 0;

        for (int i = 0; i < p.nets.count; i++)
            up += p.nets.l[i].link == HS_LINKED;
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_NETS_LINKED), up, p.nets.count);
        lv_label_set_text(p.link_val, t);
        t[0] = 0;
        for (int i = 0; i < p.nets.count && n < (int)sizeof t - 1; i++, n = (int)strlen(t))
            lv_snprintf(t + n, sizeof t - (unsigned)n, "%s%d %s %s%s", i ? "   " : "", i + 1,
                        p.nets.l[i].bad ? "-" : hs_net_name(p.nets.l[i].net),
                        p.nets.l[i].bad ? "" : p.nets.l[i].link == HS_LINKED ? "OK" : "...", p.nets.l[i].talking ? " *" : "");
        lv_label_set_text(p.link_more, t);
    }
    boxes(&s);
    /* the keys: LINK as it is, the reflector, the module */
    lv_label_set_text(p.k_link_t, s.link_on ? tr(STR_HOTSPOT_LINK_ON) : tr(STR_HOTSPOT_LINK_OFF));
    ui_tile_style(p.k_link, s.link_on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    net_keys();
    /* the last call */
    if (s.have_last) {
        const struct hs_call *l = &s.last;

        call_line(t, sizeof t, l);
        if (l->active) {
            lv_snprintf(c, sizeof c, "  %lu s", (unsigned long)(l->dur_ms / 1000));
            lv_strlcpy(t + strlen(t), c, sizeof t - strlen(t));
        }
        lv_label_set_text(p.heard, t);
        lv_obj_set_style_text_color(p.heard, ui_c(l->active ? UI_GREEN : UI_FG), 0);
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_UR), l->ur);
        lv_label_set_text(p.ur, t);
        lv_snprintf(t, sizeof t, tr(STR_HOTSPOT_RPT1_RPT2), l->rpt1, l->rpt2);
        lv_label_set_text(p.rpts, t);
        lv_snprintf(t, sizeof t, "%s", l->msg[0] ? l->msg : "");
        lv_label_set_text(p.msg, t);
    } else {
        lv_label_set_text(p.heard, "-");
        lv_label_set_text(p.ur, "");
        lv_label_set_text(p.rpts, "");
        lv_label_set_text(p.msg, "");
    }
    for (int i = 0; i < HOTSPOT_RECENT; i++) {
        if (i < s.recent_n) {
            const struct hs_call *r = &s.recent[i];

            call_line(c, sizeof c, r);
            lv_snprintf(t, sizeof t, "%-9s %-16s %lu s", r->clock[0] ? r->clock : "--:--:--", c,
                        (unsigned long)(r->dur_ms / 1000));
        } else {
            t[0] = 0;
        }
        lv_label_set_text(p.recent[i], t);
    }
    /* DMR / YSF / M17 (hs_net.h): who is talking (call, IDS.BIN's name,
     * talk group or room, mode, RF or NET) and the last heard */
    {
        const struct hs_heard_list *hl = hs_net_heard_ui();
        static struct ids_info id;

        for (int i = 0; i < hl->n && i <= HOTSPOT_RECENT; i++) {
            const struct hs_heard *h = &hl->h[i];
            char who[40], note[WST_NOTE];
            int r;

            hs_heard_label(h, who, sizeof who);
            if (!h->call[0] && h->id) {                     /* DMR: IDS.BIN's call and name */
                if ((r = ids_get(h->id, &id)) < 0)
                    ids_want(h->id);
                else if (r == 1)
                    lv_snprintf(who, sizeof who, "%s %.16s", id.callsign, id.name);
            }
            hs_pos_note(h, note, sizeof note);
            lv_snprintf(t, sizeof t, "%s  %s %s", who, note, h->mode < HSM_N ? hs_mode_name(h->mode) : "");
            if (i == 0) {
                lv_label_set_text(p.heard, t);
                lv_obj_set_style_text_color(p.heard, ui_c(h->active ? UI_GREEN : UI_FG), 0);
                lv_label_set_text(p.ur, "");
                lv_label_set_text(p.rpts, "");
                lv_label_set_text(p.msg, "");
            } else {
                lv_label_set_text(p.recent[i - 1], t);
            }
        }
    }
    /* where the handheld's last call went, and RF MODE AUTO: in the lines
     * a D-STAR call does not use */
    if (!s.have_last || hs_net_heard_ui()->n > 0) {
        route_line(t, sizeof t);
        lv_label_set_text(p.rpts, t);
        auto_line(t, sizeof t);
        lv_label_set_text(p.msg, t);
    }
    /* the web page: only with Wi-Fi on, connected and the server up */
    if (!s.wifi_on)
        lv_snprintf(web, sizeof web, tr(STR_HOTSPOT_WI_FI_IS_OFF));
    else if (!s.my_ip)
        lv_snprintf(web, sizeof web, tr(STR_HOTSPOT_WI_FI_NOT_CONNECTED));
    else if (!s.web)
        lv_snprintf(web, sizeof web, "Web page: needs CONSOLE on (WIFI.TXT)");
    else
        lv_snprintf(web, sizeof web, tr(STR_HOTSPOT_WEB_HTTP_HOTSPOT), (unsigned long)(s.my_ip >> 24),
                    (unsigned long)(s.my_ip >> 16 & 255), (unsigned long)(s.my_ip >> 8 & 255),
                    (unsigned long)(s.my_ip & 255));
    /* Network Terminal (nt.h): its key, where a talk goes, the talk now
       or why the last was refused or ended */
    {
        struct nt_status n;

        nt_status(&n);
        {
            uint8_t rf_tx;

            SETTINGS_FIELD(hsx_rf_tx, &rf_tx);
            hotspot_ui_rf_line(t, sizeof t, &s, rf_tx == 1 || (hotspot_live_on() & HS_LIVE_RF_TX));
            lv_label_set_text(p.rf_tx, t);
        }
        lv_label_set_text(p.k_term_t, n.on ? tr(STR_HOTSPOT_TERM_ON) : tr(STR_HOTSPOT_TERM_OFF));
        ui_tile_style(p.k_term, n.talking ? UI_TILE_AMBER : n.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
        {
            uint32_t colour = hotspot_ui_term_line(t, sizeof t, &s);

            lv_label_set_text(p.term, t);
            lv_obj_set_style_text_color(p.term, ui_c(colour), 0);
        }
        lv_label_set_text(p.term_why, n.why ? nt_why_text(n.why) : web);      /* (nothing to say: the web page) */
    }
}

void hotspot_ui_closed(void)
{
    hs_save_ui_closed();
    hs_ids_ui_closed();
    hs_live_ui_closed();
    list_free();                        /* the directory's memory back (the page's objects go with it) */
    memset(&p, 0, sizeof p);
}

void hotspot_ui_setup(void)
{
    if (p.root && !p.set_panel)
        on_setup(0);
}

int hotspot_ui_in_setup(void)
{
    return p.set_panel != 0;
}

int hotspot_ui_back(void)
{
    if (hs_save_ui_back()) {
        p.shown = 0;
        return 1;
    }
    if (hs_live_ui_back()) {
        p.shown = 0;
        return 1;
    }
    if (hs_ids_ui_back())               /* IDs open: back to SETUP's LINKS */
        return 1;
    if (!p.kbd_panel && p.l_panel) {    /* LIST open: back to SETUP */
        list_close();
        return 1;
    }
    if (!p.kbd_panel && p.set_panel) {  /* SETUP open: back to the page */
        close_setup();
        p.shown = 0;
        return 1;
    }
    if (!p.kbd_panel)
        return 0;
    close_keyboard();
    return 1;
}
