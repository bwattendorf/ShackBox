/* Every input of the radio as one kind of event (input.c) */
#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

enum input_type {
    INPUT_KEY,                          /* id: enum key; value: 1 down, 0 up */
    INPUT_DIAL,                         /* id: enum dial; value: steps, + clockwise */
    INPUT_TOUCH,                        /* id: enum input_touch; x, y: pixels */
};

enum input_touch { TOUCH_DOWN, TOUCH_MOVE, TOUCH_UP };

struct input_event {
    uint8_t type, id;
    int16_t value;
    uint16_t x, y;
    uint8_t from_start;                 /* a key or the screen held since the start (stuck, or held through
                                           it): an event as ever, but no hand (tx_guard_operator) */
};

/* SDK: private */
/* The drivers started, the touch calibration read from the EEPROM. Before
 * the tasks start: it reads the EEPROM. */
void input_start(void);
/* The next event, 1; 0 when there is none. The keys, the touch panel and
 * the sub-CPU link are read here, so one task calls it, every few ms.
 * dials_sample() runs elsewhere, every 1 ms. */
int input_get(struct input_event *e);
/* the dials' turns so far not counted (a start: the encoders' lines settle) */
void input_dials_drop(void);
/* SDK: public */
const char *input_name(const struct input_event *e);   /* for logs */

#endif
