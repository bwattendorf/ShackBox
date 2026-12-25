/* The station page and the page under it (stn_guard.c): the inputs that
 * may pass, and when the page may not be there at all.
 *
 * A sender's page has its state and its STOP key in sight for as long as
 * it sends or waits to: the station page, which covers it, does not open
 * then, and closes when one starts (stn_ui.c). While it is open, no key
 * and no dial reaches what it covers: MULTI pushed on the FT8 page answers
 * a station. The GUI task. */
#ifndef STN_GUARD_H
#define STN_GUARD_H

#include "input.h"

/* 1: the radio sends or is asked to, or something is armed to (it needs no
 * more touch): only read, never changed */
int stn_sending(void);
/* the program's own senders, beside radio.h's and gen_tx.h's: 1 sending or
 * armed. ShackBox's: stn_own.c */
void stn_sending_also(int (*fn)(void));
int stn_own_sending(void);

/* every input, before any page has it: 1 taken. EXIT closes the station
 * page; while something sends or is armed the same EXIT goes on to the
 * page under it, whose EXIT stops it */
int stn_ui_input(const struct input_event *e);

#endif
