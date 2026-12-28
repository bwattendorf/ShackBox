/* The spectrum scope and waterfall (scope.c), in the stock IC-705's look:
 *
 *   header     [PEAK]      SPECTRUM SCOPE      [CENTER]  Grid 50k/10dB
 *   spectrum   black, a 10 x 6 grey grid (10 dB a row), the sweep as a
 *              light grey fill, the peak hold as an orange line; the
 *              window's edges in the top corners ("-250k" / "+250k" on
 *              the station, the frequencies in FIX)
 *   waterfall  blue, signals light blue -> cyan -> white; newest on top
 *   axis       the frequency at each grid line, MHz
 *
 * The station is a white line through the spectrum and the waterfall
 * (green and dashed in FIX, as stock). The peak hold keeps each column's
 * highest level for about 3 s, then lets it sink slowly.
 *
 * The data are lines of levels 0..255 (0 = bottom of the scale) across
 * the window; where they come from (the main DSP) is not this widget's
 * business. Until the first line, "NO SCOPE DATA" shows.
 *
 * Its size: the layout gives the normal top and height and the top when
 * enlarged (EXPD, the bottom stays); in either, the spectrum and the
 * waterfall share the rows between the header and the axis, or one of
 * them has them all (ui_scope_set_view); or the 3D view has them all.
 *
 * There is one scope: its pixel buffers are static (about 300 KB, for the
 * tallest picture). */
#ifndef UI_SCOPE_H
#define UI_SCOPE_H

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "scope_look.h"

#define UI_SCOPE_HEAD_H  14             /* the header strip */
#define UI_SCOPE_AXIS_H  16             /* the frequency labels */
#define UI_SCOPE_HEIGHT  117            /* the height when the layout gives none */
#define UI_SCOPE_ROWS_MAX 160           /* the most rows a picture can have */
#define UI_SCOPE_SPOTS   12

/* UI_SCOPE_3D: the last sweeps in perspective (scope3d.h), in the
 * spectrum's place and size, with the frequency axis under the front */
enum ui_scope_show { UI_SCOPE_BOTH, UI_SCOPE_SPECTRUM, UI_SCOPE_WATERFALL, UI_SCOPE_3D, UI_SCOPE_SHOWS };

struct ui_spot {                        /* a label over a signal */
    uint32_t hz;
    const char *text;                   /* copied */
    uint32_t colour;
    int rank;                           /* where labels collide, the higher shows (ui/lanes.h) */
    int tap;                            /* > 0: a touch on it calls ui_scope_on_spot_tap's @cb with this */
};

lv_obj_t *ui_scope_create(lv_obj_t *parent, int y);
/* Where it goes: top @y and height @h normally, top @expd_y enlarged
 * (the same bottom); @expd_y 0: no larger size */
void ui_scope_set_geometry(lv_obj_t *scope, int y, int h, int expd_y);
/* Enlarged or not, and which pictures */
void ui_scope_set_view(lv_obj_t *scope, bool expd, enum ui_scope_show show);
/* What the width shows: the window's centre and span, Hz; @fixed: FIX
 * (the corners show the edge frequencies), else CENTER. A new centre in
 * CENTER with the same span moves the 3D view's history with the window
 * (scope3d_shift); any other change starts it again. */
void ui_scope_set_span(lv_obj_t *scope, uint32_t centre, uint32_t span, bool fixed);
/* The station's frequency: the marker */
void ui_scope_set_tuning(lv_obj_t *scope, uint32_t hz);
/* The receive passband, Hz from the station's frequency (@lo_hz >=
 * @hi_hz: none), and its filter's name for the flag at its front (0 or
 * "": no flag): the 3D view shows it as a lighter lane running back */
void ui_scope_set_passband(lv_obj_t *scope, int lo_hz, int hi_hz, const char *name);
/* Labels over signals (at most UI_SCOPE_SPOTS; 0 none), each centred on
 * its frequency, in rows that keep them apart (ui_lanes; where they
 * collide, the higher rank): along the top of the spectrum (of the
 * waterfall when it is alone), in the 3D view just over the front
 * sweep's full-scale height. As many rows as fit in half the picture,
 * 1 to 3. A label off the window is not shown. */
void ui_scope_set_spots(lv_obj_t *scope, const struct ui_spot *spots, int n);
/* a touch on a label given a tap number (ui_spot.tap > 0) calls @cb
 * with that number; the others take no touch (it goes to the scope) */
void ui_scope_on_spot_tap(lv_obj_t *scope, void (*cb)(int tap));
/* a touch on the header's CENTER / FIX chip calls @cb */
void ui_scope_on_mode_tap(lv_obj_t *scope, void (*cb)(void));
/* a touch on the header's view chip (left, by PEAK: "SP+WF", "SPEC",
 * "WF", "3D", the view shown) calls @cb */
void ui_scope_on_view_tap(lv_obj_t *scope, void (*cb)(void));
/* the chip's place on the screen, for the tests that touch it */
#define UI_SCOPE_VIEW_CHIP_X 52
/* a touch on the header's grid text ("Grid 50k/10dB") calls @cb */
void ui_scope_on_grid_tap(lv_obj_t *scope, void (*cb)(void));
/* The scale (ui/scope_scale.h): REF @ref_db, -20..20, and @db_row the
 * grid's dB a row (0: 10). Every view; the lines from then on. */
void ui_scope_set_scale(lv_obj_t *scope, int ref_db, int db_row);
/* The 3D view's auto look (scope3d.h): the levels over each line's
 * noise floor (REF and the grid's dB on top), the floor dark, and a
 * yellow peak trace over the front; off, the levels as the other views
 * have them. The header's left chip reads AUTO with it in 3D; a touch
 * on the chip in the 3D view calls @cb (ui_scope_on_auto_tap). */
void ui_scope_set_auto(lv_obj_t *scope, bool on);
void ui_scope_on_auto_tap(lv_obj_t *scope, void (*cb)(void));
/* What the MULTI knob sets now, shown highlighted in the header in place
 * of the grid text: UI_SCOPE_ADJ_* */
enum { UI_SCOPE_ADJ_NONE, UI_SCOPE_ADJ_REF, UI_SCOPE_ADJ_ROW };
void ui_scope_set_adjusting(lv_obj_t *scope, int what);
/* SCOPE SET's choices (scope_look.h): the waterfall's from the next line on */
void ui_scope_set_look(lv_obj_t *scope, const struct scope_look *look);
/* Enlarged, and over the soft keys too, to the screen's foot */
void ui_scope_set_full(lv_obj_t *scope, bool full);
/* SPLIT: where the transmitter is, a red line; 0 none. A marker that is off
 * the window shows as an arrow at that edge ("< RX", "TX >") */
void ui_scope_set_tx(lv_obj_t *scope, uint32_t hz);
/* A new line of @n levels across the window (any n; resampled to the width) */
void ui_scope_push(lv_obj_t *scope, const uint8_t *levels, int n);
/* Back to "no data": clears both pictures and the peak hold, shows @note
 * (0: "NO SCOPE DATA") */
void ui_scope_clear(lv_obj_t *scope, const char *note);
/* The header's middle, between the view chip and CENTER / FIX: an empty box (on
 * top of the title) for another's text, such as a DV call; hide the title
 * while it is used */
lv_obj_t *ui_scope_middle(lv_obj_t *scope);
void ui_scope_show_title(lv_obj_t *scope, bool on);

#endif
