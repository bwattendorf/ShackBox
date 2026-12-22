/* The hand-over between ShackBox (APP.BIN) and an app (docs/APPS.md): what
 * the radio was doing when ShackBox started an app, so that when the app
 * ends ShackBox comes back as it was left (the frequency, the mode, the
 * page), which app was asked for, and ShackBox's UTC at the hand-over (an
 * app has no clock of its own until its GPS has the time again).
 *
 * Kept in RAM that no program uses and that BOOT.BIN leaves alone
 * (board.h RAM_HANDOVER, beside the copy loop and the log), so it lives
 * from one program to the next without the card; a power-off loses it,
 * and then ShackBox starts as after any power-on (the settings on the
 * card hold the frequency and mode too: ShackBox saves them before it
 * hands over). Taken once: handover_take() wipes it, so a later restart
 * does not open the page again.
 *
 * Pure: the caller passes the block (the host tests a struct of their
 * own; the radio HANDOVER below). */
#ifndef HANDOVER_H
#define HANDOVER_H

#include <stdint.h>
#include "board.h"

#define HANDOVER_MAGIC   0x4F444E48u    /* "HNDO" */
#define HANDOVER_VERSION 2              /* 2: utc */
#define HANDOVER_APP_MAX 12             /* an 8.3 file name */

struct handover {
    uint32_t magic;
    uint16_t version, size;             /* sizeof (struct handover) */
    uint32_t hz;                        /* the frequency ShackBox was on */
    uint8_t mode;                       /* radio.h RADIO_* + 1; 0 none */
    uint8_t page;                       /* menu_nav.h enum page to open again; 0 none */
    uint8_t pad[2];
    char app[HANDOVER_APP_MAX + 1];     /* the app's file name, in \IC-705\APPS */
    uint8_t pad2[3];
    uint32_t utc;                       /* Unix seconds at the hand-over; 0 not known */
    uint32_t crc;                       /* CRC-32 of everything before it */
};

/* the block on the radio */
#ifdef SIM
extern struct handover sim_handover;    /* sim/sim_main.c: no RAM_HANDOVER on a PC */
#define HANDOVER (&sim_handover)
#else
#define HANDOVER ((struct handover *)RAM_HANDOVER)
#endif

/* fill @h: ShackBox at @hz in @mode (RADIO_* + 1, 0 none) on @page, going
 * to @app, the time @utc (Unix seconds, 0 not known). 0, or -1 (nothing
 * written) if @app is not an app's file name (app_image_name_ok) */
int handover_put(struct handover *h, uint32_t hz, int mode, int page, const char *app, uint32_t utc);
/* 1 and @out a copy, if @h holds a whole hand-over; 0 if not (power-on,
 * a damaged one). Either way @h is wiped: it is taken once. */
int handover_take(struct handover *h, struct handover *out);
/* as handover_take, but @h is left as it is: for the app, which reads the
 * hand-over (its UTC) and leaves it for ShackBox's way back */
int handover_peek(const struct handover *h, struct handover *out);

#endif
