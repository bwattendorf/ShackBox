/* The AF/RF-SQL knob in a card app (apps/kit/kit_knob.c, #259): turned the
 * volume, pushed RF GAIN and SQL; nothing else taken from the app */
#include "host.h"
#include "../apps/kit/kit_knob.c"

static struct kit_rx rx;
int kit_rx_get(int n, struct kit_rx *out) { (void)n; *out = rx; return 0; }
int kit_rx_volume(int n, int v) { (void)n; rx.volume = v; return 0; }
int kit_rx_rf_gain(int n, int v) { (void)n; rx.rf_gain = v; return 0; }
int kit_rx_sql(int n, int v) { (void)n; rx.sql = v; return 0; }

static int box, shown_af, shown_rf, shown_sql, shown_item;     /* box: 0 none, 1 AF, 2 RF and SQL */
static void af(int p) { box = 1; shown_af = p; }
static void both(int r, int s, int i) { box = 2; shown_rf = r; shown_sql = s; shown_item = i; }
static void hide(void) { box = 0; }
static int is_open(void) { return box != 0; }
static const struct kit_knob_look look = { af, both, hide, is_open };

static int turned(int steps)
{
    struct input_event e = { .type = INPUT_DIAL, .id = DIAL_AF, .value = steps };
    return kit_knob_input(&e, &look);
}

static int pushed(void)
{
    struct input_event e = { .type = INPUT_KEY, .id = KEY_AF_PUSH, .value = 1 };
    int a = kit_knob_input(&e, &look);

    e.value = 0;
    return a && kit_knob_input(&e, &look);
}

int main(void)
{
    struct input_event e;

    rx.volume = 100, rx.rf_gain = 255, rx.sql = 40;
    CHECK_EQ(turned(5), 1);
    CHECK_EQ(rx.volume, 120);
    CHECK_EQ(box, 1);
    CHECK_EQ(shown_af, 47);
    turned(-100);
    CHECK_EQ(rx.volume, 0);
    turned(100);
    CHECK_EQ(rx.volume, 255);
    CHECK_EQ(rx.rf_gain, 255);
    CHECK_EQ(rx.sql, 40);

    CHECK_EQ(pushed(), 1);              /* RF GAIN and SQL: SQL first */
    CHECK_EQ(box, 2);
    CHECK_EQ(shown_item, KIT_KNOB_SQL);
    turned(-10);
    CHECK_EQ(rx.sql, 0);
    CHECK_EQ(rx.volume, 255);
    kit_knob_pick(KIT_KNOB_RF, &look);
    turned(-5);
    CHECK_EQ(rx.rf_gain, 235);
    CHECK_EQ(shown_rf, 92);
    CHECK_EQ(rx.sql, 0);
    pushed();                           /* again: the box away, AF again */
    CHECK_EQ(box, 0);
    turned(-1);
    CHECK_EQ(rx.volume, 251);
    pushed();
    box = 0;                            /* timed out */
    turned(-1);
    CHECK_EQ(rx.volume, 247);
    CHECK_EQ(rx.sql, 0);

    e = (struct input_event){ 0 };      /* the rest stays the app's */
    e.type = INPUT_DIAL, e.id = DIAL_MAIN, e.value = 3;
    CHECK_EQ(kit_knob_input(&e, &look), 0);
    e.id = DIAL_MULTI;
    CHECK_EQ(kit_knob_input(&e, &look), 0);
    e.type = INPUT_KEY, e.id = KEY_EXIT, e.value = 1;
    CHECK_EQ(kit_knob_input(&e, &look), 0);
    e.type = INPUT_TOUCH;
    CHECK_EQ(kit_knob_input(&e, &look), 0);
    CHECK_EQ(rx.volume, 247);
    return check_done("test_kit_knob");
}
