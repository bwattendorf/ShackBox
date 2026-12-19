/* The DTMF page: see dtmf_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dtmf.h"
#include "dtmf_tx.h"
#include "dtmf_ui.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "sd_paths.h"
#include "tx_guard.h"
#include "gen_tx_text.h"
#include "lang.h"

#if DTMF_LEN + 1 != DTMF_TX_CODE
#error "dtmf_tx.h: a code as long as the memory's"
#endif

#define ROWS    (DTMF_N / 2)
#define CELL_W  184
#define CELL_H  20
#define CELL_DY 22
#define SIDE_X  390
#define PAD_W   384

static const char pad_keys[16] = { '1', '2', '3', 'A', '4', '5', '6', 'B', '7', '8', '9', 'C', '*', '0', '#', 'D' };
enum { K_DEL, K_CLEAR, K_OK, K_CANCEL };
static const uint16_t side_names[4] = { STR_DTMF_DEL, STR_DTMF_CLEAR, STR_DTMF_OK, STR_DTMF_CANCEL };

static struct {
    lv_obj_t *root;
    lv_obj_t *cell[DTMF_N], *code[DTMF_N], *speed, *pad, *pad_code, *send_l, *tx_l;
    void (*exit)(void);
    int top;                            /* under the title bar */
    int sel, sel_shown, speed_shown, tx_shown;
    uint32_t seq_shown;
    char edit[DTMF_LEN + 1];            /* the keypad's code */
    int edit_n;
} d;

static int speed_now(void)
{
    struct settings s;

    settings_get(&s);
    return s.dtmf_speed < DTMF_SPEEDS ? s.dtmf_speed : 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static void on_cell(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= 0 && i < DTMF_N)
        d.sel = i;
}

static void on_speed(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    s.dtmf_speed = (uint8_t)((speed_now() + 1) % DTMF_SPEEDS);
    settings_set(&s);
}

/* SEND: the picked channel's code, in FM, at the page's SPEED (dtmf_tx.h:
 * locked until its bench check; Transmit OFF and the rest refuse, the note
 * says why); again while it sends: stopped */
static void on_send(lv_event_t *e)
{
    char code[DTMF_LEN + 1];
    int why;

    (void)e;
    if (dtmf_tx_on_air()) {
        dtmf_tx_stop();
        return;
    }
    if (!dtmf_get(d.sel, code) || !code[0]) {
        menu_ui_note(tr(STR_DTMF_TX_EMPTY));
        return;
    }
    why = dtmf_tx_send(code, dtmf_speed_ms[speed_now()], 0, radio.hz, radio.mode);
    if (why != TXG_OK)
        menu_ui_note(why == TXG_LOCKED && dtmf_tx_locked() ? tr(STR_DTMF_SEND_TX_LOCKED)
                     : why == TXG_NO_MODE ? tr(STR_DTMF_TX_FM_ONLY) : gen_tx_why_tr(why));
}

static void pad_show_code(void)
{
    char t[48];

    format(t, sizeof t, tr(STR_DTMF_CH), d.sel + 1, d.edit_n ? d.edit : tr(STR_DTMF_EMPTY));
    lv_label_set_text(d.pad_code, t);
}

static void pad_close(void)
{
    if (d.pad)
        lv_obj_delete(d.pad);
    d.pad = 0;
}

static void on_pad(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i < 0 || i >= 16)
        return;
    if (d.edit_n >= DTMF_LEN) {
        menu_ui_note(tr(STR_DTMF_DTMF_THE_CODE_IS));
        return;
    }
    d.edit[d.edit_n++] = pad_keys[i];
    d.edit[d.edit_n] = 0;
    pad_show_code();
}

static void on_side(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case K_DEL:
        if (d.edit_n)
            d.edit[--d.edit_n] = 0;
        pad_show_code();
        break;
    case K_CLEAR:
        d.edit_n = 0;
        d.edit[0] = 0;
        pad_show_code();
        break;
    case K_OK:
        if (!dtmf_set(d.sel, d.edit))
            menu_ui_note(tr(STR_DTMF_DTMF_NOT_KEPT));
        pad_close();
        break;
    default:
        pad_close();
        break;
    }
}

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name,
                     const lv_font_t *font)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, font, UI_FG, name));
    return k;
}

