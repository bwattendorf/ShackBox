/* The decisions the LOG SEND > CERTIFICATES screens make, as pure logic so
 * they can be host-tested (tests/test_cert_logic.c) and reused when the radio
 * is ported. No LVGL, no driver, no radio state: it takes a certificate's
 * public fields and today's date and says what to show or do
 * (docs/LOGGING_DESIGN.md B5.4, B5.5). The crypto and the .p12/.sea files are
 * crates/tq8's; the wording is in the language files, keyed by the enums
 * here.
 *
 * Dates are plain year/month/day. A date with y == 0 means "none" (an open
 * QSO range end, or "the radio does not know today's date yet").
 */
#ifndef CERT_LOGIC_H
#define CERT_LOGIC_H

#include <stdint.h>

struct cert_date {
    uint16_t y;
    uint8_t  m;
    uint8_t  d;
};

struct cert_fields {
    char          call[16];     /* the certificate's call, upper case, NUL-ended */
    int32_t       dxcc;         /* the DXCC entity number, -1 if none */
    struct cert_date valid_from;/* the x509 validity window */
    struct cert_date valid_to;
    struct cert_date qso_from;  /* the ARRL QSO date range (y == 0: open) */
    struct cert_date qso_to;
    uint8_t       issuer_is_arrl; /* 1 if the issuer is the ARRL's LoTW CA */
};

/* The message for a file that is not a usable .p12 (B5.5). The codes line up
 * with SBX_TQ8_KIND_* / SBX_TQ8_PW_* from shackbox_tq8.h; the UI turns each
 * into its text in the language file. CERT_MSG_OK means "a good .p12, go on". */
enum {
    CERT_MSG_OK = 0,        /* a PKCS #12 with a passphrase: carry on */
    CERT_MSG_NO_PASS,       /* a .p12 with no passphrase */
    CERT_MSG_TQ6,           /* the ARRL's reply (no private key) */
    CERT_MSG_TQ5,           /* a request to the ARRL */
    CERT_MSG_GZIP,          /* a signed log or a TQSL backup */
    CERT_MSG_PEM,           /* a .pem/.crt/.key */
    CERT_MSG_OLD_FORMAT,    /* TQSL's old (Apple Keychain) .p12 */
    CERT_MSG_UNKNOWN        /* none of the above */
};

/* Decide the message for a chosen file by what crates/tq8 already found:
 *   @kind: an SBX_TQ8_KIND_* value (or < 0 for a read error -> UNKNOWN)
 *   @pw_state: SBX_TQ8_PW_* for a .p12 (ignored for other kinds)
 *   @old_format: 1 if a .p12 is TQSL's old format (crates/tq8 says so)
 *   @from_card: 1 for the card way (a no-password file is warned then sealed),
 *               0 for the web way (a no-password file was refused in the
 *               browser; here it is still reported for safety)
 * Returns a CERT_MSG_* code. The caller stops on anything but CERT_MSG_OK,
 * except that on the card a CERT_MSG_NO_PASS goes on to seal and then destroy
 * the file (B5.2); the return says which path to take. */
int cert_file_message(int kind, int pw_state, int old_format, int from_card);

/* 1 if @from_card means a no-password file is taken (sealed then destroyed),
 * 0 if it must be refused (the web way). */
int cert_nopass_taken(int from_card);

/* Does the certificate's issuer, its common name @cn and its organisation
 * @org (NUL-ended, any case, may be ""), read as the ARRL's LoTW certificate
 * authority (B5.5)? An issuer that is not the ARRL's marks a TEST
 * certificate (CERT_W_NON_ARRL): it signs to the card and is never sent.
 * A user's certificate shown in public has O=American Radio Relay League,
 * OU=Logbook of the World, CN=Logbook of the World Production CA: no "ARRL"
 * in the name. By the names alone: whether the ARRL really signed it, LoTW
 * says. */
int cert_issuer_is_arrl(const char *cn, const char *org);

/* A date's day ordinal (proleptic Gregorian), for comparisons. 0 for y == 0. */
int32_t cert_date_ord(struct cert_date d);

/* The state of a certificate against today's date (B5.5). @today.y == 0 when
 * the radio has no good date yet. */
enum {
    CERT_DATE_OK = 0,       /* valid today */
    CERT_DATE_EXPIRED,      /* today is after valid_to: not loaded, renew */
    CERT_DATE_NOT_YET,      /* today is before valid_from: loaded, cannot sign yet */
    CERT_DATE_UNKNOWN       /* the radio has no date: load, mark "dates not checked" */
};
int cert_date_status(const struct cert_fields *c, struct cert_date today);

/* Whole days from @today to the certificate's valid_to (negative once past).
 * A large positive number if either date is absent. */
int32_t cert_days_to_expiry(const struct cert_fields *c, struct cert_date today);

/* The renewal warning by days left to expiry (B5.5):
 *   0 none, 1 a "!" on the list (<= 60 days), 2 a note at start-up and before
 *   a send (<= 30 days). Past expiry (<= 0) is level 2. */
int cert_renewal_level(int32_t days_left);

/* 1 if @date (y != 0) is inside the certificate's QSO range (open ends count
 * as covering). */
int cert_covers_qso(const struct cert_fields *c, struct cert_date date);

/* Pick the certificate to sign a contact with (B5.5): the one whose call is
 * @station_call and whose QSO range covers @qso_date; if more than one fits,
 * the ARRL's before a test one, then the one whose QSO range ends later (an
 * open end is the latest), then the one valid from the later day. Returns the
 * index into @certs, or -1 if none fits (the contact is held). */
int cert_pick(const struct cert_fields *certs, int n,
              const char *station_call, struct cert_date qso_date);

#endif /* CERT_LOGIC_H */
