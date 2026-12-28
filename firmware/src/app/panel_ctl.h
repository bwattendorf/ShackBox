/* The web page's controls that have no key to press (wifi/web.c, /panel):
 * the knobs' values and the receive functions, read and set by name.
 * RECEIVE ONLY: nothing here keys the radio, sets a power or turns Transmit
 * ON, and while the radio transmits only the AF volume is taken. Every
 * change goes the way the radio's own keys and knobs do (radio.h
 * radio_want_*), so its screen and its settings follow. Any task. */
#ifndef PANEL_CTL_H
#define PANEL_CTL_H

#include <stdint.h>

#define PANEL_JSON_MAX 512

/* the values now, as JSON: the length, or -1 (@size too small) */
int panel_json(char *out, int size);
enum { PANEL_OK, PANEL_BAD, PANEL_ON_AIR };
/* @key ("af", "rf", "sql", "mode", "fil", "agc", "pre", "nb", "nr",
 * "notch", "rit_on", "rit") to @v: PANEL_BAD a name or value it has not, or
 * not on this band or mode */
int panel_set(const char *key, int v);

#endif
