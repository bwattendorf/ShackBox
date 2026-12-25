/* SET > Function's power save logic: see sleep.h */
#include "sleep.h"

const uint8_t sleep_minutes[SLEEP_TIMES] = { 1, 2, 5, 10, 30 };
const uint8_t sleep_dim_seconds[SLEEP_DIMS] = { 15, 30, 60 };

/* @v's index in @list of @n, -1 none */
static int index_of(const uint8_t *list, int n, int v)
{
    for (int i = 0; i < n; i++)
        if (list[i] == v)
            return i;
    return -1;
}

/* the value a code @code of @base stands for in @list, 0 OFF */
static int value_of(const uint8_t *list, int n, uint8_t base, uint8_t code)
{
    int i = (int)code - base - 1;

    return i >= 0 && i < n ? list[i] : 0;
}

void sleep_cfg_load(struct sleep_cfg *c, uint8_t sleep, uint8_t dim, uint8_t wifi, uint8_t bt, uint8_t gps)
{
    c->min = value_of(sleep_minutes, SLEEP_TIMES, SLEEP_CODE_BASE, sleep);
    c->dim_s = value_of(sleep_dim_seconds, SLEEP_DIMS, SLEEP_DIM_BASE, dim);
    c->nap = (wifi == SLEEP_SAVED_ON ? SLEEP_R_WIFI : 0u) | (bt == SLEEP_SAVED_ON ? SLEEP_R_BT : 0u) |
             (gps == SLEEP_SAVED_ON ? SLEEP_R_GPS : 0u);
}

uint8_t sleep_code_of(int min)
{
    int i = index_of(sleep_minutes, SLEEP_TIMES, min);

    return i < 0 ? 0 : (uint8_t)(SLEEP_CODE_BASE + i + 1);
}

uint8_t sleep_dim_code_of(int s)
{
    int i = index_of(sleep_dim_seconds, SLEEP_DIMS, s);

    return i < 0 ? 0 : (uint8_t)(SLEEP_DIM_BASE + i + 1);
}

uint8_t sleep_nap_code_of(int on)
{
    return on ? SLEEP_SAVED_ON : 0;
}

/* OFF, then each of @list, then OFF; anything else OFF */
static int next_of(const uint8_t *list, int n, int v)
{
    int i;

    if (!v)
        return list[0];
    i = index_of(list, n, v);
    return i < 0 || i + 1 >= n ? 0 : list[i + 1];
}

int sleep_next_min(int min)
{
    return next_of(sleep_minutes, SLEEP_TIMES, min);
}

int sleep_next_dim(int s)
{
    return next_of(sleep_dim_seconds, SLEEP_DIMS, s);
}

void sleep_init(struct sleep *s, uint32_t now)
{
    s->last = now;
    s->state = SLEEP_AWAKE;
    s->eat = 0;
    s->heard = 0;
    s->napped = 0;
}

/* a key or the panel pressed; released */
static int pressed(const struct input_event *e)
{
    return (e->type == INPUT_KEY && e->value) || (e->type == INPUT_TOUCH && e->id == TOUCH_DOWN);
}

static int released(const struct input_event *e)
{
    return (e->type == INPUT_KEY && !e->value) || (e->type == INPUT_TOUCH && e->id == TOUCH_UP);
}

int sleep_input(struct sleep *s, const struct input_event *e, uint32_t now)
{
    int asleep = s->state == SLEEP_ASLEEP;

    if (s->eat && now - s->last > SLEEP_EAT_MS)
        s->eat = 0;                     /* its release lost: not waited for longer */
    s->last = now;
    s->state = SLEEP_AWAKE;
    if (s->eat) {
        if (released(e))
            s->eat = 0;
        return 1;
    }
    if (!asleep)
        return 0;                       /* lit or dimmed: the screen could be read, the input acts */
    s->eat = (uint8_t)pressed(e);
    return 1;
}

enum sleep_state sleep_tick(struct sleep *s, const struct sleep_cfg *c, int tx, int heard, uint32_t now)
{
    uint32_t idle;
    int opened = heard && !s->heard;

    s->heard = (uint8_t)!!heard;
    if (tx || opened || (!c->min && !c->dim_s)) {
        /* keyed, or the receiver starting to hear something: awake, and
         * counted from now; both OFF: counted from when one is set */
        s->last = now;
        s->state = SLEEP_AWAKE;
        if (tx || opened)
            s->eat = 0;                 /* no press of the operator's to drop */
        return SLEEP_AWAKE;
    }
    idle = now - s->last;
    if (c->min && idle >= (uint32_t)c->min * 60000u)
        s->state = SLEEP_ASLEEP;
    else if (c->dim_s && idle >= (uint32_t)c->dim_s * 1000u)
        s->state = SLEEP_DIM;
    else
        s->state = SLEEP_AWAKE;
    return (enum sleep_state)s->state;
}

unsigned sleep_radios(struct sleep *s, const struct sleep_cfg *c, unsigned on, unsigned busy, int battery,
                      unsigned *off)
{
    unsigned wanted = s->state == SLEEP_ASLEEP && battery ? c->nap & SLEEP_R_ALL : 0;
    unsigned go = wanted & on & ~busy & ~(unsigned)s->napped;
    unsigned back = s->napped & ~wanted;

    s->napped = (uint8_t)((s->napped | go) & ~back);
    *off = go;
    return back & on;                   /* one the operator switched off meanwhile stays off */
}
