/* The password's keys (secret_kbd.h). The gui task; ui_private() any. */
#include "FreeRTOS.h"
#include "task.h"
#include "secret_kbd.h"
#include "entry.h"
#include "lang.h"
#include "lib.h"
#include "lvgl.h"
#include "popup.h"
#include "theme.h"

#define X 6
#define Y 26
#define W 468
#define H 244
#define LEFT 12
#define KW 40                           /* a key, as entry.c's */
#define KH 32
#define GX 45                           /* key to key */
#define GY 35
#define TOP 66                          /* the first row */
#define FIELD_Y 32
#define SHOW_W (GX + KW)
#define FIELD_W (W - 2 * LEFT - SHOW_W - 5)
#define KEYS 38                         /* three rows of 10 and one of 8 */
#define DRAWN_MS 300                    /* closed: what was under it is drawn again within this */
_Static_assert(LEFT + 9 * GX + KW <= W - 10 && TOP + 4 * GY + KH <= H - 4, "the keys inside the card");

enum { SMALL, CAPITAL, SIGNS, PAGES };
static const char *const chars[PAGES] = {
    "1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm.",
    "1234567890" "QWERTYUIOP" "ASDFGHJKL-" "ZXCVBNM.",
    "!@#$%^&*()" "-_=+[]{}\\|" ";:'\",.<>/?" "`~      ",      /* a space: no key */
};

static char text[UI_SECRET_MAX + 1];    /* SECRET, and what of it the field shows */
static char shown[UI_SECRET_MAX + 2];
static int len, max_len, page;
static void (*done_cb)(const char *);
static lv_obj_t *field, *count, *keys[KEYS], *names[KEYS], *shift, *shift_name, *signs_name;
static int popup;                       /* the one all this is of (ui_popup_id) */
static uint8_t in_sight;                /* SHOW held */
static uint8_t ent_closing;             /* ENT is closing it: @done still needs the text */
static volatile uint8_t is_open, was_open;
static volatile TickType_t closed_at;   /* the RTOS's ticks, not LVGL's: ui_private() is asked in the remote task */

static void wipe(void)
{
    memset(text, 0, sizeof text);
    memset(shown, 0, sizeof shown);
    len = 0;
}

int ui_secret_kbd_now(void)
{
    return is_open;
}

int ui_private(void)
{
    return ui_entry_private() || is_open || (was_open && xTaskGetTickCount() - closed_at < pdMS_TO_TICKS(DRAWN_MS));
}

static void show(void)
{
    char b[24];
    int i, from = 0;

    memset(shown, 0, sizeof shown);
    for (i = 0; i < len; i++)
        shown[i] = in_sight ? text[i] : '*';
    if (len < max_len)
        shown[i++] = '_';
    while (from < i && lv_text_get_width(shown + from, (uint32_t)(i - from), &ui_font_bold_16, 0) > FIELD_W - 16)
        from++;                         /* a long one's end */
    lv_label_set_text_static(field, shown + from);      /* no copy on LVGL's heap */
    lv_snprintf(b, sizeof b, "%d / %d", len, max_len);
    lv_label_set_text(count, b);
}

