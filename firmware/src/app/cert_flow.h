/* The LOG SEND > CERTIFICATES flow decisions that sit above cert_logic.c
 * (docs/LOGGING_DESIGN.md B5.4 step 4, B5.5): what the "is this your
 * certificate?" screen must warn about or refuse, which row to draw for a
 * certificate on the list, and whether a renewal note is due.
 *
 * Pure logic, like cert_logic.c: it takes certificates' public fields and
 * today's date and says what to show, with no LVGL, driver, card or radio
 * state, so it is host-tested (tests/test_cert_flow.c) and ports with the
 * radio. The wording for each flag and row is in the language files, keyed
 * by the enums here; the crypto and the files are crates/tq8's.
 *
 * A date with y == 0 means "none" (an open QSO range end) or, for today,
 * "the radio does not know the date yet" (cert_logic.h).
 */
#ifndef CERT_FLOW_H
#define CERT_FLOW_H

#include <stdint.h>
#include "cert_logic.h"

/* The step-4 checks (B5.5), as a bitmask so several can apply at once. The
 * UI shows the message for each flag that is set, in the language file.
 *   EXPIRED alone blocks loading (cert_confirm_blocked); every other flag
 *   lets the ham go on, with the certificate marked accordingly. */
enum {
    CERT_W_EXPIRED    = 0x01, /* today is after "valid to": not loaded, renew */
    CERT_W_NOT_YET    = 0x02, /* today is before "valid from": loaded, cannot sign yet */
    CERT_W_NO_DATE    = 0x04, /* the radio has no date: loaded, "dates not checked" */
    CERT_W_OTHER_CALL = 0x08, /* the call is not the radio's station call */
    CERT_W_NON_ARRL   = 0x10, /* the issuer does not name the ARRL (a TEST certificate) */
    CERT_W_REPLACE    = 0x20  /* a certificate for the same call and entity is already loaded */
};

/* The warning flags for a certificate @c against today's date, the radio's
 * @station_call (upper-case, NUL-ended; may be "" when none is set) and the
 * certificates @loaded (n_loaded of them) already on the card. Returns the
 * OR of the CERT_W_* that apply. */
int cert_confirm_flags(const struct cert_fields *c, struct cert_date today,
                       const char *station_call,
                       const struct cert_fields *loaded, int n_loaded);

/* 1 if @flags means the certificate must not be loaded (expired). */
int cert_confirm_blocked(int flags);

/* How a certificate's line on the CERTIFICATES list reads (B5.4 screen 0). */
enum {
    CERT_ROW_TO_VALID,  /* "to YYYY-MM-DD" (the usual case) */
    CERT_ROW_DAYS_LEFT, /* "N days left" with a "!" (renewal is near) */
    CERT_ROW_QSO_TO     /* "QSOs to YYYY-MM-DD" (a former call whose QSO range has ended) */
};
int cert_row_kind(const struct cert_fields *c, struct cert_date today);

/* 1 if a certificate's line gets the renewal "!" (60 days or fewer left). */
int cert_row_bang(const struct cert_fields *c, struct cert_date today);

/* Is a renewal note due now (B5.5: a note at start-up and before each send
 * from 30 days, past expiry included)? Looks across all @loaded certificates
 * and picks the one closest to expiry that is at level 2. Returns 1 and sets
 * *@which to its index and *@days_left to its days to expiry (<= 0 once past);
 * returns 0 and leaves them when none is due. The caller gates "once a day".
 * @which and @days_left may be NULL. */
int cert_renewal_note(const struct cert_fields *loaded, int n,
                      struct cert_date today, int *which, int32_t *days_left);

#endif /* CERT_FLOW_H */
