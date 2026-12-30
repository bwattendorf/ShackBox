/* The TONE CONTROL/TBW page: see tone_ui.h */
#include <stdint.h>
#include "lib.h"
#include "menu_ui.h"
#include "passband.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "tone_ui.h"
#include "lang.h"

#define LBL_X   14
#define VAL_X   150
#define ROW_H   34
#define KEY_H   28
#define GREY_H  24

/* stock's other items, and why they are not here */
static const uint16_t not_yet[][2] = {
    { STR_TONE_AM_FM_HPF_LPF, STR_TONE_NOT_YET_SSB_ONLY },
    { STR_TONE_TX_BANDWIDTH, STR_TONE_TBW_WHERE },  /* SSB TBW: SET > Voice Modes (voice_ui.c) */
};

enum { K_HPF_DOWN, K_HPF_UP, K_LPF_DOWN, K_LPF_UP };

static struct {
    lv_obj_t *root;
    lv_obj_t *hpf, *lpf, *now;
    void (*exit)(void);
    int hpf_shown, lpf_shown, mode_shown;
    uint32_t word_shown;
} t;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (t.exit)
        t.exit();
}

static void on_step(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int hpf = radio_ssb_hpf, lpf = radio_ssb_lpf;
    struct settings s;

    if (k == K_HPF_DOWN || k == K_HPF_UP)
        hpf = passband_hpf_step(hpf, lpf, k == K_HPF_UP ? 1 : -1);
    else
        lpf = passband_lpf_step(lpf, hpf, k == K_LPF_UP ? 1 : -1);
    if (hpf == radio_ssb_hpf && lpf == radio_ssb_lpf) {
        menu_ui_note(k == K_HPF_DOWN || k == K_HPF_UP ? tr(STR_TONE_HPF_AT_ITS_LIMIT) : tr(STR_TONE_LPF_AT_ITS_LIMIT));
        return;
    }
    radio_ssb_hpf = hpf;
    radio_ssb_lpf = lpf;
    radio_want_passband = 1;            /* radio_poll(): SSB's passband again */
    settings_get(&s);
    s.ssb_hpf = (uint8_t)(hpf / PASSBAND_STEP);
    s.ssb_lpf = (uint8_t)(lpf / PASSBAND_STEP);
    settings_set(&s);
}

static void on_filters(lv_event_t *e)
{
    (void)e;
    menu_ui_show(P_FILTERS);
}

static void on_txeq(lv_event_t *e)
{
    (void)e;
    menu_ui_show(P_TXEQ);
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(t.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static void label(int y, const char *name, uint32_t colour)
{
    lv_obj_set_pos(ui_text(t.root, &ui_font_semi_14, colour, name), LBL_X, y + 6);
}

/* a - / value / + row; the value's label */
static lv_obj_t *stepper(int y, const char *name, int down, int up)
{
    lv_obj_t *box, *v;

    label(y, name, UI_DIM);
    key(VAL_X, y, 48, KEY_H, on_step, down, "-");
    box = ui_box(t.root, VAL_X + 52, y, 90, KEY_H);
    v = ui_text(box, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(v);
    key(VAL_X + 146, y, 48, KEY_H, on_step, up, "+");
    return v;
}

void tone_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;

    t.root = root;
    t.exit = exit;
    t.hpf_shown = t.lpf_shown = t.mode_shown = -1;
    t.word_shown = 0xFFFFFFFFu;

    t.hpf = stepper(y, tr(STR_TONE_SSB_RX_HPF), K_HPF_DOWN, K_HPF_UP);
    y += ROW_H;
    t.lpf = stepper(y, tr(STR_TONE_SSB_RX_LPF), K_LPF_DOWN, K_LPF_UP);
    y += ROW_H;
    label(y, tr(STR_TONE_RX_BASS_TREBLE), UI_DIM);
    key(VAL_X, y, 194, KEY_H, on_filters, 0, tr(STR_FILTER_TITLE));
    y += ROW_H;
    label(y, tr(STR_TONE_TX_BASS_TREBLE), UI_DIM);
    key(VAL_X, y, 194, KEY_H, on_txeq, 0, tr(STR_TXEQ_TITLE));
    y += ROW_H;
    label(y, tr(STR_TONE_PASSBAND_NOW), UI_DIM);
    t.now = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(t.now, VAL_X, y + 6);
    y += 28;
    for (unsigned i = 0; i < sizeof not_yet / sizeof not_yet[0]; i++, y += GREY_H) {
        label(y, tr_id(not_yet[i][0]), UI_FAINT);
        lv_obj_set_pos(ui_text(root, &ui_font_semi_14, UI_FAINT, tr_id(not_yet[i][1])), VAL_X, y + 6);
    }
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    tone_ui_update();
}

static void show_hz(lv_obj_t *l, int hz)
{
    char s[16];

    if (hz)
        format(s, sizeof s, "%d Hz", hz);
    else
        format(s, sizeof s, tr(STR_TONE_OFF));
    lv_label_set_text(l, s);
}

void tone_ui_update(void)
{
    int hpf = radio_ssb_hpf, lpf = radio_ssb_lpf, mode = radio.mode, lo, hi;
    uint32_t w = radio_passband;
    char s[48];

    if (!t.root)
        return;
    if (hpf != t.hpf_shown) {
        t.hpf_shown = hpf;
        show_hz(t.hpf, hpf);
    }
    if (lpf != t.lpf_shown) {
        t.lpf_shown = lpf;
        show_hz(t.lpf, lpf);
    }
    if (w != t.word_shown || mode != t.mode_shown) {
        int ssb = mode == RADIO_LSB || mode == RADIO_USB;

        t.word_shown = w;
        t.mode_shown = mode;
        if (!radio.rx || !passband_edges(w, &lo, &hi))
            format(s, sizeof s, "--");
        else
            format(s, sizeof s, "%s%d .. %d Hz%s", ssb ? (mode == RADIO_LSB ? tr(STR_TONE_LSB) : tr(STR_TONE_USB)) : "",
                   lo, hi, ssb ? "" : tr(STR_TONE_NOT_SSB));
        lv_label_set_text(t.now, s);
    }
}

void tone_ui_closed(void)
{
    t.root = 0;
}
