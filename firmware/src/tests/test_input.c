/* input.c: the dials' turns from before the screen is up are not events */
#include "host.h"
#include "../drivers/input.c"

static int turns[DIAL_COUNT];
static int key, key_held;
static int finger;

int dials_take(enum dial d)
{
    int n = turns[d];

    turns[d] = 0;
    return n;
}
const char *dial_name(enum dial d) { (void)d; return "DIAL"; }
void dials_start(void) { }
const char *key_name(enum key k) { (void)k; return "KEY"; }
unsigned keys_mic_sample(void) { return 0; }
int keys_event(void) { int k = key; key = 0; return k; }
int keys_from_start(void) { return key_held; }
int sublink_poll(void) { return 0; }
void touch_start(void) { }
int touch_calibrate(void) { return 1; }
int touch_read(unsigned *x, unsigned *y) { *x = *y = 7; return finger ? TOUCH_AT : TOUCH_NONE; }
void touch_pixel(unsigned x, unsigned y, unsigned *px, unsigned *py) { *px = x, *py = y; }

/* a finger (or a wedged stylus) on the panel since the start: events as
 * ever, but marked, so no hand on the radio (tx_guard_operator); after it
 * lifted the next press counts. A key the same (keys.c says) */
static void from_start(void)
{
    struct input_event e;

    finger = 1;
    CHECK(input_get(&e));
    CHECK_EQ(e.type, INPUT_TOUCH);
    CHECK_EQ(e.id, TOUCH_DOWN);
    CHECK_EQ(e.from_start, 1);
    for (int i = 0; i < 50; i++)
        CHECK(!input_get(&e));
    finger = 0;
    for (int i = 0; i < LIFTED - 1; i++)
        CHECK(!input_get(&e));
    CHECK(input_get(&e));
    CHECK_EQ(e.id, TOUCH_UP);
    CHECK_EQ(e.from_start, 1);
    finger = 1;
    CHECK(input_get(&e));
    CHECK_EQ(e.id, TOUCH_DOWN);
    CHECK_EQ(e.from_start, 0);
    finger = 0;
    for (int i = 0; i < LIFTED - 1; i++)
        CHECK(!input_get(&e));
    CHECK(input_get(&e));
    CHECK_EQ(e.from_start, 0);
    key = 3, key_held = 1;
    CHECK(input_get(&e));
    CHECK_EQ(e.type, INPUT_KEY);
    CHECK_EQ(e.from_start, 1);
    key = -3, key_held = 0;
    CHECK(input_get(&e));
    CHECK_EQ(e.from_start, 0);
}

int main(void)
{
    struct input_event e;

    from_start();

    /* a power-on (HW 2026-12-25): MULTI "turned" once with nobody there */
    for (int d = 0; d < DIAL_COUNT; d++)
        turns[d] = d + 1;
    key = 3;
    input_dials_drop();
    CHECK(input_get(&e));               /* a key pressed meanwhile is kept */
    CHECK_EQ(e.type, INPUT_KEY);
    CHECK_EQ(e.id, 3);
    CHECK(!input_get(&e));              /* and no dial */
    /* from then on every turn counts */
    turns[DIAL_MULTI] = -DIAL_MULTI_CLICK;
    CHECK(input_get(&e));
    CHECK_EQ(e.type, INPUT_DIAL);
    CHECK_EQ(e.id, DIAL_MULTI);
    CHECK_EQ(e.value, -1);              /* one click, one step (RF POWER went up a few % a click) */
    CHECK(!input_get(&e));
    for (int i = 1; i < DIAL_MULTI_CLICK; i++) {
        turns[DIAL_MULTI] = 1;          /* part of a click: nothing yet */
        CHECK(!input_get(&e));
    }
    turns[DIAL_MULTI] = 1;
    CHECK(input_get(&e));
    CHECK_EQ(e.value, 1);
    turns[DIAL_MULTI] = 1;              /* a shake there and back: nothing */
    CHECK(!input_get(&e));
    turns[DIAL_MULTI] = -1;
    CHECK(!input_get(&e));
    turns[DIAL_MULTI] = 5 * DIAL_MULTI_CLICK;   /* turned fast: none lost */
    CHECK(input_get(&e));
    CHECK_EQ(e.value, 5);
    return check_done("test_input");
}
