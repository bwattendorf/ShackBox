/* The repeater shift's keypad: see dup_ui.h */
#include <stdint.h>
#include "cp_tune.h"
#include "dup_ui.h"
#include "duplex.h"
#include "lang.h"
#include "lib.h"
#include "log.h"
#include "menu_ui.h"
#include "popup.h"
#include "theme.h"

#define DIGITS 5                        /* kHz: 10000 the most (duplex_offset_max) */

static const char keys[12] = { '1', '2', '3', '4', '5', '6', '7', '8', '9', 0, '0', 0 };
enum { K_DEL, K_CLEAR, K_DEFAULT, K_OK, K_CANCEL, K_N };
static const uint16_t side_names[K_N] = { STR_DTMF_DEL, STR_DTMF_CLEAR, STR_DUP_DEFAULT, STR_DTMF_OK, STR_DTMF_CANCEL };
/* the bands by the console's words (duplex.c) */
static const char *const band_words[DUP_BANDS] = {
    [DUP_BAND_10M] = "10m", [DUP_BAND_6M] = "6m", [DUP_BAND_2M] = "2m", [DUP_BAND_70CM] = "70cm",
};

static struct {
    lv_obj_t *pad, *value;
    int band, n;
    char edit[DIGITS + 1];
} d;

static void show(void)
{
    char t[48];

    format(t, sizeof t, "%s: %s kHz", duplex_band_name(d.band), d.n ? d.edit : "-");
    lv_label_set_text(d.value, t);
}

static void range_note(void)
{
    char t[64];

    format(t, sizeof t, tr(STR_DUP_RANGE), (unsigned long)(duplex_offset_max(d.band) / DUP_OFFSET_STEP));
    menu_ui_note(t);
}

int dup_ui_back(void)
{
    if (!d.pad)
        return 0;
    lv_obj_delete(d.pad);
    d.pad = 0;
    return 1;
}

void dup_ui_closed(void)
{
    d.pad = 0;                          /* deleted with the page */
}

/* @khz ("0": the default) kept; the keypad stays open when it was not */
static void keep(char *khz)
{
    char word[8], offset[] = "offset";
    char *argv[3] = { offset, word, khz };
    int r = DUP_CMD_REFUSED, n;

    format(word, sizeof word, "%s", band_words[d.band]);
    n = cp_tune_dup(3, argv, cp_tune_now(), &r);
    if (n) {
        menu_ui_note(n == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
        return;
    }
    if (r != DUP_CMD_SET) {
        range_note();
        return;
    }
    LOGI("Duplex Offset %s %lu kHz (SET > Function)", duplex_band_name(d.band),
         (unsigned long)(duplex_offset(d.band) / DUP_OFFSET_STEP));
    dup_ui_back();
}

static void on_digit(lv_event_t *e)
{
    char c = (char)(intptr_t)lv_event_get_user_data(e);

    if (d.n >= DIGITS) {
        range_note();
        return;
    }
    d.edit[d.n++] = c;
    d.edit[d.n] = 0;
    show();
}

static void on_side(lv_event_t *e)
{
    char def[] = "0";

    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case K_DEL:
        if (d.n)
            d.edit[--d.n] = 0;
        show();
        break;
    case K_CLEAR:
        d.n = 0;
        d.edit[0] = 0;
        show();
        break;
    case K_DEFAULT:
        keep(def);
        break;
    case K_OK:
        for (int i = 0; i < d.n; i++)
            if (d.edit[i] != '0') {     /* 0 is the default to the console: DEFAULT's key here */
                keep(d.edit);
                return;
            }
        range_note();
        break;
    default:
        dup_ui_back();
        break;
    }
}

static void key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name, const lv_font_t *font)
{
    lv_obj_t *k = ui_box(d.pad, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    lv_obj_center(ui_text(k, font, UI_FG, name));
}

void dup_ui_open(lv_obj_t *root, int top, uint32_t hz)
{
    int b = duplex_band(hz);

    if (d.pad)
        return;
    if (b < 0) {
        menu_ui_note(tr(STR_DUP_NO_BAND));
        return;
    }
    d.band = b;
    d.n = 0;
    d.edit[0] = 0;
    d.pad = ui_box(root, 0, top, LV_HOR_RES, LV_VER_RES - top);
    lv_obj_set_style_bg_opa(d.pad, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d.pad, ui_c(UI_BG0), 0);
    lv_obj_add_flag(d.pad, LV_OBJ_FLAG_CLICKABLE);      /* touches stop here */
    d.value = ui_text(d.pad, &ui_font_bold_18, UI_AMBER, "");
    lv_obj_set_pos(d.value, 10, 8);
    for (int i = 0; i < 12; i++) {
        char t[2] = { keys[i], 0 };

        if (keys[i])
            key(8 + i % 3 * 90, 36 + i / 3 * 48, 84, 42, on_digit, keys[i], t, &ui_font_bold_18);
    }
    for (int i = 0; i < K_N; i++)
        key(300, 4 + i * 45, 172, 40, on_side, i, tr_id(side_names[i]), &ui_font_bold_16);
    format(d.edit, sizeof d.edit, "%lu", (unsigned long)(duplex_offset(b) / DUP_OFFSET_STEP));
    d.n = (int)strlen(d.edit);
    show();
}
