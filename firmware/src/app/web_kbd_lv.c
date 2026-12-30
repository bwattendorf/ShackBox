/* The web keyboard on the screen (web_kbd_lv.h): the focused field for
 * web_kbd_run, and the "WEB KBD" note. The gui task only: LVGL is touched
 * nowhere else. Nothing here transmits or logs: a key is what the
 * on-screen keyboard's own key would do to its text area (LVGL's
 * lv_keyboard does the same: lv_textarea_add_char, delete, the cursor;
 * OK sends LV_EVENT_READY to the keyboard, then its text area; close,
 * LV_EVENT_CANCEL), and OK only where web_kbd.c lets it through
 * (WK_ENTER_OK). */
#include "lvgl.h"
#include "entry.h"
#include "theme.h"
#include "web_kbd.h"
#include "web_kbd_lv.h"
#include "wifi_ui.h"

#define LOOK_MS 300                     /* the page's state refreshed this often while connected */
#define NOTE_SHOW_MS 4000               /* a note on the screen this long */
#define DEPTH_MAX 12                    /* the object tree searched this deep */

/* the keyboard shown, topmost first: the last child is drawn last */
static lv_obj_t *find_kb(lv_obj_t *o, int depth)
{
    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) || depth > DEPTH_MAX)
        return 0;
    if (lv_obj_check_type(o, &lv_keyboard_class))
        return lv_keyboard_get_textarea(o) ? o : 0;
    for (int i = (int)lv_obj_get_child_count(o) - 1; i >= 0; i--) {
        lv_obj_t *k = find_kb(lv_obj_get_child(o, i), depth + 1);

        if (k)
            return k;
    }
    return 0;
}

/* the keyboard's title: the first label beside it (the pages put one
 * over the text area) */
static const char *kb_name(lv_obj_t *kb)
{
    lv_obj_t *p = lv_obj_get_parent(kb);
    uint32_t n = p ? lv_obj_get_child_count(p) : 0;

    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(p, (int32_t)i);

        if (lv_obj_check_type(c, &lv_label_class))
            return lv_label_get_text(c);
    }
    return "";
}

/* a small letter where the field takes only the capital (MY STATION's
 * call: its keys show capitals): the capital, as its key would type */
static int capital_if_only(lv_obj_t *ta, int k)
{
    const char *ok = lv_textarea_get_accepted_chars(ta);
    int small = 0, big = 0;

    if (!ok || k < 'a' || k > 'z')
        return k;
    for (; *ok; ok++) {
        small |= *ok == k;
        big |= *ok == k - 32;
    }
    return !small && big ? k - 32 : k;
}

static void kb_key(void *ctx, int k)
{
    lv_obj_t *kb = ctx, *ta = lv_keyboard_get_textarea(kb);

    if (!ta)
        return;
    switch (k) {
    case WK_BACK:
        lv_textarea_delete_char(ta);
        break;
    case WK_DEL:
        lv_textarea_delete_char_forward(ta);
        break;
    case WK_LEFT:
        lv_textarea_cursor_left(ta);
        break;
    case WK_RIGHT:
        lv_textarea_cursor_right(ta);
        break;
    case WK_HOME:
        lv_textarea_set_cursor_pos(ta, 0);
        break;
    case WK_END:
        lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
        break;
    case WK_ENTER:                      /* web_kbd.c: only with WK_ENTER_OK */
        if (lv_obj_send_event(kb, LV_EVENT_READY, 0) == LV_RESULT_OK)
            lv_obj_send_event(ta, LV_EVENT_READY, 0);
        break;
    case WK_ESC:
        if (lv_obj_send_event(kb, LV_EVENT_CANCEL, 0) == LV_RESULT_OK)
            lv_obj_send_event(ta, LV_EVENT_CANCEL, 0);
        break;
    default:
        if (k >= 0x20 && k <= 0x7E)
            lv_textarea_add_char(ta, (uint32_t)capital_if_only(ta, k));
        break;
    }
}

static const char *kb_text(void *ctx)
{
    lv_obj_t *ta = lv_keyboard_get_textarea(ctx);

    return ta ? lv_textarea_get_text(ta) : "";
}

static void entry_key(void *ctx, int k)
{
    (void)ctx;
    ui_entry_web_key(k == WK_BACK ? '\b' : k == WK_ENTER ? '\n' : k);
}

static const char *entry_text(void *ctx)
{
    (void)ctx;
    return ui_entry_web_text();
}

/* the field with the focus now into @f; 0 if none */
static const struct web_kbd_field *focused(struct web_kbd_field *f)
{
    lv_obj_t *kb;

    if (ui_entry_web_open()) {
        *f = (struct web_kbd_field){ ui_entry_web_title(), ui_entry_web_enter_is_ok() ? WK_ENTER_OK : 0,
                                     0, entry_key, entry_text };
        return f;
    }
    if (!(kb = find_kb(lv_layer_top(), 0)) && !(kb = find_kb(lv_screen_active(), 0)))
        return 0;
    *f = (struct web_kbd_field){
        kb_name(kb),
        (lv_obj_has_flag(kb, WEB_KBD_ENTER_OK_FLAG) ? WK_ENTER_OK : 0) |
        (lv_textarea_get_password_mode(lv_keyboard_get_textarea(kb)) || wifi_ui_typing_secret() ? WK_PASSWORD : 0),
        kb, kb_key, kb_text
    };
    return f;
}

/* "WEB KBD" at the top right, and a note for a while */
static void show(uint32_t now, int on)
{
    static lv_obj_t *tag;
    static int shown = -1;
    uint32_t at;
    int n = web_kbd_note(&at), what;

    if (n != WK_NOTE_NONE && (!at || now - at >= NOTE_SHOW_MS))
        n = WK_NOTE_NONE;
    what = n ? n + 1 : on;              /* 0 nothing, 1 the tag, 2.. a note */
    if (what && tag && lv_obj_get_index(tag) != (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1)
        lv_obj_move_foreground(tag);    /* over a page opened since (the menu's are on the top layer) */
    if (what == shown)
        return;
    shown = what;
    if (!tag) {
        tag = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(tag, &ui_font_semi_14, 0);
        lv_obj_set_style_text_color(tag, ui_c(UI_CYAN), 0);
        lv_obj_set_style_bg_color(tag, ui_c(UI_PANEL), 0);
        lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(tag, 4, 0);
        lv_obj_set_style_radius(tag, 3, 0);
        lv_obj_remove_flag(tag, LV_OBJ_FLAG_CLICKABLE);
    }
    if (!what) {
        lv_obj_add_flag(tag, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(tag, what == 1 ? "WEB KBD"
                      : n == WK_NOTE_NO_FIELD ? "WEB KBD: no text field open"
                      : "WEB KBD: press OK on the radio to send");
    lv_obj_align(tag, LV_ALIGN_TOP_RIGHT, -4, 24);
    lv_obj_remove_flag(tag, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(tag);
}

void web_kbd_lv_poll(uint32_t now)
{
    static uint32_t looked;
    int on = web_kbd_connected(now);

    if (web_kbd_waiting() || (on && now - looked >= LOOK_MS)) {
        struct web_kbd_field f;

        looked = now;
        web_kbd_run(focused(&f), now);
    }
    show(now, web_kbd_shown(now));
}
