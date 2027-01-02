/* SCAN > SCANNER's SOURCE: the built-in receive sets and the band between
 * two frequencies (scanner_sets.c). Receive only: lists of where to
 * listen, from published band plans, each with its source beside it. Not
 * a list of stations: no repeater, agency or place is in it. */
#ifndef SCANNER_SETS_H
#define SCANNER_SETS_H

#include "scanner.h"

/* the sets; the numbers are kept in the settings (SCNR_SRC_SET + one) */
enum { SCNR_SET_2M, SCNR_SET_70CM, SCNR_SET_WX, SCNR_SET_MARINE, SCNR_SET_AIR, SCNR_SET_FRS, SCNR_SET_PMR, SCNR_SET_N };
/* whose band plan */
enum { SCNR_PLAN_AMERICAS, SCNR_PLAN_EUROPE, SCNR_PLAN_JAPAN };

/* the set's name ("2 m FM"), or 0 when @plan has no such set */
const char *scanner_set_name(int set, int plan);
/* the set into @l (emptied first): its channels, 0 when @plan has none.
 * @can_tune as scanner_rd_init's: a channel it refuses is left out */
int scanner_set_list(struct scanner_list *l, int set, int plan, int (*can_tune)(uint32_t hz));
/* the sets of @which (bit SCNR_SET_*) that @plan has, a part each (scanner_from_*,
 * its id SCNR_LISTS + SCNR_SET_*), after the lists in @l: how many channels.
 * The last parts of a list: nothing can be added after their bands. */
int scanner_sets_add(struct scanner_list *l, unsigned which, int plan, int (*can_tune)(uint32_t hz));

/* what the receiver is specified for and the scanner may be given by hand:
 * 0.03-200 and 400-470 MHz, never cellular */
int scanner_rx_range(uint32_t hz);

/* "144-146", "144.5 - 145.5/12.5" (MHz, MHz, kHz) into @s's lo, hi and
 * step3 (no step: scanner_band_step): 0, or -1, @s as it was: not that,
 * the edges the wrong way or not both in one of the receiver's ranges, or
 * more than SCNR_BAND_CH channels */
int scanner_band_parse(const char *t, struct scanner_src *s);
uint32_t scanner_band_step(uint32_t lo);        /* in thirds of a hertz */
/* @s's band as it is typed: "144.000-146.000/12.5"; "" none */
void scanner_band_text(char *t, int size, const struct scanner_src *s);
/* the mode @s's band is scanned in when the radio is in @mode: AM in the
 * airband, else @mode if a scanner takes it, else FM */
int scanner_band_mode(uint32_t lo, int mode);
/* @s's band into @l (emptied first): its channels, or 0 */
int scanner_band_list(struct scanner_list *l, const struct scanner_src *s);

#endif
