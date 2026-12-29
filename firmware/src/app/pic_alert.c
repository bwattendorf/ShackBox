/* Picture alert's rule: see pic_alert.h */
#include "pic_alert.h"

int pa_step(struct pa_state *s, const struct pa_in *in, uint32_t now)
{
    int sound = PA_QUIET;

    if (in->off) {
        s->id = in->id;
        s->on = s->box = s->mark = 0;
        return PA_QUIET;
    }
    if (in->id != s->id) {
        s->id = in->id;
        s->box = s->mark = 1;
        s->on = 1;                      /* over already: its end follows below */
        if (in->on && (!s->heard || now - s->heard_at >= PA_GAP_MS)) {
            sound = PA_BEGUN;
            s->heard = 1;
            s->heard_at = now;
        }
    }
    if (s->on && !in->on) {
        s->on = 0;
        s->ended_at = now;
        sound = in->got >= in->all ? PA_WHOLE : PA_PARTS;
    }
    if (s->box && !s->on && now - s->ended_at >= PA_STAY_MS)
        s->box = 0;
    if (in->page)
        s->box = s->mark = 0;
    return in->no_beep || in->sending ? PA_QUIET : sound;
}

void pa_shut(struct pa_state *s)
{
    s->box = 0;
}
