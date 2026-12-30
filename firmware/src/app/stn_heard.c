/* What ShackBox remembers of a station: see stn_heard.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_log.h"
#include "gps.h"
#include "heard_run.h"
#include "lvgl.h"
#include "settings.h"
#include "stn_heard.h"
#include "timeset.h"
#include "world_feed.h"

/* the RX HISTORY's newest call of @o's station: 1, or 0 none of this start */
static int from_history(struct stn_open *o)
{
    struct call_entry e;
    struct settings s;
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) / 1000;

    settings_get(&s);
    for (int i = 0; call_log_get(i, &e); i++) {
        int mine = e.have_ids ? o->q.id && e.src == o->q.id
                                    && (e.mode == CALL_P25) == (o->q.id_kind == STN_ID_P25)
                                    && (e.mode == CALL_DMR) == (o->q.id_kind == STN_ID_DMR)
                              : stn_same(e.text[CALL_T_SRC], o->q.call);

        if (!mine || e.start != s.starts)
            continue;                   /* an earlier start's: when is not known */
        o->h.have = 1;
        o->h.ago_s = now - e.at_s;
        o->h.hz = e.hz;
        lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", world_feed_mode_name(e.mode));
        return 1;
    }
    return 0;
}

void stn_heard_fill(struct stn_open *o)
{
    static const char *const names[WST_SRC_N] = { "FT8", "FT4", "WSPR", "APRS", "DV" };
    const struct wst_list *l = world_feed_list();
    char call[STN_CALL], base[STN_CALL];
    const struct wst *w = 0;
    uint32_t unix_s = timeset_unix(&gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));

    if (o->q.call[0])
        w = wst_find(l, o->q.call);     /* as it was heard first: K1ABC-9 is not where K1ABC is */
    if (!w && !stn_norm(o->q.call, call)) {
        stn_base(call, base);
        w = wst_find(l, call);
        if (!w)
            w = wst_find(l, base);
    }
    if (w && !w->approx && !o->q.has_pos && !o->q.grid[0]) {    /* where it said it was */
        if (w->src == WST_FT8 || w->src == WST_FT4 || w->src == WST_WSPR) {     /* it sent four characters */
            stn_grid(w->lat_e6, w->lon_e6, o->q.grid);
            o->q.grid[4] = 0;
        } else {
            o->q.has_pos = 1;
            o->q.lat_e6 = w->lat_e6;
            o->q.lon_e6 = w->lon_e6;
        }
        o->q.sent_at = unix_s ? unix_s - (world_feed_now() - w->heard_s) : 0;
    }
    {                                   /* and its report of our own signal (SET > Function > Heard Map) */
        sbx_heard_spot sp;
        int64_t as_of;

        if (o->q.call[0] && heard_run_find(o->q.call, &sp, &as_of) && heard_fade(&sp, unix_s, as_of))
            heard_line(&sp, unix_s, as_of, o->h.me, sizeof o->h.me);
    }
    if (o->h.have || from_history(o) || !w)
        return;
    o->h.have = 1;
    o->h.ago_s = world_feed_now() - w->heard_s;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s",
                w->src == WST_DV ? world_feed_mode_name(w->dv_mode) : w->src < WST_SRC_N ? names[w->src] : "");
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", w->note);
}
