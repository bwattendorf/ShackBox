/* The DV AUTO REPLY page: see dv_reply_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_log.h"
#include "dv_reply_ui.h"
#include "dv_send_ui.h"
#include "dv_set.h"
#include "dv_set_ui.h"
#include "lib.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"

#define LBL_X   14
#define VAL_X   110
#define LINES   5                       /* the calls shown, newest first */

static const uint16_t reply_names[DV_REPLY_N] = { STR_REPLY_OFF, STR_REPLY_ON, STR_REPLY_VOICE, STR_REPLY_POSITION };

static struct {
    lv_obj_t *root;
    lv_obj_t *k_reply[DV_REPLY_N], *head, *line[LINES], *more;
    void (*exit)(void);
    int reply_shown;
    uint32_t seq_shown, minute_shown;
    char my_shown[16];
} d;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static void on_reply(lv_event_t *e)
{
    struct settings s;

    settings_get(&s);
    s.dv_reply = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set(&s);
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(d.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static lv_obj_t *label(int x, int y, const lv_font_t *font, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(d.root, font, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

void dv_reply_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;

    d.root = root;
    d.exit = exit;
    d.reply_shown = -1;
    d.seq_shown = 0;
    d.minute_shown = ~0u;

    label(LBL_X, y + 6, &ui_font_semi_14, UI_DIM, tr(STR_REPLY_AUTO_REPLY));
    for (int i = 0; i < DV_REPLY_N; i++)
        d.k_reply[i] = key(VAL_X + i * 84, y, 78, 28, on_reply, i, tr_id(reply_names[i]));
    y += 34;
    dv_send_ui_build(root, LBL_X, y);   /* REPLY TX: armed for this session by a touch (dv_send.h) */
    y += 34;
    d.head = label(LBL_X, y, &ui_font_semi_14, UI_FG, "");
    y += 22;
    for (int i = 0; i < LINES; i++, y += 21)
        d.line[i] = label(LBL_X + 8, y, &ui_font_semi_14, UI_FG, "");
    d.more = label(LBL_X, y + 2, &ui_font_semi_12, UI_DIM, "");

    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    dv_reply_ui_update();
}

static void pick_style(lv_obj_t *k, int on)
{
    lv_obj_set_style_bg_color(k, ui_c(on ? UI_SELECT : UI_UNSEL), 0);
}

static int same(const char *a, const char *b)
{
    for (; *a && *a == *b; a++, b++)
        ;
    return *a == *b;
}

/* how long ago @e was heard, in @s's start, @now_s uptime */
static void ago(char *t, int size, const struct call_entry *e, const struct settings *s, uint32_t now_s)
{
    uint32_t a;

    if (e->start != s->starts || now_s < e->at_s) {
        format(t, size, tr(STR_REPLY_BEFORE_RESTART));
        return;
    }
    a = now_s - e->at_s;
    if (a < 60)
        format(t, size, tr(STR_REPLY_NOW));
    else if (a < 3600)
        format(t, size, tr(STR_REPLY_MIN_AGO), (unsigned long)(a / 60));
    else
        format(t, size, tr(STR_REPLY_H_AGO), (unsigned long)(a / 3600));
}

void dv_reply_ui_update(void)
{
    static struct call_entry e;         /* the GUI task's: off its stack */
    struct settings s;
    char my[16], t[96], when[20];
    uint32_t now_s = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 1000, minute = now_s / 60;
    int shown = 0, found = 0, n;

    if (!d.root)
        return;
    dv_send_ui_update();
    settings_get(&s);
    if (s.dv_reply != d.reply_shown) {
        d.reply_shown = s.dv_reply;
        for (int i = 0; i < DV_REPLY_N; i++)
            pick_style(d.k_reply[i], s.dv_reply == i);
    }
    dv_set_ui_my(&s, my, sizeof my);
    if (call_log_seq() == d.seq_shown && same(my, d.my_shown) && minute == d.minute_shown)
        return;
    d.seq_shown = call_log_seq();
    d.minute_shown = minute;
    memcpy(d.my_shown, my, sizeof my);
    n = call_log_count();
    for (int i = 0; i < n && my[0]; i++) {
        if (!call_log_get(i, &e) || !dv_reply_due(&e, my))
            continue;
        found++;
        if (shown >= LINES)
            continue;
        ago(when, sizeof when, &e, &s, now_s);
        format(t, sizeof t, "%8s %s%4s  %s%s  %lu.%03lu  %s", e.text[CALL_T_SRC], e.text[CALL_T_SFX][0] ? "/" : " ",
               e.text[CALL_T_SFX], e.text[CALL_T_RPT1][0] ? tr(STR_REPLY_VIA) : "", e.text[CALL_T_RPT1],
               (unsigned long)(e.hz / 1000000), (unsigned long)(e.hz / 1000 % 1000), when);
        lv_label_set_text(d.line[shown++], t);
    }
    for (int i = shown; i < LINES; i++)
        lv_label_set_text(d.line[i], "");
    if (!my[0])
        format(t, sizeof t, tr(STR_REPLY_NO_CALL_SET_SET));
    else if (!found)
        format(t, sizeof t, tr(STR_REPLY_CALLS_TO_IN_THE), my);
    else
        format(t, sizeof t, tr(STR_REPLY_CALLS_TO_IN_THE_2), my, found);
    lv_label_set_text(d.head, t);
    lv_obj_set_style_text_color(d.head, ui_c(my[0] ? UI_FG : UI_AMBER), 0);
    if (found > LINES)
        format(t, sizeof t, tr(STR_REPLY_AND_MORE_MENU_CD), found - LINES);
    else
        t[0] = 0;
    lv_label_set_text(d.more, t);
}

void dv_reply_ui_closed(void)
{
    dv_send_ui_closed();
    d.root = 0;
}
