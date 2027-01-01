/* The DTMF digits heard into codes (home_seq.c), for MENU > TOOLS >
 * HOME: an entry is
 *
 *   *  PIN  CODE  #
 *
 * '*' starts it (again: a new start), '#' ends it. Digits outside an
 * entry are ignored; an entry left more than HOME_SEQ_DIGIT_MS between two
 * digits is dropped. At '#' the digits must start with the PIN; what
 * follows is the code, looked up by the caller. A wrong PIN (or an entry
 * too long to hold) counts; @lock_n of them in a row lock it for
 * @lock_ms: entries then are refused unread. A right PIN clears the count.
 * No PIN set: every entry refused. Pure C; the time is given in ms. */
#ifndef HOME_SEQ_H
#define HOME_SEQ_H

#include <stdint.h>
#include "home_cfg.h"

#define HOME_SEQ_DIGIT_MS 5000
#define HOME_SEQ_MAX      (HOME_PIN_MAX + HOME_CODE_MAX)

enum home_seq_result {
    HS_NONE,            /* nothing to do yet */
    HS_CODE,            /* the PIN right: the code in @code (maybe "") */
    HS_BAD_PIN,         /* wrong (or too long): counted */
    HS_LOCKED_NOW,      /* wrong, and that locked it */
    HS_LOCKED,          /* refused: locked */
    HS_NO_PIN,          /* refused: no PIN set */
};

struct home_seq {
    char buf[HOME_SEQ_MAX + 1];
    int n, active, overflow;
    uint32_t last_ms;
    int wrong;                          /* wrong PINs in a row */
    int locked;
    uint32_t locked_at, lock_ms;
};

void home_seq_init(struct home_seq *s);
/* a digit heard at @now: what came of it (an entry's end) */
enum home_seq_result home_seq_digit(struct home_seq *s, int digit, uint32_t now, const char *pin, int lock_n,
                                    uint32_t lock_ms, char *code /* HOME_CODE_MAX + 1 */);
/* ms of the lock left at @now; 0 not locked (and the lock ended) */
uint32_t home_seq_locked(struct home_seq *s, uint32_t now);
const char *home_seq_name(enum home_seq_result r);

#endif
