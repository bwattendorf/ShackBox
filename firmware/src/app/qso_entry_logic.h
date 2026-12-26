/* The pure logic of the one-touch entry card (app/qso_entry.c), split out so
 * the host test (tests/test_qso_entry.c) drives it with no LVGL, no radio and
 * no card: the draft a page hands in, how it maps a radio mode to an ADIF
 * mode and submode, how the PATH becomes a PROP_MODE, how a draft becomes the
 * record qso_save writes, and whether a draft is a duplicate of a recent
 * contact. Nothing here keys, tunes or reads the card. See
 * docs/LOGGING_DESIGN.md C1.3 and C1.4. */
#ifndef QSO_ENTRY_LOGIC_H
#define QSO_ENTRY_LOGIC_H

#include <stdint.h>
#include "shackbox_logj.h"

/* How the contact was carried, the fourth value the PATH key steps through
 * (docs/LOGGING_DESIGN.md C1.3). It becomes the ADIF PROP_MODE: Direct none,
 * Repeater RPT, Internet INTERNET, Satellite SAT (with SAT_NAME). */
enum { QSO_PATH_DIRECT, QSO_PATH_RPT, QSO_PATH_INET, QSO_PATH_SAT, QSO_PATH_N };

/* A draft contact a page hands to qso_offer. The strings are the card's own
 * buffers; qso_entry.c keeps the copy the card edits, and builds the record
 * from it on SAVE. @hz and @mode are what the radio (or the app) was on; the
 * card shows them and the operator does not edit them here. Reports default
 * to the mode's usual value when a page leaves them empty. */
struct qso_draft {
    char call[16];
    char grid[9];
    char state[8];
    int  state_guess;        /* the state is a guess: the card shows "?" by it */
    char name[20];
    char rst_sent[8];
    char rst_rcvd[8];
    char their_park[16];     /* POTA/SOTA/WWFF references the operator is working */
    char their_sota[12];
    char my_park[16];        /* the operator's own activation reference, if any */
    char county[24];
    char iota[10];
    char sig[12];            /* a special-interest group (SIG) and its info */
    char sig_info[20];
    char comment[48];
    char pwr[6];             /* transmit power in watts, as text; "" none */
    int  path;               /* QSO_PATH_* */
    char sat_name[12];       /* with QSO_PATH_SAT */
    uint32_t hz;             /* the transmit frequency, Hz */
    int  mode;               /* RADIO_* (drivers/radio.h) */
    char adif_mode[10];      /* set for a data mode the radio has no RADIO_* for
                              * (FT8, FT4, JT9 ...): used in place of @mode's
                              * ADIF mode; "" uses @mode (qso_mode_adif) */
    char adif_submode[10];   /* the submode that goes with adif_mode; "" none */
};

/* Zero a draft and set the reports to the mode's usual default (59 for
 * phone, 599 for CW and the data modes) when they are empty, so the card
 * shows something sensible. Call after filling @mode. */
void qso_draft_defaults(struct qso_draft *d);

/* The ADIF mode and submode for a radio mode (RADIO_* in drivers/radio.h).
 * *@mode is never NULL after this (it may be ""); *@submode is "" when there
 * is none. For the digital voice modes the DV kind is carried in the submode
 * (docs/LOGGING_DESIGN.md C1.4: "the DV kind as SUBMODE"): D-STAR, DMR, C4FM
 * and M17 also name the kind in the mode; P25, NXDN and FreeDV map the mode
 * to DIGITALVOICE and name the kind only in the submode. */
void qso_mode_adif(int radio_mode, const char **mode, const char **submode);

/* The ADIF mode and submode for a draft: its adif_mode/adif_submode when set
 * (a data mode with no RADIO_*), else qso_mode_adif of its radio mode. *@mode
 * is never NULL; *@submode is "" when there is none. */
void qso_draft_mode(const struct qso_draft *d, const char **mode, const char **submode);

/* The ADIF PROP_MODE string a PATH becomes: NULL for Direct (the field is
 * left out), "RPT", "INTERNET" or "SAT". */
const char *qso_path_prop(int path);

/* Build the record qso_save will write from the draft @d and a time already
 * chosen by the caller (qso_time_now): @date YYYYMMDD, @time HHMMSS, @tsrc
 * one of 'G' 'N' 'H' 'M'. @e's string pointers point into @d (and into the
 * mode/submode constants), so @d must outlive @e. @station is the operator's
 * own call ("" or NULL for none). Empty draft fields are left NULL in @e. */
void qso_draft_to_entry(const struct qso_draft *d, uint32_t date, uint32_t time, char tsrc,
                        const char *station, struct sbx_logj_entry *e);

/* One recent contact, as the dupe check compares them: its call, band id
 * (sbx_logj_band_id), mode class (sbx_logj_mode_class) and UTC day YYYYMMDD. */
struct qso_recent_key {
    const char *call;
    int band;
    int cls;
    uint32_t day;
};

/* The amateur band a frequency in Hz falls in, as an index (0 = 2200 m up
 * to the VHF/UHF bands), or 255 for none. The dupe check keys on it. This
 * is the entry card's own band map, so the card and the simulator need no
 * logbook library; it only has to be consistent with itself. */
int qso_band_id(uint32_t hz);

/* The four-class mode kind (0 CW, 1 PHONE/voice, 2 IMAGE, 3 DATA) of an
 * ADIF mode and submode, for grouping dupes. The card's own, consistent
 * with itself (not the logbook library's). @submode may be NULL. */
int qso_class_of(const char *mode, const char *submode);

/* The PATH to preset from what the radio is doing: @rpt a repeater shift is
 * on, @inet a network link (Network Terminal) is on, @sat the satellite app.
 * Priority SAT, then Internet, then Repeater, else Direct (QSO_PATH_*). */
int qso_path_from_flags(int rpt, int inet, int sat);

/* Is a draft a duplicate of one of @n recent contacts? Same call (letter
 * case ignored), same band, same mode class and same UTC day, as CONTEST's
 * rule (docs/LOGGING_DESIGN.md C1.3). @band, @cls and @day are the draft's,
 * worked out by the caller. 1 a dupe, 0 not. */
int qso_is_dupe(const char *call, int band, int cls, uint32_t day,
                const struct qso_recent_key *recent, int n);

#endif
