/* MENU > DIGITAL > POTA's contacts, spots and self-spot queue, between
 * the page (the GUI task) and the card (the remote task, its owner):
 * pota_card.c. The logic is pota.c and pota_spot.c.
 *
 * Where the files go: fs/sd_paths.h's SDP_POTA, \SHACKBOX\LOGS\POTA (with
 * no \SHACKBOX, \IC-705\POTA as before); an older card's \IC-705\POTA is
 * still read, and a file there (the day's log, the queue) is added to
 * where it is, so a day is never split. Each contact is added to its file as it is
 * logged (A<yymmdd><k>.ADI an activation, H<yymmdd>.ADI the day's hunted
 * contacts: pota.h), so a power cut loses at most the one being written.
 *
 * The page asks; the remote task does it at its next turn (pota_card_poll,
 * from app/main.c's card_poll). Every function but pota_card_poll is for
 * the GUI task.
 *
 * RAM: the contacts kept (POTA_LOG_N) and the spot list are taken from
 * the heap when the page opens (pota_card_open, page_mem_take) and given
 * back when it closes; while it is closed only the contacts still to be
 * written (POTA_CARD_PEND) and the self-spots to queue stay, so they still
 * reach the card. Without the page open, the functions below answer
 * "none" (no contacts, no spots, 0 counted) and logging is refused.
 *
 * POTA activations go through shackbox-modes' activator (shackbox_pota.h,
 * docs/cloud/pota-activator.md): its log, lent with the page's lists
 * (about 36 KB more of the heap while the page is open), is made again
 * from the contacts kept whenever they change, and gives the count toward
 * the 10 and the dupe check by POTA's rule (call, band, mode or submode,
 * UTC day, our park, their park). SOTA's stay pota.c's.
 * A contact's my_ref may be a two-fer ("US-1234,US-5678") and its
 * their_ref park to park's parks of theirs: pota_card_log keeps and
 * writes one row per park of ours and park of theirs, each in its own
 * park's file of the day (A<yymmdd><k>.ADI), so each park has one upload
 * file a day. Nothing here transmits or touches the network. */
#ifndef POTA_CARD_H
#define POTA_CARD_H

#include <stdint.h>
#include "park_near.h"
#include "pota.h"
#include "pota_spot.h"

#define POTA_CARD_PEND     8            /* contacts waiting for the card at most (rows) */
#define POTA_CARD_PARKS    2            /* parks in a two-fer, or of theirs park to park */
#define POTA_CARD_SELF     (-1)         /* pota_card_dupe: their call is ours (not logged) */
#define POTA_SPOT_FILE_MAX (64 * 1024)  /* a spot list read at most (the rest left) */
#define POTA_ADIF_FILE_MAX (48 * 1024)  /* an ADIF file read at most */

/* the page's lists from the heap: 0, or -1 no room (the page says
 * HEAP_NO_ROOM and does nothing else); pota_card_close gives them back */
int pota_card_open(void);
void pota_card_close(void);
int pota_card_is_open(void);

/* the contacts of UTC day @date (YYYYMMDD) read again from the card, the
 * ones in RAM replaced by them (and those not yet written) */
void pota_card_load(uint32_t date);
/* contact @q kept and written to its file, with @my_call (STATION_CALLSIGN,
 * may be ""): 0; -1 the page is not open, or the RAM list or the card's
 * queue is full; -2 not a contact (pota_qso_ok) */
int pota_card_log(const struct pota_qso *q, const char *my_call);
/* the count of @ref (one park, or summit) on UTC @date; whether @q (its
 * my_ref one park or a two-fer, their_ref empty or their parks) would be
 * a dupe: 1, 0, or POTA_CARD_SELF (POTA: their call is ours). POTA's from
 * the library, SOTA's from pota.h */
int pota_card_count(int prog, const char *ref, uint32_t date);
int pota_card_dupe(int prog, const struct pota_qso *q);
/* our call (STATION_CALLSIGN), for POTA's "a station cannot work itself" */
void pota_card_station(const char *call);
/* @list ("US-1234", "US-1234,US-5678") split into @out: the number of
 * references (0 for ""), or -1 more than @max or one too long */
int pota_card_split(const char *list, char out[][POTA_REF_MAX + 1], int max);

/* Park names from POTA_PARKS_FILE (PARKS.CSV, your own list: sorted CSV,
 * docs/POTA_SOTA.md) in the POTA folder, looked up by the card's task
 * with the library (sbx_pota_park_find, a few sectors read, never the
 * whole file): the parks of @list asked; pota_card_park gives the state
 * (POTA_PARK_*) and park @i's answer into *@out (when there). */
enum { POTA_PARK_NONE, POTA_PARK_LOOKING, POTA_PARK_DONE, POTA_PARK_NOCARD, POTA_PARK_NOFILE, POTA_PARK_NOMEM,
       POTA_PARK_BAD };
struct pota_park_name {
    char ref[POTA_REF_MAX + 1];
    int found;                          /* 1 in the file, 0 not */
    char name[49], location[25], grid[9];
};
void pota_card_park_ask(const char *list);
int pota_card_park(int i, struct pota_park_name *out, int *err);
/* The places of program @prog nearest to @lat, @lon (degrees x 10^6), from
 * your own list in the POTA folder: PARKS.CSV, SUMMITS.CSV or WWFF.CSV
 * (park_near.h). Read a part at a time, so the card stays usable; a second
 * ask starts afresh, the page closing ends it. */
enum { POTA_NEAR_NONE, POTA_NEAR_LOOKING, POTA_NEAR_OK, POTA_NEAR_NOCARD, POTA_NEAR_NOFILE, POTA_NEAR_NOMEM,
       POTA_NEAR_BAD };                 /* BAD: no heading line, or the card failed */
const char *pota_card_near_file(int prog);
void pota_card_near_ask(int prog, int32_t lat_e6, int32_t lon_e6);
int pota_card_near(int *n, int *percent);       /* POTA_NEAR_*, how many, how far through */
int pota_card_near_row(int i, struct park_near_row *out);       /* 1, or 0 none */
/* contact @i, 0 the newest, into *@q: 1, or 0 none */
int pota_card_recent(int i, struct pota_qso *q);
/* a self-spot added to the queue file (POTA_QUEUE_FILE): 0, -1 full or bad */
int pota_card_queue(const struct pota_selfspot *s);

/* the spot list of @prog read from the card (POTASPOT.JSN, SOTASPOT.JSN) */
void pota_card_spots_ask(int prog);
enum { POTA_SPOTS_NONE, POTA_SPOTS_READING, POTA_SPOTS_OK, POTA_SPOTS_NOCARD, POTA_SPOTS_NOFILE,
       POTA_SPOTS_NOMEM };
/* the list's state (POTA_SPOTS_*), its length into *@n, and whether its
 * text was damaged after them into *@bad */
int pota_card_spots(int *n, int *bad);
/* spot @i (0 the newest) into *@out: 1, or 0 none */
int pota_card_spot(int i, struct pota_spot *out);

/* changes with every change above, for the page to redraw */
uint32_t pota_card_seq(void);
/* the last thing to tell (a card error, what was written), "" none */
void pota_card_note(char *out, int size);

/* the remote task, as the card's owner */
void pota_card_poll(void);

#endif
