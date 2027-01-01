/* The AF/RF-SQL knob in a card app: see kit_knob.h */
#include "kit_knob.h"
#include "kit_radio.h"

static int rf_sql, item;

static void show(const struct kit_knob_look *look)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    if (rf_sql)
        look->rf_sql(r.rf_gain * 100 / 255, r.sql * 100 / 255, item);
    else
        look->af(r.volume * 100 / 255);
}

static int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void turn(int steps, const struct kit_knob_look *look)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    if (rf_sql && !look->open())
        rf_sql = 0;                     /* the box timed out: AF again */
    if (!rf_sql)
        kit_rx_volume(KIT_RX_MAIN, clamp255(r.volume + steps * 4));
    else if (item == KIT_KNOB_RF)
        kit_rx_rf_gain(KIT_RX_MAIN, clamp255(r.rf_gain + steps * 4));
    else
        kit_rx_sql(KIT_RX_MAIN, clamp255(r.sql + steps * 4));
    show(look);
}

static void push(const struct kit_knob_look *look)
{
    if (rf_sql && look->open()) {
        look->hide();
        rf_sql = 0;
        return;
    }
    rf_sql = 1;
    item = KIT_KNOB_SQL;
    show(look);
}

void kit_knob_pick(int i, const struct kit_knob_look *look)
{
    item = i;
    show(look);
}

int kit_knob_input(const struct input_event *e, const struct kit_knob_look *look)
{
    if (e->type == INPUT_DIAL && e->id == DIAL_AF) {
        turn(e->value, look);
        return 1;
    }
    if (e->type == INPUT_KEY && e->id == KEY_AF_PUSH) {
        if (e->value)
            push(look);
        return 1;
    }
    return 0;
}
