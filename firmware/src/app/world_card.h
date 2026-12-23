/* WORLD.MAP from the card into the caller's own buffers (world_card.c),
 * with no heap: for the apps (apps/kit, docs/APPS.md), which have none of
 * ShackBox's FreeRTOS heap. ShackBox's own CLOCK page reads the same file
 * through world_file.h, from the heap.
 *
 * The file is found as world_file.c finds it (\SHACKBOX\MAPS, else
 * \IC-705), read whole into @file (@room bytes, whole sectors: a multiple
 * of 512) and checked by world_map.h's wmap_parse (the size, the header,
 * the palette, the runs and the CRC-32). A file longer than @room or than
 * WMAP_MAX is refused unread. The card's owner (the remote task) calls it.
 *
 * @px (WMAP_BYTES) is written while the file is parsed, so a refused file
 * may leave it part written: hand it to the screen only on WCARD_OK. */
#ifndef WORLD_CARD_H
#define WORLD_CARD_H

#include <stdint.h>
#include "world_map.h"

/* the file's buffer an app keeps: 16 KB, about three times today's map
 * (5,620 bytes) */
#define WCARD_ROOM  (32 * 512)

enum {
    WCARD_OK = 0,
    WCARD_NOCARD = 1,                   /* no card, or no \IC-705 */
    WCARD_NOFILE = 2,                   /* no WORLD.MAP */
    WCARD_BIG = 3,                      /* longer than @room or WMAP_MAX: not read */
    WCARD_READ = 4,                     /* the card failed while reading it */
    /* below 0: wmap_parse's WMAP_E_* (a bad file) */
};

/* WCARD_OK and @px / @info filled, or why not; *@size the file's size
 * when found (0 not) */
int wcard_load(uint8_t *file, uint32_t room, uint8_t *px, struct wmap_info *info, uint32_t *size);
/* a short note for the map: "" for WCARD_OK, "WORLD map file missing", ... */
const char *wcard_note(int r);

#endif
