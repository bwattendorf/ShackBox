/* The FILTERS page: see filter_ui.h */
#include <stdint.h>
#include "dsp.h"
#include "filter_ui.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "rx_filter.h"
#include "settings.h"
#include "theme.h"
#include "voice_set.h"

#define LBL_X  12
#define ON_X   116
#define DN_X   188
#define VAL_X  240
#define UP_X   332
#define W_X    388
#define ROW_H  34
#define KEY_H  30

enum { R_NR, R_ANF, R_NOTCH, R_PEAK, R_BASS, R_TREBLE, ROWS };
enum { K_ON, K_DN, K_UP, K_W, KINDS };

static struct {
    lv_obj_t *root, *name[ROWS], *key[ROWS][KINDS], *txt[ROWS][KINDS], *val[ROWS];
    void (*exit)(void);
    uint32_t shown;                     /* what the page shows, hashed; 0 nothing yet */
} t;

static int row_ok(int r)
{
    int m = radio.mode;

    if (!radio.rx || !dsp_from_sd)
        return 0;                       /* our DSP program's, all of them */
    switch (r) {
    case R_NR:    return radio_func_ok(RADIO_FUNC_NR, m);
    case R_ANF:   return radio_func_ok(RADIO_FUNC_NOTCH, m);
    case R_NOTCH: return rx_filter_notch_ok(m);
    case R_PEAK:  return rx_filter_peak_ok(m);
    default:      return 1;
    }
}

struct touch { int row, kind; };

static int step(struct settings *s, void *arg)
{
    const struct touch *k = arg;
    int by = k->kind == K_UP ? 1 : -1;
    struct rx_filter f;

    rx_filter_get(s, &f);
    if (k->row == R_NOTCH) {
        if (k->kind == K_ON)
            f.notch = !f.notch;
        else if (k->kind == K_W)
            f.notch_w = rx_filter_next_width(f.notch_w);
        else
            f.notch_hz += by * RXF_HZ_STEP;
    } else if (k->row == R_PEAK) {
        if (k->kind == K_ON)
            f.peak = !f.peak;
        else
            f.peak_w = rx_filter_next_width(f.peak_w);
    } else if (k->kind == K_W) {
        f.bass = f.treble = 0;
    } else if (k->row == R_BASS) {
        f.bass += by;
    } else {
        f.treble += by;
    }
    rx_filter_put(s, &f);
    return 1;
}

static void on_key(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    struct touch k = { id / KINDS, id % KINDS };

    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED_REPEAT && k.kind != K_DN && k.kind != K_UP)
        return;
    if (!row_ok(k.row)) {
        menu_ui_note(tr(STR_FILTER_NOT_HERE));
        return;
    }
    if (k.row == R_NR && k.kind == K_ON) {
        radio_want_nr = !radio.nr;
    } else if (k.row == R_NR) {
        struct settings s;
        int l;

        settings_get(&s);
        l = voice_set_nr_level(&s) + (k.kind == K_UP ? 1 : -1);
        if (l >= 0 && l <= 15)
            voice_set_req = VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, l);
    } else if (k.row == R_ANF) {
        radio_want_notch = !radio.notch;
    } else {
        settings_update(step, &k);      /* voice_radio.c sends the DSP its words */
    }
    filter_ui_update();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (t.exit)
        t.exit();
}

static void key(int r, int kind, int x, int y, int w, const char *name)
{
    lv_obj_t *k = ui_box(t.root, x, y, w, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)(r * KINDS + kind));
    lv_obj_add_event_cb(k, on_key, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)(r * KINDS + kind));
    t.key[r][kind] = k;
    t.txt[r][kind] = ui_text(k, &ui_font_semi_14, UI_FG, name);
    lv_obj_center(t.txt[r][kind]);
}

