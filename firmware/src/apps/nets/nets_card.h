/* The NETS app's card side (nets_card.c): the net list read from
 * \SHACKBOX\CONFIG\NETS.CSV into the library's list (shackbox_netfinder.h),
 * and the app's clock (nets_clock.h). Receive only: nothing here keys,
 * tunes or writes the card.
 *
 * The list is read once by the remote task (the card's owner) at
 * nets_card_ready(); after that the gui task only reads it (one task at a
 * time, as the C interface asks), so the work handle is given to the UI
 * only once nets_card_loaded() is 1. A missing, empty or damaged file is a
 * plain state (nets_card_file_error), never a crash. */
#ifndef NETS_CARD_H
#define NETS_CARD_H

#include <stdint.h>

/* nets_card_file_error() */
enum {
    NETS_FILE_OK,
    NETS_FILE_NO_CARD,
    NETS_FILE_NO_FILE,
    NETS_FILE_TOO_BIG,                  /* over SBX_NET_MAX nets, or a read error */
    NETS_FILE_NO_MEM,                   /* the work memory could not be made */
};

/* the remote task, before the scheduler: the clock's base from the
 * hand-over (ShackBox's UTC) */
void nets_card_start(void);
/* the remote task, once the card is open: read NETS.CSV into the list */
void nets_card_ready(void);

/* 1 once the read has finished (the UI may use the list from then on) */
int nets_card_loaded(void);
/* the work handle for the list, 0 until it is made and loaded */
void *nets_card_work(void);
int nets_card_file_error(void);
void nets_card_counts(uint32_t *added, uint32_t *folded, uint32_t *errors);

/* the gui task: the UTC now (Unix seconds, 0 not known) from the clock and
 * the GPS; the local UTC offset in minutes east of UTC (SET > Time Set) */
uint32_t nets_card_now_utc(void);
int nets_card_offset_min(void);
/* set the list's "radio local" zone to the radio's current offset, so
 * TZ_RADIO nets are timed in it (gui task, after loaded) */
void nets_card_apply_zone(void);

#endif
