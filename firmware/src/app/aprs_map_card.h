/* The street map under the full-screen APRS map: the card and buffer glue.
 *
 * The remote task (the card's owner, main.c card_poll) scans
 * \SHACKBOX\MAPS\*.O7M and draws the street map for the view asked into a
 * buffer of its own (a byte a pixel, aprs_map.c). When a drawing is whole
 * the page (GUI task) takes it into the RGB565 picture its lv_canvas shows,
 * so a map being read from the card is never seen half drawn, and the one
 * before stays under the finger meanwhile.
 *
 * Only the pointers live in .bss; both buffers, the reader's read-ahead,
 * the drawing's result and the per-file sectors are one block from the
 * heap (about 400 kB for the whole screen), given back when the map
 * closes. If the heap cannot spare it there are no streets, and the
 * stations are shown all the same. Receive only: nothing keys or touches
 * transmit. Not host-tested (card + RTOS); aprs_map.c, which it calls, is.
 */
#ifndef APRS_MAP_CARD_H
#define APRS_MAP_CARD_H

#include <stdint.h>
#include "aprs_map.h"                   /* struct aprs_map_result */

/* GUI task: want the street map, @w x @h. Idempotent. The remote task
 * takes the block on its next pass; aprs_map_card_buffer() answers then. */
void aprs_map_card_open(uint16_t w, uint16_t h);

/* GUI task: no more. Take the lv_canvas off the buffer BEFORE calling
 * this; the remote task then frees the block. */
void aprs_map_card_close(void);

/* GUI task: the view wanted, its centre and scale. One a pixel or more
 * from the last is drawn on the remote task's next pass. */
void aprs_map_card_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px);

/* GUI task: the RGB565 picture to point the canvas at and its size, or 0
 * until the remote task has taken it. Valid until aprs_map_card_close(). */
uint16_t *aprs_map_card_buffer(uint16_t *w, uint16_t *h);

/* a drawing: the view it is of, and what became of it */
struct aprs_map_pic {
    int32_t lat, lon;
    uint32_t mpp;
    struct aprs_map_result r;
};
/* GUI task: 1 a new drawing is whole; it is now in the picture, and @out
 * says of what. 0 none since */
int aprs_map_card_take(struct aprs_map_pic *out);
/* the last open found no room in the heap */
int aprs_map_card_no_room(void);

/* remote task only (main.c card_poll): take/free the block, scan, render. */
void aprs_map_card_poll(void);

/* The APRS page opens on the map, where it was left (settings byte 1012,
 * pad_j11[0]: 1 the map, every other value the list). Any task. */
int aprs_map_first(void);
void aprs_map_first_set(int on);        /* saved */

/* the remote task: a map was written on the card (remote/transfer.c): the
 * folder looked at again and the picture drawn again, if the map is open */
void aprs_map_card_rescan(void);

#endif
