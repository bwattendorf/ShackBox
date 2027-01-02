/* SET > Time Set > NTP Function: see ntp_ui.h */
#include "entry.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "ntp_text.h"
#include "ntp_ui.h"
#include "ontime.h"
#include "popup.h"
#include "qso_ntp.h"
#include "theme.h"

#define LISTED 4                        /* the keys for qso_ntp_listed()'s */
#define KEY_H  34
#define GAP    6

static struct {
    lv_obj_t *panel, *on, *on_t, *srv[LISTED], *typed, *typed_t, *line[3];
    lv_timer_t *timer;
} u;

/* how the last question ended, or what comes first */
static enum ntp_text why_text(const struct qso_ntp_status *s)
{
    switch (s->why) {
    case QSO_NTP_WHY_NO_WIFI:   return NTPT_NO_WIFI;
    case QSO_NTP_WHY_NO_NAME:   return NTPT_NO_NAME;
    case QSO_NTP_WHY_NO_ANSWER: return NTPT_NO_ANSWER;
    case QSO_NTP_WHY_REFUSED:   return NTPT_REFUSED;
    case QSO_NTP_WHY_BAD:       return NTPT_BAD;
    default:                    return NTPT_SOON;
    }
}

/* the network's time and the PC's too far apart: 1, said in @t */
static int apart_text(char *t, int size)
{
    char f[64], d[20];
    int32_t ms;
    unsigned a;

    if (!ontime_apart(&ms))
        return 0;
    a = (unsigned)(ms < 0 ? -ms : ms);
    if (a < 1000)
        lv_snprintf(d, sizeof d, "%s%u ms", ms < 0 ? "-" : "+", a);
    else
        lv_snprintf(d, sizeof d, "%s%u.%u s", ms < 0 ? "-" : "+", a / 1000, a / 100 % 10);
    lv_snprintf(t, (size_t)size, ntp_text(NTPT_APART, f, sizeof f), d);
    return 1;
}

void ntp_ui_value(char *t, int size)
{
    struct qso_ntp_status s;

    qso_ntp_status(&s);
    if (!s.on)
        lv_snprintf(t, (size_t)size, "%s", tr(STR_MENU_OFF));
    else if (!s.server[0])
        ntp_text(NTPT_CHOOSE, t, size);
    else if (apart_text(t, size))
        ;
    else if (s.have)
        ntp_words(t, size, 1, (unsigned)(s.age_s / 60));
    else
        ntp_text(why_text(&s), t, size);
}

static void say(int i, uint32_t colour, const char *t)
{
    if (strcmp(lv_label_get_text(u.line[i]), t))
        lv_label_set_text(u.line[i], t);
    lv_obj_set_style_text_color(u.line[i], ui_c(colour), 0);
}

