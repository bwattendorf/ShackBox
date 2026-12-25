/* input.c: the dials' turns from before the screen is up are not events */
#include "host.h"
#include "../drivers/input.c"

static int turns[DIAL_COUNT];
static int key;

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
int sublink_poll(void) { return 0; }
void touch_start(void) { }
int touch_calibrate(void) { return 1; }
int touch_read(unsigned *x, unsigned *y) { *x = *y = 0; return TOUCH_NONE; }
void touch_pixel(unsigned x, unsigned y, unsigned *px, unsigned *py) { *px = x, *py = y; }

int main(void)
{
    struct input_event e;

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
    turns[DIAL_MULTI] = -2;
    CHECK(input_get(&e));
    CHECK_EQ(e.type, INPUT_DIAL);
    CHECK_EQ(e.id, DIAL_MULTI);
    CHECK_EQ(e.value, -2);
    CHECK(!input_get(&e));
    return check_done("test_input");
}