void filter_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[ROWS] = { STR_RADIO_NR, STR_FILTER_AUTO_NOTCH, STR_RADIO_NOTCH,
                                          STR_FILTER_CW_PEAK, STR_FILTER_BASS, STR_FILTER_TREBLE };
    lv_obj_t *k;

    memset(&t, 0, sizeof t);
    t.root = root;
    t.exit = exit;
    for (int r = 0; r < ROWS; r++) {
        int y = top + 6 + r * ROW_H;

        t.name[r] = ui_text(root, &ui_font_semi_14, UI_FG, tr_id(names[r]));
        lv_obj_set_pos(t.name[r], LBL_X, y + 7);
        if (r < R_BASS)
            key(r, K_ON, ON_X, y, 64, "");
        if (r != R_ANF && r != R_PEAK) {
            lv_obj_t *box = ui_box(root, VAL_X, y, 88, KEY_H);

            key(r, K_DN, DN_X, y, 48, "-");
            key(r, K_UP, UP_X, y, 48, "+");
            t.val[r] = ui_text(box, &ui_font_bold_16, UI_FG, "");
            lv_obj_center(t.val[r]);
        }
        if (r == R_NOTCH || r == R_PEAK)
            key(r, K_W, W_X, y, 80, "");
    }
    key(R_BASS, K_W, W_X, top + 6 + R_BASS * ROW_H, 80, tr(STR_FILTER_FLAT));
    k = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
               UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    filter_ui_update();
}

static void onoff(int r, int on, int ok)
{
    lv_label_set_text(t.txt[r][K_ON], on ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF));
    ui_tile_style(t.key[r][K_ON], !ok ? UI_TILE_OFF : on ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

static const char *width_name(int w)
{
    return w == RXF_WIDE ? "WIDE" : w == RXF_NAR ? "NAR" : "MID";
}

void filter_ui_update(void)
{
    static const uint8_t peak_hz[3] = { 32, 16, 8 };
    struct settings s;
    struct rx_filter f;
    uint32_t now = 1;
    char v[16];
    int level;

    if (!t.root)
        return;
    settings_get(&s);
    rx_filter_get(&s, &f);
    level = voice_set_nr_level(&s);
    for (int r = 0; r < ROWS; r++)
        now = now * 2 + (uint32_t)row_ok(r);
    now = now * 31 + s.rxf_notch;
    now = now * 257 + s.rxf_flags;
    now = now * 257 + s.rxf_tone;
    now = now * 64 + (uint32_t)(level * 4 + (radio.nr ? 2 : 0) + (radio.notch ? 1 : 0));
    if (now == t.shown)
        return;
    t.shown = now;
    onoff(R_NR, radio.nr, row_ok(R_NR));
    onoff(R_ANF, radio.notch, row_ok(R_ANF));
    onoff(R_NOTCH, f.notch, row_ok(R_NOTCH));
    onoff(R_PEAK, f.peak, row_ok(R_PEAK));
    format(v, sizeof v, "%d", level);
    lv_label_set_text(t.val[R_NR], v);
    format(v, sizeof v, "%d Hz", f.notch_hz);
    lv_label_set_text(t.val[R_NOTCH], v);
    format(v, sizeof v, "%s%d", f.bass > 0 ? "+" : "", f.bass);
    lv_label_set_text(t.val[R_BASS], v);
    format(v, sizeof v, "%s%d", f.treble > 0 ? "+" : "", f.treble);
    lv_label_set_text(t.val[R_TREBLE], v);
    lv_label_set_text(t.txt[R_NOTCH][K_W], width_name(f.notch_w));
    format(v, sizeof v, "%d Hz", peak_hz[f.peak_w] * 10);
    lv_label_set_text(t.txt[R_PEAK][K_W], v);
    for (int r = 0; r < ROWS; r++) {
        lv_color_t c = ui_c(row_ok(r) ? UI_FG : UI_FAINT);

        lv_obj_set_style_text_color(t.name[r], c, 0);
        if (t.val[r])
            lv_obj_set_style_text_color(t.val[r], c, 0);
        for (int k = 0; k < KINDS; k++)
            if (t.txt[r][k])
                lv_obj_set_style_text_color(t.txt[r][k], c, 0);
    }
}

void filter_ui_closed(void)
{
    t.root = 0;
}
