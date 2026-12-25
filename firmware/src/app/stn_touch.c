/* The one way to the station page: see stn_touch.h */
#include <string.h>
#include "stn_touch.h"

struct touch {
    stn_pick_fn pick;
    intptr_t user;
};

int stn_pick_open(stn_pick_fn pick, intptr_t user)
{
    struct stn_open o;

    memset(&o, 0, sizeof o);
    o.h.ago_s = STN_AGO_NONE;
    if (!pick(user, &o))
        return 0;
    stn_ui_open(&o);
    return 1;
}

static void on_open(lv_event_t *e)
{
    struct touch *t = lv_event_get_user_data(e);

    /* held: the rest of this touch is spent, so the row's tap does not
     * come when the finger goes (LVGL sends CLICKED after a long press too) */
    if (stn_pick_open(t->pick, t->user) && lv_event_get_code(e) == LV_EVENT_LONG_PRESSED && lv_indev_active())
        lv_indev_wait_release(lv_indev_active());
}

static void on_gone(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

void stn_touch(lv_obj_t *obj, int how, stn_pick_fn pick, intptr_t user)
{
    struct touch *t = lv_malloc(sizeof *t);

    if (!t)
        return;                         /* no room: the row still does what it did */
    t->pick = pick;
    t->user = user;
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, on_open, how == STN_HOLD ? LV_EVENT_LONG_PRESSED : LV_EVENT_CLICKED, t);
    lv_obj_add_event_cb(obj, on_gone, LV_EVENT_DELETE, t);
}

void stn_open_call(const char *call)
{
    struct stn_open o;

    memset(&o, 0, sizeof o);
    o.h.ago_s = STN_AGO_NONE;
    lv_snprintf(o.q.call, sizeof o.q.call, "%s", call);
    stn_ui_open(&o);
}
