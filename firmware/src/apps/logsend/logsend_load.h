/* The LOG SEND "load a certificate" session (docs/LOGGING_DESIGN.md B5.4):
 * the one candidate .p12 in RAM (from the card or the web page, joined at the
 * LOOK step), the public fields read from it, the seal method, and -- the
 * point of this module -- the SECRETS it holds for a moment: the .p12's TQSL
 * password and the radio passphrase/PIN typed to seal the key. The plaintext
 * private key never lives here (sbx_tq8_p12_seal opens and seals it inside
 * tq8, B5.7); the two passphrases do, so every way out of the flow wipes
 * them (logsend_load_reset / _wipe_secrets).
 *
 * Pure data and policy: no LVGL, no driver, no card, no FFI call. It is
 * host-tested (tests/test_logsend_load.c) and ports with the radio. The
 * LVGL screens (logsend_ui.c) drive it and make the FFI and card calls. */
#ifndef LOGSEND_LOAD_H
#define LOGSEND_LOAD_H

#include <stdint.h>
#include "cert_store.h"                 /* struct cert_rec, CERT_SLOTS */
#include "shackbox_tq8.h"               /* sbx_tq8_cert_info */

#define LOGSEND_P12_MAX  16384          /* the most a .p12 may be (cert_recv.h) */
#define LOGSEND_PASS_MAX 129            /* 128 characters: ui/secret_kbd.h, crates/tq8 p12.rs MAX_PASSWORD */

/* step 6's seal method (B5.4 step 6) */
enum {
    LS_SEAL_PASSPHRASE = 0,             /* the default: 12+ characters */
    LS_SEAL_PIN,                        /* 6+ digits, with the honest warning */
    LS_SEAL_SAME                        /* reuse the file's password (if long enough) */
};

struct logsend_load {
    /* the one candidate file, in RAM only (card or web, joined at LOOK) */
    uint8_t  p12[LOGSEND_P12_MAX];
    uint32_t p12_len;
    int      from_card;                 /* 1: read from the card (offer DELETE at DONE) */
    char     card_name[16];             /* its 8.3 name, for DELETE; "" if from the web */

    /* the TQSL password of the file, typed on the radio (SECRET) */
    char     file_pass[LOGSEND_PASS_MAX];

    /* the public fields read after a good password (for CONFIRM and the store) */
    struct cert_rec rec;
    int      have_fields;               /* 1 once rec is filled */

    /* step 6 */
    int      method;                    /* enum LS_SEAL_* */
    char     seal_pass[LOGSEND_PASS_MAX];   /* the radio passphrase or PIN (SECRET) */
};

/* Start a fresh session: zero everything, secrets included. Call on entering
 * LOAD and on every way out. */
void logsend_load_reset(struct logsend_load *s);

/* Wipe only the two passphrases (the file's and the radio's), e.g. once the
 * key is sealed and stored, keeping the public fields for the DONE screen. */
void logsend_load_wipe_secrets(struct logsend_load *s);

/* 1 if either passphrase buffer holds a non-zero byte (for tests and for an
 * assert that a way out really wiped them). */
int logsend_load_has_secret(const struct logsend_load *s);

/* Fill @out (a cert_rec for the store and the CONFIRM screen) from the
 * certificate fields @in that sbx_tq8_p12_info read, and @profile (the
 * location profile name, "" for none). The issuer text decides
 * f.issuer_is_arrl (cert_issuer_is_arrl). The serial bytes become upper-case
 * hex text. Returns 0, or -1 if @in has no call (unusable). */
int logsend_rec_from_info(const sbx_tq8_cert_info *in, const char *profile,
                          struct cert_rec *out);

#endif /* LOGSEND_LOAD_H */
