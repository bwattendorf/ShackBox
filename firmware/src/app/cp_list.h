/* The code plug's lists for MENU > DIGITAL > CODE PLUG (cp_list.c; the
 * page is cp_ui.c; docs/CODEPLUG.md "On the radio"): its zones, a zone's
 * channels (or all of them), a site's channels (the modes it carries),
 * the stations whose callsign starts with what was typed, and the
 * channels nearest a position; and one channel whole, to tune to it.
 *
 * As rptdir_file.h: the GUI task asks (cp_list_ask), the remote task, the
 * card's owner, answers at its next turn (cp_list_poll: a handful of block
 * reads through cp_card's reader), and the GUI task takes the answer once
 * cp_list_state() is CPL_DONE (cp_list_take). One question at a time; a
 * list is CP_LIST_ROWS rows from @skip (paged). Nothing is allocated: the
 * answer is kept here (about 0.8 KB) and copied out.
 *
 * Nothing here tunes or transmits: picking a channel is cp_tune.h's. */
#ifndef CP_LIST_H
#define CP_LIST_H

#include <stdint.h>
#include "shackbox_codeplug.h"

#define CP_LIST_ROWS 8
#define CP_LIST_TEXT 64                 /* a row's text, its NUL counted */
#define CP_LIST_PREFIX 11               /* a callsign prefix as kept: 10 and the NUL */
#define CP_LIST_NEAR_MAX 32             /* sbx_cp_near's most */

/* what is asked */
enum {
    CPL_ZONES,                          /* the zones (row 0 of the first page: "all channels") */
    CPL_ZONE,                           /* zone @index's channels */
    CPL_ALL,                            /* every channel, in number order */
    CPL_SITE,                           /* site @text's channels */
    CPL_CALLS,                          /* the stations from prefix @text ("" all), by callsign */
    CPL_NEAR,                           /* the channels nearest @lat_e6, @lon_e6 */
    CPL_CHANNEL,                        /* channel number @index, whole (cp_list_take_channel) */
    CPL_KINDS
};

/* the state of the question */
enum {
    CPL_IDLE,                           /* nothing asked, or the answer taken */
    CPL_BUSY,                           /* asked: the remote task's next turn */
    CPL_DONE,                           /* answered: cp_list_take */
    CPL_NOPLUG,                         /* no code plug ready (cp_card_state) */
    CPL_FAULT,                          /* the card or the file said no */
};

/* what a row is, for a touch on it */
enum { CPR_ALL, CPR_ZONE, CPR_CHANNEL, CPR_PERSON };

struct cp_ask {
    uint8_t kind;                       /* CPL_* */
    uint32_t index;                     /* CPL_ZONE: the zone's index; CPL_CHANNEL: the channel number */
    uint32_t skip;                      /* the first row wanted (a page: CP_LIST_ROWS) */
    char text[CP_LIST_PREFIX];          /* CPL_SITE: the site's callsign; CPL_CALLS: the prefix */
    int32_t lat_e6, lon_e6;             /* CPL_NEAR */
};

struct cp_row {
    uint8_t what;                       /* CPR_* */
    uint16_t ch;                        /* CPR_CHANNEL: its number; CPR_ZONE: the zone's index */
    char text[CP_LIST_TEXT];
};

struct cp_list {
    uint8_t kind;                       /* as asked */
    uint32_t skip;
    uint32_t total;                     /* rows in the whole list; 0 not known (CPL_CALLS) */
    int n;                              /* rows here */
    int more;                           /* rows after these */
    char title[CP_LIST_TEXT];           /* CPL_ZONE: the zone's name; CPL_SITE: the site's call */
    struct cp_row row[CP_LIST_ROWS];
};

/* the GUI task: 0 asked, -1 one is under way (ask again later) */
int cp_list_ask(const struct cp_ask *a);
int cp_list_state(void);
/* once CPL_DONE: the answer into @out, the state CPL_IDLE; -1 none */
int cp_list_take(struct cp_list *out);
int cp_list_take_channel(struct sbx_cp_channel *out);
/* the page closed: a question under way dropped, an answer let go */
void cp_list_cancel(void);

/* one channel, beside the page's questions (cp_tune.c, coming back to it):
 * number @ch asked for at the first call; CPL_BUSY until known (the file
 * still being checked too), then CPL_DONE and *@out, CPL_NOPLUG (no code
 * plug) or CPL_FAULT (not in it), once. The GUI task */
int cp_list_one(uint16_t ch, struct sbx_cp_channel *out);
void cp_list_one_cancel(void);

/* the remote task, between transfers, after cp_card_poll */
void cp_list_poll(void);

/* a channel as a row: "  4 Q1RPT REF       145.1300 DV  -0.600"; the
 * shift as "+5.000" or "-0.600" (MHz), "split 147.0000", "RX only" for a
 * channel whose TX is off, nothing for simplex */
void cp_list_channel_text(const struct sbx_cp_channel *c, char *out, int size);
const char *cp_list_mode_name(int mode);        /* "FM", "DMR", ...; "?" */

#endif
