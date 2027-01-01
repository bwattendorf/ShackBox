/* The knob's box for an app with a screen of its own (kit_knob.h): plain
 * LVGL, no theme or font of ShackBox's, which such an app may not have. In
 * the bottom left corner, on the top layer, as ShackBox's (ui/level_box.h);
 * the line the knob moves is the bright one. */
#include "kit_knob.h"
#include "lvgl.h"

static lv_obj_t *box, *cell[2];
static lv_timer_t *timer;

static void hide(void)
{
    if (timer)
        lv_timer_delete(timer);
    if (box)
        lv_obj_delete(box);
    timer = 0;
    box = cell[0] = cell[1] = 0;
}

static void over(lv_timer_t *t)
{
    (void)t;
    hide();
}

static void tapped(lv_event_t *e)
{
    kit_knob_pick((int)(intptr_t)lv_event_get_user_data(e), &kit_knob_plain);
}

/* the box with @n lines, made again when their number changes */
static void show(int n, uint32_t ms)
{
    if (box && !cell[1] != (n < 2))
        hide();
    if (!box) {
        box = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, 132, n * 34);
        lv_obj_align(box, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(0x6C7C94), 0);
        lv_obj_set_style_border_width(box, 1, 0);
        for (int i = 0; i < n; i++) {
            cell[i] = lv_label_create(box);
            lv_obj_set_pos(cell[i], 10, 8 + i * 34);
            if (n > 1) {                /* a touch on its line: the knob moves it */
                lv_obj_add_flag(cell[i], LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_ext_click_area(cell[i], 8);
                lv_obj_add_event_cb(cell[i], tapped, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            }
        }
    }
    if (timer)
        lv_timer_delete(timer);
    timer = lv_timer_create(over, ms, 0);
}

static void line(int i, const char *name, int percent, int bright)
{
    lv_label_set_text_fmt(cell[i], "%s %d%%", name, percent);
    lv_obj_set_style_text_color(cell[i], lv_color_hex(bright ? 0x40C8FF : 0x8C98A8), 0);
}

static void af(int percent)
{
    show(1, KIT_KNOB_AF_MS);
    line(0, "AF GAIN", percent, 1);
}

static void rf_sql(int rf, int sql, int selected)
{
    show(2, KIT_KNOB_RF_MS);
    line(KIT_KNOB_RF, "RF GAIN", rf, selected == KIT_KNOB_RF);
    line(KIT_KNOB_SQL, "SQL", sql, selected == KIT_KNOB_SQL);
}

static int is_open(void)
{
    return box != 0;
}

const struct kit_knob_look kit_knob_plain = { af, rf_sql, hide, is_open };
