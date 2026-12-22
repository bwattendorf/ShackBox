/* The start screen (splash.c): \IC-705\SPLASH.BMP on the card, if it is
 * there, over everything for SPLASH_MS while the program starts, then
 * its memory given back. A 480 x 272 BMP, 16-bit (5-6-5 or 5-5-5) or
 * 24-bit, uncompressed, top or bottom row first (app/sstv_pic.h's
 * reader; tools/png2bmp.py makes one). SET > Display > Start screen OFF
 * (struct settings splash_off) leaves it out, and so does the way back
 * from an app (apps_back): APP.BIN starts again then, but the radio
 * does not. Read into the heap (about
 * 260 KB, asked with heap_room first): no room, another size or not a
 * BMP the reader takes, and it is left out with a line in the log; no
 * file, nothing. A touch takes it away sooner.
 *
 * The start's order: the gui task keeps the screen dark until
 * splash_load has finished (picture read, no file, OFF, or not read),
 * SPLASH_WAIT_MS at most, so the first lit frame is the picture (or the
 * main screen when there is none), never the main screen, then the
 * picture, then the main screen again. A picture read only after the
 * screen lit without it (the wait ran out: a slow card, a busy start)
 * is dropped, never shown over the main screen (splash_too_late). */
#ifndef APP_SPLASH_H
#define APP_SPLASH_H

#include "sd_paths.h"

#define SPLASH_W    480
#define SPLASH_H    272
#define SPLASH_MS   2000
#define SPLASH_MAX_FILE (600 * 1024)    /* a bigger file is not one of these */
#define SPLASH_WAIT_MS 3000             /* the dark screen's limit: a slow card never holds the start */

#include <stdint.h>

/* 1 while the gui task should keep the screen dark: splash_load not
 * finished (@settled 0) and @waited_ms less than SPLASH_WAIT_MS */
static inline int splash_hold(int settled, uint32_t waited_ms)
{
    return !settled && waited_ms < SPLASH_WAIT_MS;
}

/* 1 when a picture read now must not be shown: the screen has lit
 * (@lit) and the picture is not already up (@shown 0), so it would come
 * between the main screen and the main screen again */
static inline int splash_too_late(int lit, int shown)
{
    return lit && !shown;
}

/* the remote task, once the card is open and the settings read */
void splash_load(void);
/* 1 once splash_load has finished, whatever came of it (any task) */
int splash_settled(void);
/* the gui task, every tenth: the picture shown once read, then taken
 * away and freed */
void splash_poll(void);
/* the gui task, once the LCD is first lit: from then on a picture read
 * late is dropped (splash_too_late) */
void splash_lit(void);

#endif
