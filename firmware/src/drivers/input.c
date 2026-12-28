/* Every input of the radio as one kind of event: the front-panel keys, the
 * knobs' push switches and the microphone's keys (keys.c), the main dial
 * and the knobs (dials.c), the touch panel (touch.c).
 *
 * When input_get() has nothing left it reads them all once, in that order,
 * into a small queue. Keys come from each frame the sub-CPU sends, so a
 * press and release inside one round are both kept. */
#define LOG_TAG "input"
#include "dials.h"
#include "input.h"
#include "keys.h"
#include "log.h"
#include "sublink.h"
#include "touch.h"

#define QUEUE 32
#define LIFTED 5                        /* rounds in a row not pressed: up */

static int multi_part;                  /* MULTI's counts short of a click */
static struct input_event queue[QUEUE];
static int head, count;

static void put(int type, int id, int value, unsigned x, unsigned y, int from_start)
{
    struct input_event *e;

    if (count == QUEUE)                 /* full: the oldest goes */
        head = (head + 1) % QUEUE, count--;
    e = &queue[(head + count++) % QUEUE];
    e->type = type, e->id = id, e->value = value, e->x = x, e->y = y;
    e->from_start = from_start != 0;
}

void input_start(void)
{
    dials_start();
    touch_start();
    LOGI("touch calibration: %s", touch_calibrate() ? "the radio's, from the EEPROM"
                                                          : "the stock defaults");
}

static void read_keys(void)
{
    int k;

    while ((k = keys_event()))
        put(INPUT_KEY, k > 0 ? k : -k, k > 0, 0, 0, keys_from_start());
}

/* down at the first steady position, moves when it changes, up after
 * LIFTED rounds not pressed (a lifting finger reads unsteady first) */
static void read_touch(void)
{
    static unsigned at_x, at_y, lifted;
    static int down, seen_up;           /* seen_up: not pressed for LIFTED rounds since the start */
    static int stuck;                   /* the press now is one held since the start */
    unsigned raw_x, raw_y, x, y;
    int t = touch_read(&raw_x, &raw_y);

    lifted = t == TOUCH_NONE ? lifted + 1 : 0;
    if (!down)
        stuck = !seen_up;
    if (lifted >= LIFTED)
        seen_up = 1;
    if (t == TOUCH_AT) {
        touch_pixel(raw_x, raw_y, &x, &y);
        if (!down)                      /* the raw values too, to check the mapping */
            LOGD("touch raw %u %u -> %u, %u", raw_x, raw_y, x, y);
        if (!down || x != at_x || y != at_y)
            put(INPUT_TOUCH, down ? TOUCH_MOVE : TOUCH_DOWN, 0, x, y, stuck);
        at_x = x, at_y = y, down = 1;
    } else if (down && lifted >= LIFTED) {
        put(INPUT_TOUCH, TOUCH_UP, 0, at_x, at_y, stuck);
        down = 0;
    }
}

static void read_all(void)
{
    keys_mic_sample();
    read_keys();
    while (sublink_poll())
        read_keys();
    for (int d = 0; d < DIAL_COUNT; d++) {
        int n = dials_take(d);

        if (d == DIAL_MULTI) {          /* clicks: one click, one step of what it sets */
            multi_part += n;
            n = multi_part / DIAL_MULTI_CLICK;
            multi_part %= DIAL_MULTI_CLICK;
        }
        if (n)
            put(INPUT_DIAL, d, n, 0, 0, 0);
    }
    read_touch();
}

void input_dials_drop(void)
{
    multi_part = 0;
    for (int d = 0; d < DIAL_COUNT; d++) {
        int n = dials_take(d);

        if (n)
            LOGI("dial %s: %d before the screen was up, not counted", dial_name(d), n);
    }
}

int input_get(struct input_event *e)
{
    if (!count)
        read_all();
    if (!count)
        return 0;
    *e = queue[head];
    head = (head + 1) % QUEUE, count--;
    return 1;
}

const char *input_name(const struct input_event *e)
{
    static const char *const touch[] = { "TOUCH down", "TOUCH move", "TOUCH up" };

    switch (e->type) {
    case INPUT_KEY:   return key_name(e->id);
    case INPUT_DIAL:  return dial_name(e->id);
    case INPUT_TOUCH: return e->id <= TOUCH_UP ? touch[e->id] : "?";
    }
    return "?";
}
