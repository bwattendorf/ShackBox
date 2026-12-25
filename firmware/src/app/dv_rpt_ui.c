/* The DV REPEATER MONITOR page: see dv_rpt_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cp_tune.h"
#include "dv_rpt_ui.h"
#include "dv_set.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"

#define LBL_X   14
#define VAL_X   110

static const uint16_t shift_names[DV_RPT_SHIFTS] = { STR_DVRPT_600K, STR_DVRPT_600K_2, STR_DVRPT_1_6M, STR_DVRPT_1_6M_2, STR_DVRPT_5M, STR_DVRPT_5M_2 };

static struct {
    lv_obj_t *root;
    lv_obj_t *k_shift[DV_RPT_SHIFTS], *out, *in, *listen, *listen_text, *state;
    void (*exit)(void);
    int shift_shown, listen_shown;
    uint32_t out_shown, in_shown;
    int listening;                      /* the receiver on the input */
    uint32_t out_hz;                    /* ... and the output to go back to */
    int out_mode;
    uint16_t cp_from;                   /* the code plug channel it was on (cp_tune.h) */
} d;

static int shift_now(void)
{
    struct settings s;

    settings_get(&s);
    return s.dv_rpt_shift < DV_RPT_SHIFTS ? s.dv_rpt_shift : 0;
}

static uint32_t tuned(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

/* the mode it is in, or is about to be */
static int tuned_mode(void)
{
    return radio_want_mode >= 0 ? radio_want_mode : radio.mode;
}

static void freq_text(char *t, int size, uint32_t hz)
{
    if (!hz)
        format(t, size, "-");
    else
        format(t, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
               (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
}

/* the receiver to the input of @out with the shift now: 1, or 0 and a note */
static int to_input(uint32_t out)
{
    uint32_t in = dv_rpt_input(out, shift_now());

    if (!in || !radio_can_tune(in)) {
        menu_ui_note(tr(STR_DVRPT_INPUT_CAN_T_TUNE));
        return 0;
    }
    radio_request(in, tuned_mode());    /* asked for: off a code plug channel "none" is the VFO's own */
    return 1;
}

static void back(void)
{
    if (d.listening && d.out_hz && !cp_tune_home(d.cp_from, d.out_hz, d.out_mode))
        radio_request(d.out_hz, -1);
    d.listening = 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static void on_shift(lv_event_t *e)
{
    struct settings s;

    settings_get(&s);
    s.dv_rpt_shift = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set(&s);
    if (d.listening && !to_input(d.out_hz))
        back();
}

static void on_listen(lv_event_t *e)
{
    uint32_t out = tuned();
    uint16_t from;
    int mode;

    (void)e;
    if (d.listening) {
        back();
        return;
    }
    if (!out) {
        menu_ui_note(tr(STR_DVRPT_LISTEN_NO_FREQUENCY_YET));
        return;
    }
    from = cp_tune_from();              /* before it is left */
    mode = tuned_mode();
    if (to_input(out)) {
        d.cp_from = from;
        d.out_mode = mode;
        d.out_hz = out;
        d.listening = 1;
    }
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

void dv_rpt_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;

    d.root = root;
    d.exit = exit;
    d.shift_shown = d.listen_shown = -1;
    d.out_shown = d.in_shown = ~0u;
    d.listening = 0;
    d.out_hz = 0;

    label(LBL_X, y + 6, &ui_font_semi_14, UI_DIM, tr(STR_DVRPT_INPUT_SHIFT));
    for (int i = 0; i < DV_RPT_SHIFTS; i++)
        d.k_shift[i] = key(VAL_X + i * 60, y, 56, 28, on_shift, i, tr_id(shift_names[i]));
    y += 38;
    label(LBL_X, y + 2, &ui_font_semi_14, UI_DIM, tr(STR_DVRPT_OUTPUT));
    d.out = label(VAL_X, y, &ui_font_bold_18, UI_FG, "");
    y += 26;
    label(LBL_X, y + 2, &ui_font_semi_14, UI_DIM, tr(STR_DVRPT_INPUT));
    d.in = label(VAL_X, y, &ui_font_bold_18, UI_FG, "");
    y += 30;
    d.listen = key(VAL_X, y, 200, 40, on_listen, 0, 0);
    d.listen_text = ui_text(d.listen, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(d.listen_text);
    y += 48;
    d.state = label(LBL_X, y, &ui_font_semi_14, UI_DIM, "");
    y += 24;
    label(LBL_X, y, &ui_font_semi_12, UI_FAINT, tr(STR_DVRPT_RECEIVE_ONLY_THE_SHIFT));
    label(LBL_X, y + 15, &ui_font_semi_12, UI_FAINT, tr(STR_DVRPT_LEAVING_THE_PAGE_TUNES));

    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    dv_rpt_ui_update();
}

static void pick_style(lv_obj_t *k, int on)
{
    lv_obj_set_style_bg_color(k, ui_c(on ? UI_SELECT : UI_UNSEL), 0);
}

void dv_rpt_ui_update(void)
{
    int shift;
    uint32_t out, in;
    char t[32];

    if (!d.root)
        return;
    shift = shift_now();
    out = d.listening ? d.out_hz : tuned();
    in = dv_rpt_input(out, shift);
    if (shift != d.shift_shown) {
        d.shift_shown = shift;
        for (int i = 0; i < DV_RPT_SHIFTS; i++)
            pick_style(d.k_shift[i], i == shift);
    }
    if (out != d.out_shown) {
        d.out_shown = out;
        freq_text(t, sizeof t, out);
        lv_label_set_text(d.out, t);
    }
    if (in != d.in_shown) {
        d.in_shown = in;
        freq_text(t, sizeof t, in);
        lv_label_set_text(d.in, t);
        lv_obj_set_style_text_color(d.in, ui_c(in && radio_can_tune(in) ? UI_FG : UI_FAINT), 0);
    }
    if (d.listening != d.listen_shown) {
        d.listen_shown = d.listening;
        lv_label_set_text(d.listen_text, d.listening ? tr(STR_DVRPT_BACK_TO_OUTPUT) : tr(STR_DVRPT_LISTEN_INPUT));
        ui_tile_style(d.listen, d.listening ? UI_TILE_AMBER : UI_TILE_NORMAL);
        lv_label_set_text(d.state, d.listening ? tr(STR_DVRPT_RECEIVING_ON_THE_INPUT) : tr(STR_DVRPT_RECEIVING_ON_THE_OUTPUT));
        lv_obj_set_style_text_color(d.state, ui_c(d.listening ? UI_AMBER : UI_DIM), 0);
    }
}

void dv_rpt_ui_closed(void)
{
    back();
    d.root = 0;
}
