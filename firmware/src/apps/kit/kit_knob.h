/* The AF/RF-SQL knob in a card app, as on every page of ShackBox: turned the
 * volume; pushed, RF GAIN and SQL, a touch between them, until the box goes
 * or a second push. For every app (app_kit.c gives it what the app's own
 * input left; the kit's page asks it first): issue #259. The gui task's. */
#ifndef KIT_KNOB_H
#define KIT_KNOB_H

#include "dials.h"
#include "input.h"
#include "keys.h"

enum { KIT_KNOB_RF, KIT_KNOB_SQL };
#define KIT_KNOB_AF_MS 2000
#define KIT_KNOB_RF_MS 3000

/* how the box is drawn: the kit's page has ShackBox's own (level_box.h), an
 * app with a screen of its own a plain one (kit_knob_box.c) */
struct kit_knob_look {
    void (*af)(int percent);
    void (*rf_sql)(int rf, int sql, int selected);      /* percent; KIT_KNOB_*: what the knob moves */
    void (*hide)(void);
    int (*open)(void);
};
extern const struct kit_knob_look kit_knob_plain;

/* 1: @e was the knob's (turned or pushed) and is done with */
int kit_knob_input(const struct input_event *e, const struct kit_knob_look *look);
/* a cell touched: the knob moves that one (KIT_KNOB_*) */
void kit_knob_pick(int item, const struct kit_knob_look *look);

#endif
