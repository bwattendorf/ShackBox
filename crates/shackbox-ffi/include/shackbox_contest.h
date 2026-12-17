/* Contest logging and ARRL Field Day.
 *
 * One contest log in RAM (500 contacts, about 60 kB on the ARM): each contact
 * judged as it is logged (dupe, exchange format, points, new multiplier),
 * the score, rates, Field Day power multiplier and bonus points, and
 * Cabrillo 3.0 text written into the caller's buffer. Contacts logged by
 * other stations of a group (Field Day networked logging) are folded in with
 * sbx_contest_merge_add / _done: one dupe list for the group. The network
 * itself is not here. Nothing here keys a radio.
 *
 * Field Day rules: ARRL 2026 (check the year's rules before an event).
 * Times are UTC, dates YYYYMMDD, times HHMMSS. Integers and pointers only.
 * One task; the log is not saved: write the Cabrillo or ADIF to the card.
 */
#ifndef SHACKBOX_CONTEST_H
#define SHACKBOX_CONTEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A contact. station: which station of the group logged it (0 here). */
typedef struct {
    const char *call;
    uint32_t date, time, freq_hz;
    const char *mode;   /* as logged: "CW", "SSB", "FM", "FT8", "RTTY" ... */
    const char *sent;   /* exchanges, fields separated by spaces: "1B CT" */
    const char *rcvd;
    uint8_t station;
    uint8_t tx;         /* Cabrillo transmitter number */
} sbx_contest_qso;

/* Exchange field kinds and scopes for sbx_contest_define. */
enum { SBX_K_RST, SBX_K_SERIAL, SBX_K_CLASS, SBX_K_SECTION, SBX_K_STATE,
       SBX_K_ZONE, SBX_K_GRID, SBX_K_NAME, SBX_K_POWER, SBX_K_ANY };
enum { SBX_SCOPE_ONCE, SBX_SCOPE_BAND, SBX_SCOPE_BAND_MODE };

typedef struct {
    const char *name;   /* Cabrillo CONTEST */
    uint8_t kinds[6];   /* received exchange fields */
    uint8_t fields;     /* how many of kinds[] (at most 6) */
    uint8_t dupe_scope;
    uint8_t points_cw, points_phone, points_data;
    int8_t mult_field;  /* index into kinds[], or -1: no multiplier */
    uint8_t mult_scope;
} sbx_contest_rules;

/* Start a log: Field Day rules, or others (1 accepted, 0 refused and the
 * log untouched). Both empty the log. */
void sbx_contest_field_day(void);
int  sbx_contest_define(const sbx_contest_rules *r);
void sbx_contest_clear(void);
uint32_t sbx_contest_count(void);

/* Log a contact made here. Below 0: refused (-1 call, -2 date, -3 time,
 * -4 no mode, -5 full, -7 null). Otherwise bit 0 dupe, bit 1 bad exchange,
 * bit 2 new multiplier, and the points it scores in bits 8 and up. */
int sbx_contest_add(const sbx_contest_qso *q);
/* While the call is typed: bit 0 dupe, bit 2 new multiplier (rcvd may be
 * NULL). */
int sbx_contest_check(const char *call, uint32_t freq_hz, const char *mode, const char *rcvd);
/* Remove contact i (1 if removed); what contact i scored (-6 none). */
int sbx_contest_remove(uint32_t i);
int sbx_contest_outcome(uint32_t i);

/* Another station's contacts: 0 if taken, below 0 not a record. Folded in
 * by _done (or when 32 are waiting), in time order, exact repeats dropped.
 * _done writes the counts (any pointer may be NULL) and returns added. */
int      sbx_contest_merge_add(const sbx_contest_qso *q);
uint32_t sbx_contest_merge_done(uint32_t *added, uint32_t *repeated, uint32_t *refused);

uint32_t sbx_contest_points(void);   /* before multipliers */
uint32_t sbx_contest_mults(void);
uint32_t sbx_contest_score(void);    /* points x mults (Field Day: sbx_fd_score) */
/* Contacts an hour at the pace of the last n, up to date/time. */
uint32_t sbx_contest_rate(uint32_t n, uint32_t date, uint32_t time);

/* Field Day: transmitters 1..99, class 'A'..'F', highest power in mW,
 * natural 1 = neither mains nor generator. 1 if accepted. */
int      sbx_fd_set(int transmitters, int class_letter, uint32_t max_mw, int natural);
uint32_t sbx_fd_power_mult(void);                     /* 1, 2 or 5 */
uint32_t sbx_fd_class_text(char *out, uint32_t cap);  /* "3A"; 0 if no room */
/* Bonus kinds: 0 emergency power (count = transmitters), 1 media, 2 public
 * location, 3 information table, 4 message to SM/SEC, 5 messages handled
 * (count), 6 satellite, 7 alternate power, 8 W1AW bulletin, 9 educational,
 * 10 elected official, 11 agency visit, 12 GOTA contacts (count), 13 GOTA
 * coach, 14 web submission, 15 youth (count), 16 social media, 17 safety
 * officer, 18 site responsibilities. A new claim replaces the old. Returns
 * its points for the class (0 not allowed), -1 unknown kind. */
int      sbx_fd_bonus(int kind, uint32_t count);
void     sbx_fd_bonus_clear(void);
uint32_t sbx_fd_bonus_total(void);
uint32_t sbx_fd_score(void);   /* points x power multiplier + bonus */

/* Cabrillo 3.0, NUL-terminated, CR LF lines; each returns the length, 0 if
 * it does not fit (or no such contact). NULL or "" leaves a tag out. */
typedef struct {
    const char *contest, *callsign, *location, *category_operator,
               *category_band, *category_mode, *category_power,
               *category_station, *category_transmitter, *club, *name,
               *operators, *created_by, *soapbox;
    int32_t claimed_score;   /* below 0: no CLAIMED-SCORE line */
} sbx_cabrillo_header;

uint32_t sbx_contest_cabrillo_header(const sbx_cabrillo_header *h, char *out, uint32_t cap);
uint32_t sbx_contest_cabrillo_qso(uint32_t i, const char *mycall, int with_tx, char *out, uint32_t cap);
uint32_t sbx_contest_cabrillo_end(char *out, uint32_t cap);

#ifdef __cplusplus
}
#endif

#endif
