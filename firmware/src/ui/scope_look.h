/* How the band scope looks (scope_look.c): what the SCOPE SET panel
 * (ui/scope_panel.h) sets besides REF, kept in the settings a byte each.
 * All 0 is the scope as it has always been. No screen here: the tests run
 * it (tests/test_scope_look.c). */
#ifndef SCOPE_LOOK_H
#define SCOPE_LOOK_H

#include <stdint.h>

/* the settings' order (struct settings, scope_look[]) */
enum scope_look_item {
    SLK_STRENGTH,       /* the waterfall's colours: signals stand out more or less, -4..8 (int8_t) */
    SLK_SPEED,          /* the waterfall: every line, every 2nd, every 4th */
    SLK_COLOUR,         /* its palette: the theme's, or one of these */
    SLK_SIZE,           /* SP+WF: who has more of the rows */
    SLK_AVERAGE,        /* the spectrum's: OFF, 2, 3, 4 sweeps */
    SLK_TRACE,          /* fill and line, the fill alone, the line alone */
    SLK_PEAK,           /* the peak hold: 3 s, OFF, 10 s, for ever */
    SLK_N
};

struct scope_look { uint8_t v[SLK_N]; };

enum { SLK_COLOURS = 6 };               /* theme, blue, rainbow, amber, green, grey */
enum { SLK_TRACE_BOTH, SLK_TRACE_FILL, SLK_TRACE_LINE };

void scope_look_valid(struct scope_look *l);    /* a setting saved by another program: 0 */
/* item @i moved @d steps, staying within its values: 1 if it changed */
int scope_look_step(struct scope_look *l, int i, int d);
const char *scope_look_name(int i);             /* "STRENGTH" */
/* its value, in @buf (at least 12) */
const char *scope_look_text(const struct scope_look *l, int i, char *buf);

/* a waterfall level 0..255 with the colour strength: from the noise's
 * level (SLK_FLOOR) signals grow @strength x 20 % more (or less) */
#define SLK_FLOOR 40
int scope_look_level(int level, int strength);
int scope_look_every(const struct scope_look *l);       /* a waterfall row takes this many lines */
/* the spectrum's rows of @rows, in per cent */
int scope_look_share(const struct scope_look *l);
/* the peak hold: lines before it sinks; -1 never sinks, 0 none shown */
int scope_look_hold(const struct scope_look *l);
/* the spectrum's average: @avg (8.8, a column's) takes @level; the level to draw */
uint8_t scope_look_average(const struct scope_look *l, uint16_t *avg, uint8_t level);
/* the palette: -1 the theme's, else ui_wf_stops()'s number */
int scope_look_palette(const struct scope_look *l);

#endif
