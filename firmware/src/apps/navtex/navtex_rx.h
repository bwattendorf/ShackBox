/* NAVTEX's messages (navtex_rx.c): what the decoder (navtex_dec.c: shackbox-modes' include/shackbox_navtex.h) hands over when a
 * message ends, kept in a list (navtex_msg.h) while the radio is on, and
 * written to the card as \IC-705\NAVTEX\B1B2B3B4.TXT.
 *
 * ITU-R M.540-2 Annex II § 2.1.4: a message already received well is not
 * printed again. The decoder marks such a repeat; it is counted here and
 * not kept again. Messages numbered 00 are never repeats.
 *
 * The card (the remote task, its owner: navtex_rx_poll, the app's card_poll): AUTO SAVE (on at start) writes each message as it comes;
 * SAVE writes the one shown. A file of that name already there (the same
 * message heard another day) is left alone: the next free name with a
 * letter added (OA01A.TXT ..) is used.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef NAVTEX_RX_H
#define NAVTEX_RX_H

#include <stdint.h>
#include "navtex_msg.h"
#include "shackbox_navtex.h"
#include "sd_paths.h"


struct navtex_rx_status {
    int n;                              /* messages kept */
    uint32_t seq;                       /* changes when the list or a message's state does */
    int repeats;                        /* repeats heard and not kept again */
    int autosave;                       /* AUTO SAVE on */
    int busy;                           /* a save asked, not yet done */
    int error;                          /* the last card job's E_ code, 0 fine */
    char note[48];                      /* the last card job, in words */
};

/* the dig task: a message ended (@text m->len bytes), heard on @hz */
void navtex_rx_heard(const struct sbx_navtex_msg *m, const char *text, uint32_t hz);

/* any task */
void navtex_rx_status(struct navtex_rx_status *s);
/* message @i (0 the oldest .. n - 1): its entry, and its text into @text
 * (@cap bytes, NUL-ended, cut to fit); 0, or -1 if there is no such */
int navtex_rx_get(int i, struct navtex_entry *e, char *text, int cap);
/* the indexes of the messages the filter shows, newest first (room for
 * NAVTEX_LIST); how many */
int navtex_rx_shown(uint32_t stations, uint32_t subjects, int *out);
void navtex_rx_save(uint32_t id);       /* SAVE: message @id to the card */
void navtex_rx_autosave(int on);
void navtex_rx_clear(void);             /* the list emptied (not the card) */

/* the remote task, between transfers: the saves asked */
void navtex_rx_poll(void);

#endif