static void show_page(void)
{
    char b[2] = { 0, 0 };

    for (int i = 0; i < KEYS; i++) {
        b[0] = chars[page][i];
        if (b[0] == ' ') {
            lv_obj_add_flag(keys[i], LV_OBJ_FLAG_HIDDEN);
            b[0] = 0;
        } else {
            lv_obj_remove_flag(keys[i], LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(names[i], b);
    }
    ui_tile_style(shift, page == CAPITAL ? UI_TILE_CYAN : UI_TILE_NORMAL);
    lv_label_set_text(shift_name, page == CAPITAL ? "abc" : "ABC");
    lv_label_set_text(signs_name, page == SIGNS ? "abc" : "!#$");
}

static void closed(void)
{
    if (ui_popup_has(popup))
        return;                         /* an older one, shut under it */
    if (!ent_closing)                   /* on ENT press() does it, after @done */
        wipe();
    closed_at = xTaskGetTickCount();
    was_open = 1;
    is_open = in_sight = 0;
    done_cb = 0;
}

static void press(int k)
{
    if (k == '\n') {
        void (*cb)(const char *) = done_cb;

        ent_closing = 1;
        ui_popup_close();
        ent_closing = 0;
        if (cb)
            cb(text);
        if (!is_open)                   /* one @cb opened began with it wiped */
            wipe();
        return;
    }
    if (k == '\b') {
        if (len)
            text[--len] = 0;
    } else if (len < max_len) {
        text[len++] = (char)k;
    }
    show();
}

static void on_char(lv_event_t *e)
{
    char c = chars[page][(int)(intptr_t)lv_event_get_user_data(e)];

    if (c != ' ')
        press(c);
}

static void on_key(lv_event_t *e)
{
    press((int)(intptr_t)lv_event_get_user_data(e));
}

static void on_page(lv_event_t *e)
{
    int to = (int)(intptr_t)lv_event_get_user_data(e);

    page = page == to ? SMALL : to;
    show_page();
}

static void on_show(lv_event_t *e)
{
    if (!is_open)
        return;
    in_sight = lv_event_get_code(e) == LV_EVENT_PRESSED;
    show();
}

/* a key with @name on it; its label into *@l */
static lv_obj_t *key(lv_obj_t *card, int x, int y, int w, int h, const char *name, lv_event_cb_t cb, int ud,
                     lv_obj_t **l)
{
    lv_obj_t *t = ui_box(card, x, y, w, h), *n;

    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    ui_tile_style(t, ud == '\n' ? UI_TILE_CYAN : UI_TILE_NORMAL);
    if (cb)
        lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, (void *)(intptr_t)ud);
    n = ui_text(t, &ui_font_bold_16, UI_FG, name);
    lv_obj_align(n, LV_ALIGN_CENTER, 0, 0);
    if (l)
        *l = n;
    return t;
}

void ui_secret_kbd_open(const char *title, const char *show_name, int max, void (*done)(const char *text))
{
    lv_obj_t *card, *box, *k;
    int y = TOP + 4 * GY;

    card = ui_popup_push(X, Y, W, H, title, closed);    /* one open already: closed, and wiped */
    popup = ui_popup_id();
    wipe();
    max_len = max > UI_SECRET_MAX ? UI_SECRET_MAX : max;
    page = SMALL;
    in_sight = 0;
    done_cb = done;
    is_open = 1;

    count = ui_text(card, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(count, LV_ALIGN_TOP_RIGHT, -LEFT, 10);
    box = ui_box(card, LEFT, FIELD_Y, FIELD_W, 28);
    ui_panel_style(box, 4, 0x0A0E14, 0x0A0E14, UI_EDGE);
    field = ui_text(box, &ui_font_bold_16, UI_AMBER, "");
    lv_obj_align(field, LV_ALIGN_LEFT_MID, 8, 0);
    k = key(card, LEFT + FIELD_W + 5, FIELD_Y - 2, SHOW_W, KH, show_name, 0, 0, 0);
    lv_obj_add_event_cb(k, on_show, LV_EVENT_PRESSED, 0);       /* held only */
    lv_obj_add_event_cb(k, on_show, LV_EVENT_RELEASED, 0);
    lv_obj_add_event_cb(k, on_show, LV_EVENT_PRESS_LOST, 0);

    for (int i = 0; i < KEYS; i++)
        keys[i] = key(card, LEFT + i % 10 * GX, TOP + i / 10 * GY, KW, KH, "", on_char, i, &names[i]);
    key(card, LEFT + 8 * GX, TOP + 3 * GY, GX + KW, KH, tr(STR_ENTRY_DEL), on_key, '\b', 0);
    shift = key(card, LEFT, y, GX + KW, KH, "", on_page, CAPITAL, &shift_name);
    key(card, LEFT + 2 * GX, y, GX + KW, KH, "", on_page, SIGNS, &signs_name);
    key(card, LEFT + 4 * GX, y, GX + KW, KH, tr(STR_ENTRY_SPACE), on_key, ' ', 0);
    key(card, LEFT + 6 * GX, y, GX + KW, KH, tr(STR_ENTRY_ENT), on_key, '\n', 0);
    ui_popup_place_return(LEFT + 8 * GX, y, GX + KW, KH);
    show_page();
    show();
}