static void on_edit(lv_event_t *e)
{
    (void)e;
    if (d.pad)
        return;
    d.edit_n = dtmf_get(d.sel, d.edit) ? (int)strlen(d.edit) : 0;
    d.pad = ui_box(d.root, 0, d.top, PAD_W, LV_VER_RES - 23 - d.top);
    lv_obj_set_style_bg_opa(d.pad, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d.pad, ui_c(UI_BG0), 0);
    lv_obj_add_flag(d.pad, LV_OBJ_FLAG_CLICKABLE);      /* touches stop here */
    d.pad_code = ui_text(d.pad, &ui_font_bold_18, UI_AMBER, "");
    lv_obj_set_pos(d.pad_code, 10, 6);
    for (int i = 0; i < 16; i++) {
        char t[2] = { pad_keys[i], 0 };

        key(d.pad, 8 + i % 4 * 66, 32 + i / 4 * 46, 60, 38, on_pad, i, t, &ui_font_bold_18);
    }
    for (int i = 0; i < 4; i++)
        key(d.pad, 280, 32 + i * 46, 96, 38, on_side, i, tr_id(side_names[i]), &ui_font_bold_16);
    pad_show_code();
}

int dtmf_ui_back(void)
{
    if (!d.pad)
        return 0;
    pad_close();
    return 1;
}

void dtmf_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k, *l;

    d.root = root;
    d.top = top;
    d.exit = exit;
    d.pad = 0;
    d.sel_shown = d.speed_shown = d.tx_shown = -1;
    d.seq_shown = 0;
    if (d.sel < 0 || d.sel >= DTMF_N)
        d.sel = 0;
    for (int i = 0; i < DTMF_N; i++) {
        lv_obj_t *b = ui_box(root, 4 + i / ROWS * (CELL_W + 4), top + 4 + i % ROWS * CELL_DY, CELL_W, CELL_H);
        char t[4];

        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_cell, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d.cell[i] = b;
        format(t, sizeof t, "%d", i + 1);
        l = ui_text(b, &ui_font_semi_14, UI_DIM, t);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
        d.code[i] = ui_text(b, &ui_font_semi_14, UI_FG, "");
        lv_obj_align(d.code[i], LV_ALIGN_LEFT_MID, 30, 0);
    }
    key(root, SIDE_X, top + 4, 82, 40, on_edit, 0, tr(STR_DTMF_EDIT), &ui_font_bold_16);
    k = key(root, SIDE_X, top + 50, 82, 40, on_speed, 0, 0, 0);
    d.speed = ui_text(k, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(d.speed);
    k = key(root, SIDE_X, top + 96, 82, 40, on_send, 0, 0, 0);     /* SEND (STOP while it sends) */
    d.send_l = ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_DTMF_SEND));
    lv_obj_center(d.send_l);
    d.tx_l = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_set_pos(d.tx_l, 8, top + 4 + ROWS * CELL_DY + 2);
    {
        char path[40], t[96];

        sdp_file_path(SDF_DTMF, path, sizeof path);
        lv_snprintf(t, sizeof t, tr(STR_DTMF_NO_DECODER_KEPT_IN), path);
        l = ui_text(root, &ui_font_semi_12, UI_FAINT, t);
    }
    lv_obj_set_pos(l, 8, top + 4 + ROWS * CELL_DY + 18);

    ui_return_icon(key(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0, 0));
    dtmf_ui_update();
}

void dtmf_ui_update(void)
{
    char t[DTMF_LEN + 1];
    int sp;

    dtmf_tx_poll();                     /* the code's transmission ended when it is out */
    if (!d.root)
        return;
    sp = dtmf_tx_on_air() ? 2 : dtmf_tx_locked() ? 0 : 1;
    if (sp != d.tx_shown) {
        d.tx_shown = sp;
        lv_label_set_text(d.tx_l, sp == 2 ? tr(STR_DTMF_TX_SENDING) : sp ? tr(STR_DTMF_TX_FM_NOTE)
                                                                : tr(STR_DTMF_SEND_TX_LOCKED_BENCH));
        lv_label_set_text(d.send_l, sp == 2 ? tr(STR_DTMF_TX_STOP) : tr(STR_DTMF_SEND));
        lv_obj_center(d.send_l);
    }
    sp = speed_now();
    if (sp != d.speed_shown) {
        char s[24];

        d.speed_shown = sp;
        format(s, sizeof s, tr(STR_DTMF_SPEED_MS), dtmf_speed_ms[sp]);
        lv_label_set_text(d.speed, s);
        lv_obj_set_style_text_align(d.speed, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (d.sel != d.sel_shown) {
        d.sel_shown = d.sel;
        for (int i = 0; i < DTMF_N; i++)
            ui_tile_style(d.cell[i], i == d.sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    if (d.seq_shown != dtmf_seq()) {
        d.seq_shown = dtmf_seq();
        for (int i = 0; i < DTMF_N; i++) {
            dtmf_get(i, t);
            lv_label_set_text(d.code[i], t[0] ? t : "-");
            lv_obj_set_style_text_color(d.code[i], ui_c(t[0] ? UI_FG : UI_FAINT), 0);
        }
    }
}

void dtmf_ui_closed(void)
{
    dtmf_tx_stop();                     /* nobody left to end it: now */
    d.root = 0;
    d.pad = 0;                          /* deleted with the page */
}
