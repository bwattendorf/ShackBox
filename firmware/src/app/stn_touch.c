/* The one way to the station page: see stn_touch.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "lang.h"
#include "stn_touch.h"
#include "timeset.h"

struct touch {
    stn_pick_fn pick;
    intptr_t user;
};

#define NEAR_PX 14                      /* a finger on a dot */

void stn_near_begin(struct stn_near *n, lv_obj_t *obj)
{
    lv_point_t p = { -1000, -1000 };
    lv_area_t a;

    if (lv_indev_active())
        lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(obj, &a);
    n->x = p.x - a.x1;
    n->y = p.y - a.y1;
    n->best = NEAR_PX * NEAR_PX + 1;
}

int stn_near(struct stn_near *n, int x, int y)
{
    int32_t dx = x - n->x, dy = y - n->y, d;

    if (dx > NEAR_PX || dx < -NEAR_PX || dy > NEAR_PX || dy < -NEAR_PX)
        return 0;
    d = dx * dx + dy * dy;
    if (d >= n->best)
        return 0;
    n->best = d;
    return 1;
}

uint32_t stn_slot_ago(uint32_t slot_s)
{
    uint32_t now = timeset_unix(&gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));

    return now ? (now % 86400u + 86400u - slot_s % 86400u) % 86400u : STN_AGO_NONE;
}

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

/* the last call a finger opened from decoded text: a LOG key prefills with
 * it (stn_touch.h). Not cleared: the most recent station named in the text. */
static char last_text_call[16];

void stn_last_text_call(char *out, int cap)
{
    if (cap > 0)
        lv_snprintf(out, cap, "%s", last_text_call);
}

/* the call under the finger in the label @user */
static int text_pick(intptr_t user, struct stn_open *o)
{
    lv_obj_t *l = (lv_obj_t *)user;
    lv_point_t p;
    lv_area_t a;

    if (!lv_indev_active())
        return 0;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(l, &a);
    p.x -= a.x1;
    p.y -= a.y1;
    if (stn_at_text(lv_label_get_text(l), (int)lv_label_get_letter_on(l, &p, false), o->q.call))
        return 0;
    lv_snprintf(last_text_call, sizeof last_text_call, "%s", o->q.call);    /* a LOG key may prefill with it */
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", tr(STR_STN_IN_TEXT));   /* named there: maybe not the one heard */
    return 1;
}

void stn_touch_text(lv_obj_t *label)
{
    stn_touch(label, STN_TAP, text_pick, (intptr_t)label);
}

void stn_open_call(const char *call)
{
    struct stn_open o;
    uint32_t id = 0;
    int n = 0;

    memset(&o, 0, sizeof o);
    o.h.ago_s = STN_AGO_NONE;
    while (call[n] >= '0' && call[n] <= '9' && n < 9)
        id = id * 10 + (uint32_t)(call[n++] - '0');
    if (n && !call[n]) {
        o.q.id = id;
        o.q.id_kind = STN_ID_DMR;
    } else {
        lv_snprintf(o.q.call, sizeof o.q.call, "%s", call);
    }
    stn_ui_open(&o);
}
