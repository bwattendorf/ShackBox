/* Picture alert on the screen: see pic_alert_ui.h */
#include "FreeRTOS.h"
#include "task.h"
#include "alert_tone.h"
#include "call_alert.h"
#include "lang.h"
#include "menu_ui.h"
#include "pic.h"
#include "pic_alert.h"
#include "pic_alert_ui.h"
#include "pic_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "tx_guard.h"
#include "voc_cmd.h"

#define BOX_W  92                       /* right of the frequency, above the scope */
#define BOX_H  114
#define MARK_X 312                      /* after the stereo icon (ui/status_bar.c) ... */
#define MARK_X2 130                     /* ... "TEST FPGA" is there: after the power source */

static struct pa_state st;

static struct {
    lv_obj_t *root, *image, *who, *percent;
    lv_image_dsc_t dsc;
    unsigned seq;
    int shut;                           /* touched: not deleted under its own handler */
} box;
static lv_obj_t *mark;

static void set(lv_obj_t *l, const char *t)
{
    if (lv_strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void on_open(lv_event_t *e)
{
    (void)e;
    menu_ui_ask(P_PIC, 0);
}

static void on_shut(lv_event_t *e)
{
    (void)e;
    pa_shut(&st);
}

static void on_deleted(lv_event_t *e)   /* also with the screen, a new layout's */
{
    (void)e;
    lv_image_cache_drop(&box.dsc);
    box.root = 0;
}

static void box_open(lv_obj_t *screen)
{
    lv_obj_t *b = box.root = ui_box(screen, LV_HOR_RES - BOX_W - 2, 25, BOX_W, BOX_H), *x;

    ui_panel_style(b, 6, UI_PANEL, UI_PANEL_HI, UI_CYAN);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_open, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(b, on_deleted, LV_EVENT_DELETE, 0);
    lv_memzero(&box.dsc, sizeof box.dsc);
    box.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    box.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    box.dsc.header.w = PIC_SMALL_W;
    box.dsc.header.h = PIC_SMALL_H;
    box.dsc.header.stride = PIC_SMALL_W * 2;
    box.dsc.data_size = PIC_SMALL_W * PIC_SMALL_H * 2;
    box.dsc.data = (const uint8_t *)pic_small();
    box.image = lv_image_create(b);
    lv_image_set_src(box.image, &box.dsc);
    lv_obj_align(box.image, LV_ALIGN_TOP_MID, 0, 5);
    box.who = ui_text(b, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(box.who, 7, 67);
    lv_obj_set_size(box.who, BOX_W - 12, lv_font_get_line_height(&ui_font_semi_14));
    lv_label_set_long_mode(box.who, LV_LABEL_LONG_CLIP);
    box.percent = ui_text(b, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(box.percent, 7, 88);
    x = ui_box(b, BOX_W - 34, 84, 30, 26);
    ui_tile_style(x, UI_TILE_NORMAL);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(x, 4);
    lv_obj_add_event_cb(x, on_shut, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(x, &ui_font_bold_16, UI_FG, "x"));
}

static void box_draw(const struct pic_status *s)
{
    char t[12];

    if (box.seq != s->small_seq) {
        box.seq = s->small_seq;
        lv_image_cache_drop(&box.dsc);
        lv_obj_invalidate(box.image);
    }
    if (!s->live.all)
        return;
    set(box.who, s->live.my[0] ? s->live.my : "D-STAR");
    lv_snprintf(t, sizeof t, "%d%%", s->live.got * 100 / s->live.all);
    set(box.percent, t);
    lv_obj_set_style_text_color(box.percent, ui_c(s->live_on || s->live.got >= s->live.all ? UI_GREEN : UI_AMBER), 0);
}

static void mark_show(int on)
{
    int x = radio_fpga_ours && tx_guard_test_fpga_state() != TXG_FPGA_RELEASE ? MARK_X2 : MARK_X;

    if (!on) {
        if (mark)
            lv_obj_delete(mark);
        mark = 0;
        return;
    }
    if (!mark) {
        mark = ui_box(lv_layer_top(), x, 3, 30, 16);
        lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(mark, ui_c(UI_CYAN), 0);
        lv_obj_set_style_radius(mark, 3, 0);
        lv_obj_add_flag(mark, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(mark, 8);
        lv_obj_add_event_cb(mark, on_open, LV_EVENT_CLICKED, 0);
        lv_obj_center(ui_text(mark, &ui_font_semi_12, UI_BG0, tr(STR_PIC_MARK)));
    }
}

void pic_alert_update(lv_obj_t *screen)
{
    static const int tone[] = { 0, ALERT_TONE_PIC, ALERT_TONE_WHOLE, ALERT_TONE_PARTS };
    static struct pic_status s;         /* the GUI task's: off its stack */
    struct pa_in in;
    uint8_t saved;
    int sound;

    pic_status(&s);
    SETTINGS_FIELD(pic_alert, &saved);
    in.id = s.live_id;
    in.on = s.live_on;
    in.got = s.live.got;
    in.all = s.live.all;
    in.page = pic_ui_shown();
    in.off = ca_set_of(saved) == CA_SET_OFF;
    in.no_beep = ca_set_of(saved) == CA_SET_QUIET;
    in.sending = radio_tx.on || radio_want_tx > 0;
    sound = pa_step(&st, &in, (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS);
    if (sound)
        voc_beep(tone[sound], 3);
    if (!st.box || in.sending || (box.root && lv_obj_get_parent(box.root) != screen)) {
        if (box.root)
            lv_obj_delete(box.root);
    } else if (!box.root && screen) {
        box_open(screen);
    }
    if (box.root)
        box_draw(&s);
    mark_show(st.mark);
}
