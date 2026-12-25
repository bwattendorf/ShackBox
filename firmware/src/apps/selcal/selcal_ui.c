/* SELCAL page: see selcal_ui.h */
#include "kit_radio.h"
#include "kit_page.h"
#include "lang.h"
#include "popup.h"
#include "selcal_rx.h"
#include "selcal_ui.h"
#include "theme.h"

#define TEXT_X   10
#define HEARD_SHOW 6                    /* rows of the heard list on the screen */
#define KEY_W    88
#define KEY_H    UI_POPUP_RETURN_H
#define KEY_GAP  6
#define KEY_EXIT_X  (LV_HOR_RES - 10 - KEY_W)
#define KEY_CLEAR_X (KEY_EXIT_X - KEY_GAP - KEY_W)
#define KEY_TONES_X (KEY_CLEAR_X - KEY_GAP - KEY_W)

static struct {
    lv_obj_t *freq, *alert, *tones, *counts, *heard_head, *rows[HEARD_SHOW], *note;
    void (*exit)(void);
    uint32_t alert_seen;
    int shown_tones;
} u;

static void on_tones(lv_event_t *e)
{
    struct selcal_rx_status s;

    (void)e;
    selcal_rx_status(&s);
    selcal_rx_set_tones(s.tones == 16 ? 32 : 16);
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    selcal_rx_clear();
}

static void on_exit(lv_event_t *e)
{
    (void)e;
    u.exit();
}

/* a grey key with a centred label at @x on the key row, calling @cb */
static void key(lv_obj_t *root, int x, const char *label, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(root, x, UI_PAGE_RETURN_Y, KEY_W, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, label));
}

void selcal_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k;

    u.exit = exit;
    u.alert_seen = 0;
    u.shown_tones = 0;

    u.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(u.freq, TEXT_X, top + 8);
    u.alert = ui_text(root, &ui_font_semi_14, UI_AMBER, "");
    lv_obj_set_pos(u.alert, TEXT_X, top + 30);
    u.tones = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(u.tones, 240, top + 30);
    u.counts = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(u.counts, TEXT_X, top + 50);

    u.heard_head = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_SELCAL_HEARD));
    lv_obj_set_pos(u.heard_head, TEXT_X, top + 72);
    for (int i = 0; i < HEARD_SHOW; i++) {
        u.rows[i] = ui_text(root, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.rows[i], TEXT_X + (i % 3) * 150, top + 90 + (i / 3) * 22);
    }

    u.note = ui_text(root, &ui_font_semi_12, UI_AMBER, tr(STR_SELCAL_NOTE));
    lv_obj_set_width(u.note, LV_HOR_RES - 2 * TEXT_X);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(u.note, TEXT_X, top + 136);

    key(root, KEY_TONES_X, tr(STR_SELCAL_KEY_TONES), on_tones);
    key(root, KEY_CLEAR_X, tr(STR_SELCAL_KEY_CLEAR), on_clear);
    k = ui_box(root, KEY_EXIT_X, UI_PAGE_RETURN_Y, KEY_W, KEY_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_exit, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
}

void selcal_ui_update(void)
{
    struct selcal_rx_status s;
    struct kit_rx rx;
    struct selcal_heard h;
    char t[96];

    selcal_rx_status(&s);
    kit_rx_get(KIT_RX_MAIN, &rx);

    lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu MHz  %s", (unsigned long)(rx.hz / 1000000u),
                (unsigned long)(rx.hz / 1000u % 1000u), (unsigned long)(rx.hz % 1000u / 10u), kit_mode_name(rx.mode));
    lv_label_set_text(u.freq, t);

    if (s.run < 0) {
        lv_label_set_text(u.alert, tr(STR_SELCAL_NO_AUDIO));
    } else {
        lv_snprintf(t, sizeof t, "%s: %s", tr(STR_SELCAL_ALERT), s.have_target ? s.target : tr(STR_SELCAL_NONE_SET));
        lv_label_set_text(u.alert, t);
    }

    if (s.tones != u.shown_tones) {
        u.shown_tones = s.tones;
        lv_snprintf(t, sizeof t, "%s: %d", tr(STR_SELCAL_TONES), s.tones);
        lv_label_set_text(u.tones, t);
    }

    lv_snprintf(t, sizeof t, tr(STR_SELCAL_COUNTS), (unsigned long)s.counts.pulses, (unsigned long)s.counts.codes,
                (unsigned long)s.counts.targets);
    lv_label_set_text(u.counts, t);

    for (int i = 0; i < HEARD_SHOW; i++) {
        if (selcal_rx_get(i, &h)) {
            lv_snprintf(t, sizeof t, "%s%s", h.is_target ? "! " : "", h.code);
            lv_label_set_text(u.rows[i], t);
            lv_obj_set_style_text_color(u.rows[i], ui_c(h.is_target ? UI_AMBER : UI_FG), 0);
        } else {
            lv_label_set_text(u.rows[i], i == 0 ? tr(STR_SELCAL_NONE) : "");
            lv_obj_set_style_text_color(u.rows[i], ui_c(UI_DIM), 0);
        }
    }

    if (s.alert_seq != u.alert_seen) {
        u.alert_seen = s.alert_seq;
        if (s.last_target[0]) {
            lv_snprintf(t, sizeof t, tr(STR_SELCAL_ALERT_FOR), s.last_target);
            kit_note_in(t, UI_GREEN);
        }
    }
}

void selcal_ui_closed(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);       /* stop the feed at once; the task ends in leaving() */
}
