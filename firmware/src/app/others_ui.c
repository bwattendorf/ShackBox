/* The OTHERS page (others_ui.h). Shown again once a second. */
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "dsp.h"
#include "errors.h"
#include "gps.h"
#include "lib.h"
#include "menu_ui.h"
#include "others.h"
#include "others_ui.h"
#include "radio_region.h"
#include "popup.h"
#include "remote.h"
#include "settings.h"
#include "theme.h"
#include "upd_run.h"
#include "lang.h"

#define RESET_CONFIRM_MS 5000           /* the second Reset touch must come within this */

#define LBL_X   14
#define VAL_X   110
#define ROW_H   20                      /* nine rows above the keys */
#define KEY_H   34
#define KEY_W   110

enum { R_APP, R_RADIO, R_REGION, R_DSP, R_FPGA, R_GPS, R_CARD, R_UP, R_MEM, R_N };

static struct {
    lv_obj_t *root;
    lv_obj_t *val[R_N];
    uint32_t shown;                     /* the uptime shown, seconds; ~0 none */
    TickType_t reset_at;                /* Reset touched once; 0 none */
    void (*exit)(void);
} o;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (o.exit)
        o.exit();
}

/* Clone: this radio's settings to the card, so SET > SD Card > Load copy
 * on another radio makes it a twin (settings_copy_save, as that page's
 * Save copy). Never keys, never changes the running radio. */
static void on_clone(lv_event_t *e)
{
    int r = settings_copy_save();

    (void)e;
    menu_ui_note(r ? error_name(r) : tr(STR_OTHERS_CLONE_DONE));
}

/* Reset: back to the fresh-install defaults, asked twice. The first touch
 * arms it and says what it erases; a second touch within RESET_CONFIRM_MS
 * does it. It never turns Transmit on (settings_reset forces it OFF). */
static void on_reset(lv_event_t *e)
{
    TickType_t now = xTaskGetTickCount();

    (void)e;
    if (o.reset_at && now - o.reset_at <= pdMS_TO_TICKS(RESET_CONFIRM_MS)) {
        o.reset_at = 0;
        settings_reset();
        menu_ui_note(tr(STR_OTHERS_RESET_DONE));
    } else {
        o.reset_at = now;
        menu_ui_note(tr(STR_OTHERS_RESET_ASK));
    }
}

/* a key; @cb 0: greyed, not touchable */
static lv_obj_t *key(int x, int y, int w, const char *name, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(o.root, x, y, w, KEY_H);

    ui_tile_style(k, cb ? UI_TILE_NORMAL : UI_TILE_OFF);
    if (cb) {
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    }
    if (*name) {
        lv_obj_t *l = ui_text(k, &ui_font_semi_12, cb ? UI_FG : UI_FAINT, name);

        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    return k;
}

void others_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[R_N] = {
        STR_OTHERS_OPEN705, STR_OTHERS_RADIO_FW, STR_OTHERS_REGION, STR_OTHERS_DSP, STR_OTHERS_FPGA, STR_OTHERS_GPS, STR_OTHERS_SD_CARD, STR_OTHERS_UPTIME, STR_OTHERS_MEMORY,
    };
    int h, ky;
    char t[48];

    lv_obj_update_layout(root);
    h = lv_obj_get_height(root);
    o.root = root;
    o.exit = exit;
    ky = h - KEY_H - 4;

    for (int i = 0; i < R_N; i++) {
        int y = top + 6 + i * ROW_H;
        lv_obj_t *l = ui_text(root, &ui_font_semi_14, UI_DIM, tr_id(names[i]));

        lv_obj_set_pos(l, LBL_X, y + 2);
        o.val[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(o.val[i], VAL_X, y + 2);
    }
    if (upd_run_seq())                  /* a release's number (SET > Online Update) */
        lv_snprintf(t, sizeof t, tr(STR_OTHERS_UPDATE_NO), (unsigned long)upd_run_seq());
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_OTHERS_TEST_BUILD));
    lv_label_set_text(o.val[R_APP], t);
    /* ShackBox runs from the card; which stock firmware is in the radio's
     * flash under it is not read yet */
    lv_label_set_text(o.val[R_RADIO], tr(STR_OTHERS_NOT_READ_YET));
    lv_obj_set_style_text_color(o.val[R_RADIO], ui_c(UI_FAINT), 0);

    key(10, ky, KEY_W, tr(STR_OTHERS_TOUCH_CAL_NOT_YET), 0);
    key(10 + KEY_W + 6, ky, KEY_W, tr(STR_OTHERS_CLONE), on_clone);
    key(10 + 2 * (KEY_W + 6), ky, KEY_W, tr(STR_OTHERS_RESET), on_reset);
    o.reset_at = 0;
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, ky, UI_POPUP_RETURN_W, "", on_return));
    o.shown = ~0u;
    others_ui_update();
}

void others_ui_closed(void)
{
    o.root = 0;
}

void others_ui_update(void)
{
    uint32_t secs = xTaskGetTickCount() / configTICK_RATE_HZ, v[6];
    char t[80], tag[3][9], info[sizeof card_info];
    struct settings s;

    if (!o.root || secs == o.shown)
        return;
    o.shown = secs;

    radio_region_line(t, sizeof t);     /* E or J (radio_region.h) */
    {   /* the destination code, for a photo to send us (#225): "region"'s two lines */
        const struct radio_region *r = radio_region_get();
        int n = (int)strlen(t);

        if (r->state && r->sub && r->ee_code_ok)
            format(t + n, (int)sizeof t - n, "  %02x %02x %02x / %02x %02x %02x %02x", r->sub_code[0], r->sub_code[1],
                   r->sub_code[2], r->ee_code[0], r->ee_code[1], r->ee_code[2], r->ee_code[3]);
    }
    lv_label_set_text(o.val[R_REGION], t);

    /* the SHARC's replies at its start (dsp.c, as the console's "dsp") */
    for (int i = 0; i < 6; i++)
        v[i] = dsp_status.ver[i];
    for (int i = 0; i < 3; i++)
        others_tag(v[2 * i], v[2 * i + 1], tag[i]);
    format(t, sizeof t, tr(STR_OTHERS_FROM_THE), tag[0], tag[2], dsp_from_sd ? tr(STR_OTHERS_CARD) : tr(STR_OTHERS_FLASH));
    lv_label_set_text(o.val[R_DSP], t);
    lv_label_set_text(o.val[R_FPGA], tag[1]);

    others_gps(t, sizeof t, &gps);
    lv_label_set_text(o.val[R_GPS], t);

    /* the remote task writes it: a copy, ended */
    memcpy(info, card_info, sizeof info);
    info[sizeof info - 1] = 0;
    settings_get(&s);
    if (ic705_dir)
        format(t, sizeof t, tr(STR_OTHERS_STARTED_TIMES), info, (unsigned long)s.starts);
    else
        format(t, sizeof t, "%s", info[0] ? info : tr(STR_OTHERS_NOT_OPEN));
    lv_label_set_text(o.val[R_CARD], t);

    others_uptime(t, sizeof t, secs);
    lv_label_set_text(o.val[R_UP], t);

    format(t, sizeof t, tr(STR_OTHERS_BYTES_OF_HEAP_FREE), (unsigned)xPortGetFreeHeapSize(),
           (unsigned long)uxTaskGetNumberOfTasks());
    lv_label_set_text(o.val[R_MEM], t);
}
