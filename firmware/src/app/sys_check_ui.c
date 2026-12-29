/* SET > System Check: see sys_check_ui.h */
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "battery_est.h"
#include "bug_card.h"
#include "card_boot.h"
#include "charger.h"
#include "dsp.h"
#include "errors.h"
#include "gps.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "radio.h"
#include "scope_rx.h"
#include "sd_paths.h"
#include "sd.h"
#include "remote.h"
#include "sys_check.h"
#include "sys_check_ui.h"
#include "theme.h"

#define ROW_H  21
#define KEY_H  34
#define KEY_W  130
#define TEXT_X 150

static const uint16_t names[SC_N] = { STR_SYS_CARD, STR_SYS_FLASH, STR_SYS_FPGA, STR_SYS_DSP, STR_SYS_CODEC,
                                      STR_SYS_RX, STR_SYS_BATTERY, STR_SYS_GPS };
static struct {
    lv_obj_t *root, *text[SC_N], *mark[SC_N], *note, *bug;
    uint32_t at;
    int asked;                          /* BUG REPORT touched on this visit */
    void (*exit)(void);
} c;

void sys_check_now(struct sys_check_row row[SC_N])
{
    static uint32_t words, words_at;
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS, w = scope_stats.words;
    struct sys_check_in in;

    memset(&in, 0, sizeof in);
    in.up_ms = now;
    in.card_open = ic705_dir != 0;
    in.card_present = in.card_open || sd_card_present();
    in.card_info = card_info;
    in.card_bad = card_boot_bad;
    for (int i = 0; i < 3; i++) {
        in.dsp_state[i] = dsp_status.state[i];
        in.dsp_line[i] = dsp_status.line[i];
    }
    in.dsp_ours = dsp_from_sd;
    in.codec = radio_codec_answer(&in.codec_word);
    if (w != words)
        words = w, words_at = now;
    in.rx_words = w;
    in.rx_quiet_ms = now - words_at;
    in.tx = radio_tx.on;
    in.charger_ok = charger.ok;
    in.no_battery = charger_no_battery();
    in.percent = charger_percent();
    in.vbat_mv = charger.vbat_mv;
    in.r_mohm = battery_est_r_mohm();
    in.gps_on = gps.on;
    in.gps_answering = gps.answering;
    in.gps_fix = gps.fix;
    in.gps_sats = gps.sats;
    sys_check_rows(&in, row);
}

const char *sys_check_start_note(uint32_t now_ms)
{
    static int done;
    static char note[160];
    struct sys_check_row row[SC_N];
    int first;

    if (done || now_ms < SC_START_MS + 2000)
        return 0;
    done = 1;
    sys_check_now(row);
    if (row[SC_CARD].state == SC_BAD && card_boot_bad)
        row[SC_CARD].state = SC_NOTE;   /* card_boot.h said it already */
    if (!sys_check_bad(row, &first))
        return 0;
    format(note, sizeof note, tr(STR_SYS_START_NOTE), tr_id(names[first]), row[first].text);
    return note;
}

static void on_key(lv_event_t *e)
{
    if ((intptr_t)lv_event_get_user_data(e)) {
        if (c.exit)
            c.exit();
        return;
    }
    if (bug_card_state(0) == BUG_BUSY)
        return;
    c.asked = 1;
    bug_card_ask();
    c.at = 0;
    sys_check_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int id, const char *name)
{
    lv_obj_t *k = ui_box(c.root, x, y, w, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    else
        ui_return_icon(k);
    return k;
}

void sys_check_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int ky;

    lv_obj_update_layout(root);
    ky = lv_obj_get_height(root) - KEY_H - 4;
    c.root = root;
    c.exit = exit;
    c.asked = 0;
    c.at = 0;
    for (int i = 0; i < SC_N; i++) {
        int y = top + 4 + i * ROW_H;

        c.mark[i] = ui_box(root, 10, y + 5, 8, 8);
        lv_obj_set_style_radius(c.mark[i], 4, 0);
        lv_obj_set_style_bg_opa(c.mark[i], LV_OPA_COVER, 0);
        lv_obj_set_pos(ui_text(root, &ui_font_semi_14, UI_DIM, tr_id(names[i])), 26, y);
        c.text[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(c.text[i], TEXT_X, y);
        lv_obj_set_width(c.text[i], LV_HOR_RES - TEXT_X - 6);
        lv_label_set_long_mode(c.text[i], LV_LABEL_LONG_CLIP);
    }
    c.bug = key(10, ky, KEY_W, 0, tr(STR_SD_BUG_REPORT));
    key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, ky, UI_POPUP_RETURN_W, 1, 0);
    c.note = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(c.note, 10 + KEY_W + 8, ky - 10);     /* three lines: where the report is */
    lv_obj_set_width(c.note, LV_HOR_RES - 10 - UI_POPUP_RETURN_W - 8 - (10 + KEY_W + 8));
    lv_label_set_long_mode(c.note, LV_LABEL_LONG_WRAP);
    sys_check_ui_update();
}

void sys_check_ui_closed(void)
{
    c.root = 0;
}

void sys_check_ui_update(void)
{
    static const int colour[] = { UIR_FAINT, UIR_GREEN, UIR_AMBER, UIR_RED };
    struct sys_check_row row[SC_N];
    uint32_t now = lv_tick_get(), col;
    int n, first, r, st;
    char t[128];

    if (!c.root || (c.at && now - c.at < 1000))
        return;
    c.at = now | 1;
    sys_check_now(row);
    for (int i = 0; i < SC_N; i++) {
        lv_obj_set_style_bg_color(c.mark[i], ui_c(ui_th[colour[row[i].state]]), 0);
        lv_label_set_text(c.text[i], row[i].text);
        lv_obj_set_style_text_color(c.text[i], ui_c(row[i].state == SC_WAIT ? UI_DIM : UI_FG), 0);
    }
    n = sys_check_bad(row, &first);
    st = bug_card_state(&r);
    if (c.asked && st == BUG_BUSY) {
        format(t, sizeof t, "%s", tr(STR_SD_BUG_WRITING));
        col = UI_AMBER;
    } else if (c.asked && st == BUG_DONE) {
        format(t, sizeof t, tr(STR_SD_BUG_SAVED), SDP_NEW_PATH "\\" SDP_D_BUGS "\\" SDP_BUG_FILE);
        col = UI_GREEN;
    } else if (c.asked && st == BUG_FAILED) {
        format(t, sizeof t, tr(STR_SD_BUG_NOT_SAVED), error_name(r));
        col = UI_RED;
    } else if (n) {
        format(t, sizeof t, tr(STR_SYS_PROBLEMS), n);
        col = UI_RED;
    } else {
        format(t, sizeof t, "%s", tr(STR_SYS_ALL_WELL));
        col = UI_DIM;
    }
    lv_label_set_text(c.note, t);
    lv_obj_set_style_text_color(c.note, ui_c(col), 0);
}
