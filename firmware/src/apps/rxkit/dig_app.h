/* dig_rx.h's interface (the audio, the text, the status that dig_ui.c's
 * pages read) for a card app with one decoder of its own: a page that was
 * one of dig_rx.c's modes in ShackBox (NAVTEX) keeps its screen as it was
 * and brings its decoder as a struct dig_app. The task runs from the app's
 * start to its end; the receive audio is asked of the kit (kit_radio.h)
 * while the decoder is on. Receive only. */
#ifndef DIG_APP_H
#define DIG_APP_H

#include <stdint.h>
#include "dig_rx.h"

/* the app's one, const: each called from the task "dig" only */
struct dig_app {
    int mode;                           /* DIG_*, what dig_rx_status says while on */
    /* started (@fresh) or set again as the page last asked: 0, else refused */
    int (*tune)(int fresh);
    void (*push)(const int16_t *x, int n);      /* 8 kHz audio */
    void (*turn)(struct dig_rx_status *s);      /* after each turn: its text (dig_app_put), its readings into @s */
};
extern const struct dig_app dig_app;

#define DIG_APP_STACK 8192              /* words, from the app's heap */

int dig_app_start(void);                /* app_def.start: the task; 0, or -1 no room */
void dig_app_ask(void);                 /* the page's dig_rx_navtex() and the like: on, or set again */
void dig_app_put(const char *t, int n); /* decoded text in */

#endif
