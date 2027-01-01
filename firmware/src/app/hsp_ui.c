/* The Hotspot Passwords page: see hsp_ui.h */
#include <stdint.h>
#include "entry.h"
#include "hs_card.h"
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
#include "theme.h"

enum { N_BM, N_TGIF, N_OTHER, NETS };
#define HOST_MAX 39                     /* characters: hsx_host's, nt_pass's */
#define ROW_H    54

static struct {
    lv_obj_t *root, *server[NETS], *pass[NETS], *use[NETS], *say;
    void (*exit)(void), (*voice)(void);
    char host[NETS][HOST_MAX + 1];
    int row;                            /* the one a keyboard is open for */
    int saving, seen;                   /* a save asked for; the card was read */
} u;

static const char *const names[NETS] = { "BrandMeister", "TGIF", "DMR" };

static int has(const char *t, const char *word)         /* @word in lower case */
{
    for (; *t; t++) {
        int i = 0;

        while (word[i] && (t[i] >= 'A' && t[i] <= 'Z' ? t[i] + 32 : t[i]) == word[i])
            i++;
        if (!word[i])
            return 1;
    }
    return 0;
}

/* the servers: SETUP's in the row of its network, else one the card has a
 * password for, else the network's usual one (BrandMeister: the United
 * States'; SERVER changes it) */
static void hosts(void)
{
    struct settings s;
    char now[sizeof s.hsx_host + 1];
    const char *card;

    settings_get(&s);
    memcpy(now, s.hsx_host, sizeof s.hsx_host);
    now[sizeof s.hsx_host] = 0;
    if (hs_set_net(&s) != HSN_DMR)
        now[0] = 0;                     /* a reflector's: no password goes there */
    memset(&s, 0, sizeof s);
    card = hs_card_dmr_host("brandmeister");
    format(u.host[N_BM], sizeof u.host[0], "%s", has(now, "brandmeister") ? now : card ? card : "3102.master.brandmeister.network");
    format(u.host[N_TGIF], sizeof u.host[0], "%s", has(now, "tgif") ? now : "tgif.network");
    format(u.host[N_OTHER], sizeof u.host[0], "%s", has(now, "brandmeister") || has(now, "tgif") ? "" : now);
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

static void server_done(const char *t)
{
    struct settings s;
    const char *why;

    if (!u.root || !t[0])
        return;
    settings_get(&s);                   /* SETUP's own check of a name; not saved */
    why = hs_set_field(&s, HSF_SERVER, t);
    memset(&s, 0, sizeof s);
    if (why)
        menu_ui_note(why);
    else
        format(u.host[u.row], sizeof u.host[0], "%s", t);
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

static void on_server(lv_event_t *e)
{
    u.row = (int)(intptr_t)lv_event_get_user_data(e);
    ui_entry_open(tr(STR_HSP_SERVER), UI_ENTRY_LINE, u.host[u.row], HOST_MAX, server_done);
    ui_entry_web_enter_ok();            /* a setting: nothing sent */
}

static void on_pass(lv_event_t *e)
{
    u.row = (int)(intptr_t)lv_event_get_user_data(e);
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

    if (!u.host[r][0]) {
        menu_ui_note(tr(STR_HSP_SERVER_FIRST));
        return;
    }
    settings_get(&s);
    for (int i = 0; i < 16 && hs_set_net(&s) != HSN_DMR; i++)
        hs_set_next(&s, HSF_NET);
    why = hs_set_field(&s, HSF_SERVER, u.host[r]);
    if (!why)
        why = hs_set_field(&s, HSF_PORT, "");           /* the protocol's own */
    if (!why)
        settings_set(&s);
    memset(&s, 0, sizeof s);
    menu_ui_note(why ? why : tr(STR_HSP_USED));
    hsp_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int arg, const char *t)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, t));
    return k;
}

static lv_obj_t *text(int x, int y, int w, int colour, const char *t)
{
    lv_obj_t *l = ui_text(u.root, &ui_font_semi_14, colour, t);

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(&ui_font_semi_14));
    return l;
}

void hsp_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*voice)(void))
{
    int y = top + 4;
    lv_obj_t *k;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.voice = voice;
    hs_card_request();
    hosts();
    for (int i = 0; i < NETS; i++, y += ROW_H) {
        text(10, y + 2, 110, UI_FG, names[i]);
        u.pass[i] = text(124, y + 2, 120, UI_DIM, "");
        u.server[i] = text(10, y + 24, 234, UI_DIM, "");
        key(250, y, 72, ROW_H - 8, on_server, i, tr(STR_HSP_SERVER));
        key(326, y, 84, ROW_H - 8, on_pass, i, tr(STR_HSP_PASSWORD));
        u.use[i] = key(414, y, 56, ROW_H - 8, on_use, i, tr(STR_DVMEM_USE));
    }
    u.say = text(10, y, LV_HOR_RES - 20, UI_AMBER, "");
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
    int r, dmr;

    if (!u.root)
        return;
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
    }
    put(u.say, tr(STR_HSP_HINT));
}

void hsp_ui_closed(void)
{
    u.root = 0;
}
