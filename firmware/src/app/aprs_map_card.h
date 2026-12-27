/* Street map behind the APRS radar: the card and buffer glue (RC1 job 11).
 *
 * The remote task (the card's owner, main.c card_poll) scans
 * \SHACKBOX\MAPS\*.O7M, lends an RGB565 buffer from the heap while the
 * overlay is wanted, and draws the street map into it with aprs_map.c for
 * the radar's view. The APRS page (GUI task) asks it to show or stop, hands
 * it the radar's current view, and points an lv_canvas at the buffer.
 *
 * Only the pointers and the small file index live in .bss; the buffer, the
 * reader's read-ahead and the per-file sectors are all in the lent block,
 * so nothing is held when the overlay is off ("within the RAM that is
 * free"). If the heap cannot spare the block the overlay simply does not
 * show and the radar is unchanged. Receive only: nothing keys or touches
 * transmit. Not host-tested (card + RTOS); aprs_map.c, which it calls, is.
 */
#ifndef APRS_MAP_CARD_H
#define APRS_MAP_CARD_H

#include <stdint.h>
#include "aprs_map.h"                   /* struct aprs_map_result */

/* GUI task: want the overlay at @w x @h (the radar window). Idempotent. The
 * remote task takes the buffer on its next pass; aprs_map_card_buffer()
 * answers once it is ready. */
void aprs_map_card_open(uint16_t w, uint16_t h);

/* GUI task: stop the overlay. Delete the lv_canvas that points at the
 * buffer BEFORE calling this; the remote task then frees the block. */
void aprs_map_card_close(void);

/* GUI task: the radar's view this frame (aprs_snap: fix, our place, the
 * scale). A changed view marks a redraw for the next remote pass. */
void aprs_map_card_view(int fix, int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px);

/* GUI task: the RGB565 buffer to point the canvas at and its size, or 0
 * until the remote task has taken it. Valid until aprs_map_card_close(). */
uint16_t *aprs_map_card_buffer(uint16_t *w, uint16_t *h);

/* GUI task: bumps on each redraw (invalidate the canvas when it changes). */
uint32_t aprs_map_card_gen(void);

/* GUI task: the last draw's result (has_map, damaged, credit) for the note.
 * out may not be NULL. */
void aprs_map_card_status(struct aprs_map_result *out);

/* remote task only (main.c card_poll): take/free the block, scan, render. */
void aprs_map_card_poll(void);

/* The overlay's saved on/off (settings byte 1012, pad_j11[0]: 1 ON, every
 * other value OFF — the safe default). Any task. */
int aprs_map_overlay_on(void);
void aprs_map_overlay_set(int on);      /* saved; the console toggle */

#endif