static void draw(lv_timer_t *timer)
{
    struct qso_ntp_status s;
    char t[80];
    int listed = 0;

    (void)timer;
    qso_ntp_status(&s);
    lv_snprintf(t, sizeof t, "%s: %s", tr(STR_MENU_NTP_FUNCTION), s.on ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
    lv_label_set_text(u.on_t, t);
    ui_tile_style(u.on, s.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    for (int i = 0; i < LISTED; i++) {
        const char *name = qso_ntp_listed(i);
        int is = name && !strcmp(name, s.server);

        listed |= is;
        ui_tile_style(u.srv[i], is ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    ui_tile_style(u.typed, s.server[0] && !listed ? UI_TILE_CYAN : UI_TILE_NORMAL);
    if (s.server[0] && !listed)
        lv_label_set_text(u.typed_t, s.server);
    else
        lv_label_set_text(u.typed_t, ntp_text(NTPT_TYPE, t, sizeof t));
    if (!s.on) {
        say(0, UI_DIM, ntp_text(NTPT_OFF, t, sizeof t));
        say(1, UI_DIM, "");
        say(2, UI_DIM, "");
        return;
    }
    if (!s.server[0]) {
        ntp_text(NTPT_CHOOSE, t, sizeof t);
    } else if (s.have) {
        ntp_words(t, sizeof t, 0, (unsigned)(s.age_s / 60));
    } else {
        ntp_text(why_text(&s), t, sizeof t);
    }
    say(0, s.have && s.slots ? UI_GREEN : UI_AMBER, t);
    t[0] = 0;                           /* kept, and the last question failed or it is not good enough */
    if (s.have && s.why != QSO_NTP_WHY_NONE)
        ntp_text(why_text(&s), t, sizeof t);
    else if (s.have && !s.slots)
        ntp_text(NTPT_CLOCKS, t, sizeof t);
    say(1, UI_AMBER, t);
    if (!apart_text(t, sizeof t))
        t[0] = 0;
    say(2, UI_AMBER, t);
}

static void on_switch(lv_event_t *e)
{
    struct qso_ntp_status s;

    (void)e;
    qso_ntp_status(&s);
    qso_ntp_set(!s.on, 0);
    draw(0);
}

static void on_server(lv_event_t *e)
{
    const char *name = qso_ntp_listed((int)(intptr_t)lv_event_get_user_data(e));
    struct qso_ntp_status s;

    qso_ntp_status(&s);
    if (name)
        qso_ntp_set(s.on, name);        /* chosen; it is switched ON by its own key */
    draw(0);
}

static void on_typed(const char *text)
{
    struct qso_ntp_status s;
    char t[64];

    qso_ntp_status(&s);
    if (*text && qso_ntp_set(s.on, text))
        menu_ui_note(ntp_text(NTPT_NO_NAME, t, sizeof t));
    if (u.panel)
        draw(0);
}

/* (its ENT is the radio's alone, not the web keyboard's: entry.h. Whose time
 * the radio runs on is not typed from the network) */
static void on_type(lv_event_t *e)
{
    struct qso_ntp_status s;
    char t[64];

    (void)e;
    qso_ntp_status(&s);
    for (int i = 0; i < LISTED; i++)
        if (!strcmp(s.server, qso_ntp_listed(i)))
            s.server[0] = 0;
    ui_entry_open(ntp_text(NTPT_TYPE, t, sizeof t), UI_ENTRY_LINE, s.server, QSO_NTP_SERVER_MAX - 2, on_typed);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    ntp_ui_back();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int arg)
{
    lv_obj_t *k = ui_box(u.panel, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    return k;
}

/* @k's caption, in its middle, with dots at the end where it is too long */
static lv_obj_t *caption(lv_obj_t *k, int w, const char *t)
{
    lv_obj_t *l = ui_text(k, &ui_font_semi_14, UI_FG, t);

    lv_obj_set_size(l, w - 12, lv_font_get_line_height(&ui_font_semi_14));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return l;
}

void ntp_ui_open(lv_obj_t *root, int top)
{
    int h, w = (LV_HOR_RES - 16 - GAP) / 2, y = 4;

    if (u.panel)
        return;
    lv_obj_update_layout(root);
    h = lv_obj_get_height(root) - top;
    memset(&u, 0, sizeof u);
    u.panel = ui_box(root, 0, top, LV_HOR_RES, h);
    lv_obj_set_style_bg_opa(u.panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.panel, ui_c(UI_BG0), 0);
    lv_obj_add_flag(u.panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    u.on = key(8, y, w, KEY_H, on_switch, 0);
    u.on_t = caption(u.on, w, "");
    u.typed = key(8 + w + GAP, y, w, KEY_H, on_type, 0);
    u.typed_t = caption(u.typed, w, "");
    y += KEY_H + GAP;
    for (int i = 0; i < LISTED; i++) {
        const char *name = qso_ntp_listed(i);

        u.srv[i] = key(8 + i % 2 * (w + GAP), y + i / 2 * (KEY_H + GAP), w, KEY_H, on_server, i);
        caption(u.srv[i], w, name ? name : "");
    }
    y += 2 * (KEY_H + GAP) + 2;
    for (int i = 0; i < 3; i++) {
        u.line[i] = ui_text(u.panel, &ui_font_semi_14, UI_DIM, "");
        lv_obj_set_pos(u.line[i], 10, y + i * 20);
        lv_obj_set_size(u.line[i], LV_HOR_RES - 10 - UI_POPUP_RETURN_W - 26, lv_font_get_line_height(&ui_font_semi_14));
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_DOT);
    }
    ui_return_icon(key(LV_HOR_RES - 8 - UI_POPUP_RETURN_W, h - 38, UI_POPUP_RETURN_W, 34, on_return, 0));
    u.timer = lv_timer_create(draw, 500, 0);
    draw(0);
}

int ntp_ui_is_open(void)
{
    return u.panel != 0;
}

int ntp_ui_back(void)
{
    if (!u.panel)
        return 0;
    lv_obj_delete_async(u.panel);
    ntp_ui_closed();
    return 1;
}

void ntp_ui_closed(void)
{
    if (u.timer)
        lv_timer_delete(u.timer);
    memset(&u, 0, sizeof u);
}
